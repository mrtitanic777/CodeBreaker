// build/module_tools.cpp -- the linker, the assembler and the small things the module builder shares.

#include <algorithm>
#include <cstdlib>
#include <set>

#include "base/cache.hpp"
#include "build/module_internal.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "formats/detect.hpp"
#include "formats/omf.hpp"
#include "toolchain/asm/own_assembler.hpp"

namespace cb::build::module::internal {

namespace {

bool is_word_byte(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

bool all_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string decoded(const Bytes& bytes) { return text::sanitize_utf8(as_text(bytes)); }

}  // namespace

// ---- small things ---------------------------------------------------------------------------------------------------------

std::string tail_of(std::string_view s, std::size_t n) { return std::string(s.size() > n ? s.substr(s.size() - n) : s); }

std::string trimmed_tail(std::string_view s, std::size_t n) { return tail_of(text::trim(s), n); }

std::string_view after_brace(std::string_view text) {
    const std::size_t at = text.find('{');
    return at == std::string_view::npos ? text : text.substr(at + 1);
}

std::optional<std::string> env_value(const char* name) { return env::get(name); }

bool env_is_set(const char* name) {
    const std::optional<std::string> v = env::get(name);
    return v && !v->empty();
}

std::string env_text(const char* name) { return env::get(name).value_or(""); }

std::string quote_symbol(std::string_view symbol) { return "'" + std::string(symbol) + "'"; }

std::string read_text_lossy(const stdfs::path& file) { return text::sanitize_utf8(fs::read_text(file)); }

bool has_identifier(std::string_view text, std::string_view word) {
    for (std::size_t at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1)) {
        const bool before = at == 0 || !is_word_byte(text[at - 1]);
        const std::size_t end = at + word.size();
        const bool after = end >= text.size() || !is_word_byte(text[end]);
        if (before && after) return true;
    }
    return false;
}

std::vector<std::string> names_without_place(std::string_view map_text, const std::set<std::string>& symbols) {
    static const Regex line_re(R"(^0000:[0-9a-fA-F]{4,8}[+*]?\s+(\S+)$)");
    std::vector<std::string> out;
    for (const std::string_view raw : text::lines(map_text)) {
        const auto m = line_re.match(text::trim(raw));
        if (!m) continue;
        const std::string name(m->group(1));
        if (symbols.contains(name) || name.starts_with("_codebreaker_")) out.push_back(name);
    }
    return out;
}

std::vector<std::string> numbers_of_moved(const std::vector<Built::KeptNumber>& kept, std::string_view map_text) {
    static const Regex line_re(R"(^([0-9a-fA-F]{4}):([0-9a-fA-F]{4})[+*]?\s+(\S+)$)");
    std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> places;
    for (const std::string_view raw : text::lines(map_text)) {
        const auto m = line_re.match(text::trim(raw));
        if (m) places.try_emplace(std::string(m->group(3)), text::parse_int<std::uint32_t>(m->group(1), 16).value_or(0), text::parse_int<std::uint32_t>(m->group(2), 16).value_or(0));
    }
    std::vector<std::string> out;
    for (const Built::KeptNumber& k : kept) {
        const auto now = places.find(k.symbol);
        if (now == places.end() || now->second != std::pair(k.segment, k.offset)) out.push_back(k.text);
    }
    return out;
}

std::vector<NearAcross> near_across_the_end(const stdfs::path& folder, std::string_view link_text, std::string_view map_text) {
    using At = std::pair<std::uint32_t, std::uint32_t>;
    static const Regex line_re(R"(^([0-9a-fA-F]{4}):([0-9a-fA-F]{4})[+*]?\s+(\S+)$)");
    std::map<std::string, At> places;
    for (const std::string_view raw : text::lines(map_text)) {
        const auto m = line_re.match(text::trim(raw));
        if (!m) continue;
        const std::uint32_t segment = text::parse_int<std::uint32_t>(m->group(1), 16).value_or(0);
        if (segment != 0) places.try_emplace(std::string(m->group(3)), segment, text::parse_int<std::uint32_t>(m->group(2), 16).value_or(0));
    }
    std::vector<NearAcross> out;
    std::map<std::string, At> ends;   // of each segment, by its name: where the next object's part of it begins
    for (const std::string_view raw : text::lines(link_text)) {
        const std::string_view line = text::trim(raw);
        if (!line.starts_with("file ") || !line.ends_with(".obj")) continue;
        const std::string stem(line.substr(5, line.size() - 9));
        const formats::omf::Object object = formats::omf::read(fs::read_file(folder / (stem + ".obj")));
        for (const formats::omf::SegDef& s : object.segdefs) {
            std::optional<At> base;
            for (const formats::omf::Public& p : object.publics) {
                const auto at = places.find(p.name);
                if (p.segment != s.name || at == places.end() || at->second.second < p.offset) continue;
                base = At{at->second.first, at->second.second - static_cast<std::uint32_t>(p.offset)};
                break;
            }
            if (!base) {
                const auto end = ends.find(s.name);
                if (end == ends.end()) continue;   // (nothing before it, and no name: a part of a frame has either)
                base = end->second;
            }
            ends[s.name] = At{base->first, base->second + static_cast<std::uint32_t>(s.length)};
            for (const formats::omf::Fixup& f : object.fixups) {
                if (f.segment != s.name || f.kind != formats::omf::FixupKind::Relative || f.target.kind != formats::omf::Target::Kind::External || !f.target.name) continue;
                const auto to = places.find(*f.target.name);
                if (to == places.end() || to->second.first != base->first) continue;
                const std::int64_t from = base->second + f.at + 2, distance = static_cast<std::int64_t>(to->second.second) + f.displacement - from;
                if (distance < -0x8000 || distance > 0x7FFF) out.push_back({stem, base->first, base->second + static_cast<std::uint32_t>(f.at) - 1, *f.target.name});
            }
        }
    }
    return out;
}

std::vector<std::string> fewest_that_cover(std::vector<std::vector<std::string>> parts, std::size_t& left) {
    left = static_cast<std::size_t>(std::erase_if(parts, [](const std::vector<std::string>& p) { return p.empty(); }));
    std::vector<std::string> out;
    while (!parts.empty()) {
        std::map<std::string, std::size_t> calls;
        for (const auto& p : parts)
            for (const std::string& name : std::set<std::string>(p.begin(), p.end())) ++calls[name];
        const auto most = std::max_element(calls.begin(), calls.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
        out.push_back(most->first);
        std::erase_if(parts, [&](const std::vector<std::string>& p) { return std::find(p.begin(), p.end(), most->first) != p.end(); });
    }
    return out;
}

AroundTheEnd around_the_end(const std::vector<NearAcross>& calls, const std::map<std::string, std::string>& stems, const std::map<std::string, std::string>& symbols,
                            const std::function<bool(const std::string&)>& may_go) {
    std::map<std::string, std::string> c_of;   // {object: the function whose C it is}
    for (const auto& [name, stem] : stems)
        if (!stem.empty() && !stem.starts_with("asm/")) c_of[stem] = name;
    AroundTheEnd out;
    std::vector<std::vector<std::string>> parts;
    for (const NearAcross& call : calls) {
        std::vector<std::string> both;
        if (const auto by = c_of.find(call.stem); by != c_of.end()) both.push_back(by->second);
        if (const auto to = symbols.find(call.symbol); to != symbols.end())
            if (const auto stem = stems.find(to->second); stem != stems.end() && c_of.contains(stem->second)) both.push_back(to->second);
        if (both.empty()) continue;   // (the original reaches so too: KRNL386 has such calls of its own)
        ++out.with_c;
        std::erase_if(both, [&](const std::string& n) { return !may_go(n); });
        parts.push_back(std::move(both));
    }
    if (env::flag("CB_NEAR_WRAPS")) out.go_back = fewest_that_cover(std::move(parts), out.left);
    return out;
}

bool is_without_room(std::string_view why) { return why.starts_with(kAcrossTheEnd) || why.starts_with("its C finds no room") || why.starts_with("too large: "); }

bool reads_code_data(std::string_view text, std::int64_t segment) { return has_identifier(text, "codebreaker_code_" + std::to_string(segment)); }

std::optional<CodeDataInPlace> code_data_in_place(std::string_view header, std::uint32_t segment) {
    static const Regex member(R"(^.*?((?:__far )?\*?)\bat_([0-9a-f]{4})\[(\d+)\];$)");
    const std::string opening = std::format("_Packed struct codebreaker_code_{} {{\n", segment);
    const std::size_t start = header.find(opening);
    if (start == std::string_view::npos) return std::nullopt;
    const std::size_t first = start + opening.size(), end = header.find("\n};", first);
    if (end == std::string_view::npos) return std::nullopt;
    CodeDataInPlace out;
    std::string members;
    for (const std::string_view line : text::split(header.substr(first, end - first), '\n')) {
        const auto m = member.search(line);
        if (!m) return std::nullopt;
        const auto from = text::parse_int<std::uint32_t>(m->group(2), 16), count = text::parse_int<std::uint32_t>(m->group(3), 10);
        if (!from || !count) return std::nullopt;
        const std::uint32_t to = *from + *count * (m->group(1).empty() ? 1u : m->group(1).starts_with("__far") ? 4u : 2u);
        if (!out.ranges.empty() && out.ranges.back().second != *from) {
            const std::uint32_t before = out.ranges.back().second;
            if (before > *from) return std::nullopt;
            members += std::format("  unsigned char gap_{:04x}[{}];\n", before, *from - before);
        }
        if (out.ranges.empty() || out.ranges.back().second != *from) out.ranges.emplace_back(*from, to);
        else out.ranges.back().second = to;
        members.append(line).push_back('\n');
    }
    if (out.ranges.empty()) return std::nullopt;
    members.pop_back();
    out.header = std::string(header.substr(0, first)) + members + std::string(header.substr(end));
    return out;
}

// ---- running the tools ----------------------------------------------------------------------------------------------------

ToolRun run_tool(const stdfs::path& exe, std::vector<std::string> args, const stdfs::path& cwd, const Env& env,
                 std::chrono::milliseconds timeout) {
    process::ProcessSpec spec;
    spec.argv.push_back(fs::to_text(exe));
    spec.argv.insert(spec.argv.end(), std::make_move_iterator(args.begin()), std::make_move_iterator(args.end()));
    spec.cwd = cwd;
    spec.env = env;
    spec.timeout = timeout;
    const process::ProcessResult r = process::run(spec);
    return {r.exit_code, decoded(r.out), decoded(r.err)};
}

Linked link_image(functions::FunctionBuilder& builder, const stdfs::path& linker, const Env& env, const stdfs::path& folder, const std::vector<std::string>& lines) {
    fs::write_text(folder / "m.lnk", text::join(lines, "\n") + "\n");
    for (const char* stale : {"m.dll", "m.map"}) {
        std::error_code ec;
        stdfs::remove(folder / stale, ec);
    }
    const process::ProcessResult ran = builder.run_linker(linker, std::vector<std::string>{"@m.lnk"}, folder, env, std::chrono::minutes(30));
    const ToolRun r{ran.exit_code, decoded(ran.out), decoded(ran.err)};
    const stdfs::path out = folder / "m.dll";
    std::error_code ec;
    return {stdfs::is_regular_file(out, ec) ? std::optional<stdfs::path>(out) : std::nullopt, r.said()};
}

namespace {

// The names the linker says it cannot find, sorted and each once.
std::vector<std::string> undefined_in(std::string_view log) {
    static const Regex undefined(R"((\S+) is an undefined reference)");
    std::set<std::string> found;
    undefined.for_each_match(log, [&](const RegexMatch& m) {
        found.emplace(m.group(1));
        return true;
    });
    return {found.begin(), found.end()};
}

}  // namespace

std::optional<stdfs::path> link_resolving(Built& b, functions::FunctionBuilder& builder, const stdfs::path& linker, const Env& env, const stdfs::path& folder,
                                          std::vector<std::string> lines,
                                          const std::function<std::optional<std::string>(const std::string&)>& stand_in,
                                          const std::function<std::string(const std::string&, const std::string&)>& compile_extra) {
    Linked linked = link_image(builder, linker, env, folder, lines);
    std::vector<std::string> names = undefined_in(linked.log);
    if (!names.empty()) {
        // `__imp__Name@N` is asked for by the compiler's own runtime library, pulled in by a library routine the functions use: it
        // needs those system functions for itself. They come from the import libraries, and show up in the check as imports the
        // original does not have.
        const bool imp = std::any_of(names.begin(), names.end(), [](const std::string& s) { return s.starts_with("__imp_"); });
        if (imp) {
            lines.push_back("library kernel32.lib, user32.lib, gdi32.lib, advapi32.lib");
            std::erase_if(names, [](const std::string& s) { return s.starts_with("__imp_"); });
        }
        std::vector<std::pair<std::string, std::string>> texts;
        for (const std::string& s : names) {
            const std::optional<std::string> t = stand_in(s);
            if (t && !t->empty()) texts.emplace_back(s, *t);
        }
        std::vector<std::string> objects;
        std::vector<std::string> all_texts;
        for (const auto& st : texts) all_texts.push_back(st.second);
        if (!texts.empty() && compile_extra("absent", text::join(all_texts, "\n")).empty()) {
            objects = {"absent.obj"};
            b.absent.clear();
            for (const auto& st : texts) b.absent.push_back(st.first);
        } else {   // one of them does not compile: each on its own
            for (std::size_t i = 0; i < texts.size(); ++i) {
                const std::string stem = std::format("absent{:03d}", i);
                if (compile_extra(stem, texts[i].second).empty()) {
                    objects.push_back(stem + ".obj");
                    b.absent.push_back(texts[i].first);
                }
            }
        }
        std::vector<std::string> plain, libs;
        for (const std::string& ln : lines) (ln.starts_with("library ") ? libs : plain).push_back(ln);
        lines = plain;
        for (const std::string& o : objects) lines.push_back("file " + o);
        lines.insert(lines.end(), libs.begin(), libs.end());
        linked = link_image(builder, linker, env, folder, lines);
        b.undefined = undefined_in(linked.log);
        if (!b.undefined.empty()) {
            std::vector<std::string> forgiving = lines;
            forgiving.push_back("option undefsok");
            linked = link_image(builder, linker, env, folder, forgiving);
        }
        // (a name this build makes itself is one it lost: the image would read other bytes for it)
        if (const auto own = std::find_if(b.undefined.begin(), b.undefined.end(), [](const std::string& s) { return s.starts_with("_codebreaker_"); }); own != b.undefined.end()) {
            b.error = "link: " + *own + ", which this build writes itself, is in none of its objects";
            return std::nullopt;
        }
    }
    if (!linked.image) {
        const std::string said = trimmed_tail(linked.log, 400);
        b.error = "link: " + (!said.empty() ? said : "the linker produced nothing");
    }
    return linked.image;
}

std::string missing_parts(const Built& b) {
    std::vector<std::string> out;
    for (const auto& [name, why] : b.rejected) out.push_back(name + " (its C does not compile: " + why + ")");
    for (const std::string& name : b.absent) out.push_back(name + " (called, and nothing here is that function)");
    for (const std::string& name : b.undefined) out.push_back(name + " (in none of the objects)");
    if (out.empty()) return b.data_error.empty() ? std::string() : "its data is missing: " + b.data_error;
    std::string text = std::format("{} of its functions are missing: {}", out.size(), text::join(out, "; "));
    // (without the data the original's instructions, which name places in it, cannot take the place of a refused function either)
    if (!b.data_error.empty()) return text + "; its data is missing, and the original's instructions cannot be used: " + b.data_error;
    if (b.rejected.empty()) return text;
    for (const auto& [name, why] : b.assembly_refused) text += "; the instructions of " + name + " cannot be used: " + why;
    return text;
}

std::string data_past_its_room(std::string_view map, std::uint32_t room) {
    // (KRNL386: 20 bytes of the build's own after its data were cut off at start-up, and the first DOS call from C stored there: "a general protection fault")
    static const Regex group(R"(^DGROUP\s+[0-9a-fA-F]{4}:[0-9a-fA-F]{4}\s+([0-9a-fA-F]{8})\b)", RegexFlags::Multiline);
    const auto size = group.search(map);
    if (!size) return {};
    const std::uint32_t have = text::parse_int<std::uint32_t>(size->group(1), 16).value_or(0);
    return have <= room ? std::string() : std::format("the data segment is {} bytes longer than the original's, and the module cuts it there when it starts", have - room);
}

std::map<std::uint64_t, std::string> begin_in_the_import_table(const formats::pe::Image& pe, const decompile::c_text::Compilable32& m, const std::vector<std::uint64_t>& starts) {
    constexpr std::size_t kImportAddressTable = 12;   // (the directory's number)
    const std::uint64_t base = pe.header().image_base;
    const std::vector<formats::pe::Import> imports = pe.imports();
    const formats::pe::DataDirectory table = pe.directory(kImportAddressTable);
    const auto in_table = [&](std::uint64_t address) { return address >= base + table.rva && address - base - table.rva < table.size; };
    // (an entry that holds no slot is not the table's: the slots themselves say where it is)
    const bool is_told = std::ranges::any_of(imports, [&](const formats::pe::Import& i) { return in_table(i.slot_va); });
    const auto is_slot = [&](std::uint64_t address) {
        if (is_told) return in_table(address);
        return std::ranges::any_of(imports, [&](const formats::pe::Import& i) { return address >= i.slot_va && address - i.slot_va < 4; });
    };
    std::map<std::uint64_t, std::string> out;
    for (const std::uint64_t start : starts)
        if (is_slot(start)) out[start];
    for (const auto& [address, name] : m.by_va)
        if (is_slot(static_cast<std::uint64_t>(address))) out[static_cast<std::uint64_t>(address)] = name;
    return out;
}

void leave_out(const std::map<std::uint64_t, std::string>& functions, decompile::c_text::Compilable32& m, std::vector<std::uint64_t>& starts) {
    std::erase_if(starts, [&](std::uint64_t start) { return functions.contains(start); });
    std::erase_if(m.by_va, [&](const auto& f) { return functions.contains(static_cast<std::uint64_t>(f.first)); });
    for (const auto& [address, name] : functions) {
        std::erase(m.order, name);
        m.texts.erase(name);
        m.docs.erase(name);
    }
}

bool names_one_of(std::string_view text, const std::map<std::uint64_t, std::string>& functions) {
    return std::ranges::any_of(functions, [&](const auto& f) {
        const std::string& name = f.second;
        for (std::size_t at = name.empty() ? std::string_view::npos : text.find(name); at != std::string_view::npos; at = text.find(name, at + 1)) {
            const std::size_t end = at + name.size();
            if ((at == 0 || !is_word_byte(text[at - 1])) && (end == text.size() || !is_word_byte(text[end]))) return true;
        }
        return false;
    });
}

std::optional<std::string> stand_in_from_header(std::string_view header, std::string_view symbol) {
    const std::string name = functions::plain_symbol(symbol);
    if (!text::is_identifier(name)) return std::nullopt;
    // (one pattern for each name the link could not find: a handful in a build)
    const Regex declaration("^(?:extern\\s+)?([^;{}#\\n]*\\b" + name + "\\s*\\([^;{}\\n]*\\))\\s*;", RegexFlags::Multiline);
    if (const auto m = declaration.search(header)) return std::format("{}\n{{\n  return 0;\n}}\n", m->group(1));
    // _name@N: __stdcall with N bytes of arguments
    if (symbol.size() > 3 && symbol[0] == '_') {
        const std::size_t at = symbol.find('@');
        if (at != std::string_view::npos && at >= 2 && all_digits(symbol.substr(at + 1)) &&
            std::all_of(symbol.begin() + 1, symbol.begin() + static_cast<std::ptrdiff_t>(at), is_word_byte)) {
            const std::size_t words = text::parse_int<std::size_t>(symbol.substr(at + 1)).value_or(0) / 4;
            std::vector<std::string> params;
            for (std::size_t i = 0; i < words; ++i) params.push_back(std::format("int a{}", i));
            return std::format("int __stdcall {}({})\n{{\n  return 0;\n}}\n", name, params.empty() ? "void" : text::join(params, ", "));
        }
    }
    return std::format("int {}()\n{{\n  return 0;\n}}\n", name);
}

std::optional<std::string> write_dos_stub(const stdfs::path& original, const stdfs::path& folder) {
    const Bytes file = fs::read_file(original);
    const std::optional<formats::detect::DosHeader> h = formats::detect::dos_header(ByteView(file).first(std::min<std::size_t>(file.size(), 0x40)));
    if (!h) return std::nullopt;
    if (h->new_header > file.size()) return std::nullopt;
    Bytes stub(file.begin(), file.begin() + h->new_header);
    if (stub.size() < 0x40) return std::nullopt;
    const std::uint16_t last = static_cast<std::uint16_t>(stub.size() % 512), pages = static_cast<std::uint16_t>((stub.size() + 511) / 512);
    stub[2] = static_cast<std::uint8_t>(last & 0xFF);
    stub[3] = static_cast<std::uint8_t>(last >> 8);
    stub[4] = static_cast<std::uint8_t>(pages & 0xFF);
    stub[5] = static_cast<std::uint8_t>(pages >> 8);
    fs::write_file(folder / "stub.exe", stub);
    return "stub.exe";
}

// ---- the assembler -------------------------------------------------------------------------------------------------------

std::string Assembler::tool_inputs() const {
    if (own_) return "own assembler " + functions::MadeOf::this_program().assembler;
    return services_.builder == nullptr ? std::string() : services_.builder->tool_inputs({exe_, env_}, "WASM");
}

Assembler::Result Assembler::assemble(const std::string& stem, std::string_view text, const std::vector<std::string>& flags) const {
    fs::write_text(folder_ / (stem + ".asm"), text);
    const stdfs::path obj = folder_ / (stem + ".obj");
    // (every input of the object, in the shared build cache: the assembler by its bytes, the INCLUDE files it may read and the WASM
    // variable of options, the options, the text, and the stem -- the object names its source file, stem.asm, and the messages of a
    // failure name it too)
    std::string key;
    if (services_.cache != nullptr && !own_) {
        key = base::cache::key({"wasm16 cb 1", tool_inputs(), flags, stem, text});
        if (const std::optional<Bytes> had = services_.cache->get("wasm16", key); had && had->size() >= 2) {
            const ByteView rest = ByteView(*had).subspan(2);
            if ((*had)[0] == 'O' && (*had)[1] == 'K') {
                // (as wasm writes it in this folder, now)
                if (const std::optional<Bytes> here = functions::omf_here(rest, obj.parent_path())) {
                    fs::write_file(obj, *here);
                    note(stem, text, flags);
                    return {0, ""};
                }
            } else {
                return {1, functions::message_here(rest, folder_)};
            }
        }
    }
    {
        std::error_code ec;
        stdfs::remove(obj, ec);
    }
    if (own_) {   // (nothing of it is kept: it takes no longer than to look for it)
        const assembly::Assembled made = assembly::assemble_own(text, fs::to_text(stdfs::path(stem).filename()) + ".asm");
        if (!made.object) return {1, made.log};
        fs::write_file(obj, *made.object);
        note(stem, text, {});
        return {0, ""};
    }
    std::vector<std::string> args = flags;
    args.push_back("-fo=" + stem + ".obj");
    args.push_back(stem + ".asm");
    const ToolRun r = run_tool(exe_, std::move(args), folder_, env_);
    const std::string message = r.said();
    std::error_code ec;
    // (W275: a public that is no number and no label is written as 0 -- an object with a wrong address in it, not one to link)
    if (r.code == 0 && message.find("W275") != std::string::npos) return {1, message};
    if (r.code == 0 && stdfs::is_regular_file(obj, ec)) {
        note(stem, text, flags);
        if (services_.cache != nullptr) {
            Bytes kept = {'O', 'K'};
            const Bytes object = fs::read_file(obj);
            kept.insert(kept.end(), object.begin(), object.end());
            services_.cache->put("wasm16", key, kept);
        }
        return {0, message};
    }
    // (a failure that says nothing is the assembler stopped from outside -- a build interrupted -- not the text: kept, every later
    // build of the module found that piece "not assembling" and gave up its whole frame, USER's segment 1 with all its C)
    if (services_.cache != nullptr && !text::trim(message).empty()) {
        Bytes kept = {'E', 'R'};
        const Bytes said = functions::message_kept(message, folder_);
        kept.insert(kept.end(), said.begin(), said.end());
        services_.cache->put("wasm16", key, kept);
    }
    return {r.code != 0 ? r.code : 1, message};
}

void Assembler::note(const std::string& stem, std::string_view text, const std::vector<std::string>& flags) const {
    if (services_.builder != nullptr)
        services_.builder->note_made(folder_ / (stem + ".obj"), {own_ ? std::string("own-asm16") : fs::to_text(exe_.stem()), flags, stem + ".asm", std::string(text), folder_});
}

std::string write_filler(const Assembler& assembler, std::uint32_t seg, std::string_view stem, std::uint32_t n) {
    const std::string name = "asm/" + std::string(stem);
    assembler.assemble(name, std::format("CODE{} segment byte public 'MCODE'\n        db   {} dup (0CCh)\nCODE{} ends\nend\n", seg, n, seg),
                       {"-q"});
    return name;
}

// ---- what an object defines ----------------------------------------------------------------------------------------------

std::map<std::string, PublicSymbol> publics_of(const Services& services, const stdfs::path& folder,
                                               const std::map<std::string, std::string>& stems) {
    std::map<std::string, PublicSymbol> out;
    for (const auto& [name, stem] : stems) {
        Bytes body;
        try {
            const stdfs::path object = folder / (stem + ".obj");
            body = services.builder != nullptr ? services.builder->object(object) : fs::read_file(object);
        } catch (const IoError&) {
            continue;   // (no object: it defines nothing)
        }
        // (an object's publics: read once, kept by its bytes and the reader)
        const std::string key = base::cache::key({body, "build/module omf publics 1"});
        std::vector<std::string> symbols;
        std::optional<Bytes> had;
        if (services.cache != nullptr) had = services.cache->get("omf_publics", key);
        if (!had) {
            symbols = formats::omf::publics(body);
            std::sort(symbols.begin(), symbols.end());
            symbols.erase(std::unique(symbols.begin(), symbols.end()), symbols.end());
            if (services.cache != nullptr) {
                const std::string joined = text::join(symbols, "\n");
                services.cache->put("omf_publics", key, ByteView(reinterpret_cast<const std::uint8_t*>(joined.data()), joined.size()));
            }
        } else {
            for (std::string_view s : text::split(as_text(*had), '\n'))
                if (!s.empty()) symbols.emplace_back(s);
        }
        const auto is_decorated = [&](const std::string& s) {   // [_@]NAME@\d+
            return s.size() > name.size() + 2 && (s[0] == '_' || s[0] == '@') && s.compare(1, name.size(), name) == 0 &&
                   s[1 + name.size()] == '@' && all_digits(std::string_view(s).substr(2 + name.size()));
        };
        for (const std::string& s : symbols) {
            if (s == "_" + name || s == name || s == name + "_" || is_decorated(s)) {
                out[name] = {s, stem + ".obj"};
                break;
            }
        }
    }
    return out;
}

}  // namespace cb::build::module::internal
