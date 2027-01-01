// build/module_check.cpp -- compare a built image with the original, call its exports beside the original's, and the module as one
// L2 tree.

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <set>

#include "build/module_internal.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"
#include "formats/detect.hpp"
#include "l2/l2.hpp"
#include "toolchain/old_names.hpp"

namespace cb::build::module {

using namespace internal;

namespace {

namespace ir = translate::ir;
namespace l2 = translate::l2;
namespace ct = decompile::c_text;

bool same_import(const definitions::Import& a, const definitions::Import& b) { return a.module == b.module && a.what == b.what; }

Address address_of(const definitions::Export& e) {
    if (const auto* flat = std::get_if<std::uint64_t>(&e.address)) return *flat;
    const Far16 far = std::get<Far16>(e.address);
    return core16::SegOff{far.seg, far.off};
}

std::string quoted_name(const std::optional<std::string>& name) { return name ? "'" + *name + "'" : "None"; }

// The L2 document the decompiler made of a function, if it made one.
const ir::Node* document_of(const ct::Module16& m, const std::string& name) {
    if (!m.description) return nullptr;
    const auto note = m.description->notes.find(name);
    return note == m.description->notes.end() ? nullptr : note->second.l2;
}

}  // namespace

// ---- the checks ---------------------------------------------------------------------------------------------------------------

void ModuleBuilder::check(Built& b) const {
    const stdfs::path& image = *b.image;
    const definitions::Interface built = services_.interface_of(image), original = services_.interface_of(b.original);
    b.format_same = formats::detect::format_of(image) == formats::detect::format_of(b.original) && built.library == original.library;
    std::map<std::uint32_t, const definitions::Export*> mine;
    for (const definitions::Export& e : built.exports) mine[e.ordinal] = &e;
    b.exports_total = original.exports.size();
    for (const definitions::Export& e : original.exports) {
        const auto got = mine.find(e.ordinal);
        // an export that has no name in the original cannot be made without one by this linker
        if (got != mine.end() && (got->second->name == e.name || (!e.name && got->second->name && *got->second->name == std::format("ordinal_{}", e.ordinal)))) {
            ++b.exports_same;
            if (b.stand_in_addresses.contains(address_of(e))) ++b.exports_on_stand_ins;
        } else {
            const bool listed = std::any_of(b.exports_missing.begin(), b.exports_missing.end(),
                                            [&](const definitions::MissingExport& x) { return x.what.ordinal == e.ordinal; });
            if (!listed) b.exports_missing.push_back({e, "in the build as " + quoted_name(got != mine.end() ? got->second->name : std::nullopt)});
        }
    }
    b.imports_original = original.imports.size();
    b.imports_built = built.imports.size();
    {
        std::vector<std::pair<std::string, definitions::Import>> extra;
        for (const definitions::Import& i : built.imports) {
            if (!std::any_of(original.imports.begin(), original.imports.end(), [&](const definitions::Import& w) { return same_import(w, i); }))
                extra.emplace_back(i.module + "." + i.text(), i);
        }
        std::sort(extra.begin(), extra.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        b.imports_extra.clear();
        for (auto& [text, i] : extra) b.imports_extra.push_back(std::move(i));
    }
    const resources::Module theirs = resources::read_module(b.original);
    if (!theirs.resources.empty()) {
        resources::Rebuilt r;
        resources::compare(theirs.resources, resources::read_module(image).resources, b.kind == "pe", r);
        b.resources_same = r.same();
        b.resources_line = std::format("{} of {} the same in the image ({} identical, {} equivalent)", r.identical + r.equivalent, r.total, r.identical, r.equivalent);
        if (const auto& w = b.resources; w && w->error.empty()) {
            b.resources_line += std::format("; written as text {}, image files {}, opaque payload {}, fallback payload {}", w->as_text, w->as_files, w->opaque, w->fallback);
        } else if (w) {
            b.resources_line += "; NOT COMPILED: " + w->error;
        }
    }
}

void ModuleBuilder::run(Built& b, std::size_t limit) const {
    if (!services_.call_export) throw UnsupportedError("build/module", 0, "no emulator is given to call the exports in");
    const std::string kind = b.kind.value_or("");
    std::map<std::uint32_t, definitions::Export> mine;
    for (const definitions::Export& e : services_.interface_of(*b.image).exports) {
        if (e.kind == definitions::ExportKind::Code) mine[e.ordinal] = e;
    }
    std::vector<definitions::Export> todo;
    for (const definitions::Export& x : services_.interface_of(b.original).exports) {
        if (x.kind == definitions::ExportKind::Code && mine.contains(x.ordinal)) todo.push_back(x);
    }
    for (std::size_t i = 0; i < todo.size() && i < limit; ++i) {
        const definitions::Export& e = todo[i];
        const stdfs::path beside = b.original.parent_path();
        const CallOutcome got = services_.call_export(*b.image, kind, mine.at(e.ordinal), beside), want = services_.call_export(b.original, kind, e, beside);
        // what AX holds where a run was cut off is no result
        const bool returned = got.ended == "ret";
        b.ran.push_back({e.has_name() ? *e.name : std::format("@{}", e.ordinal), got.ended, want.ended, got.ended == want.ended && (!returned || got.result == want.result), got.result, want.result});
    }
}

std::vector<Dispute> ModuleBuilder::disputes(const decompile::describe::NeDescription& d) const {
    try {
        const auto say = decompile::describe::callers_say(d);
        std::vector<Dispute> out;
        for (const std::string& line : d.lines) {
            const std::vector<std::string_view> p = text::split(line, '\t');
            if (p.size() < 4 || p[0] != "F") continue;
            const auto address = text::parse_int<std::int64_t>(p[1], 16);
            const auto pops = text::parse_int<std::int64_t>(p[3]);
            if (!address || !pops) continue;
            const auto who = say.find(core16::where(*address));
            if (who == say.end()) continue;
            const std::string said = who->second == decompile::describe::Remover::Callee ? "callee" : "caller";
            if (said != (*pops > 0 ? "callee" : "caller")) out.push_back({std::string(p[2]), said});
        }
        return out;
    } catch (const std::exception& e) {   // (a report, not the build: never stops it)
        return {{"(not checked)", std::string(e.what()).substr(0, 80)}};
    }
}

// ---- the small ones -----------------------------------------------------------------------------------------------------------

std::optional<std::string> name_of_stem(std::string_view stem, const std::map<std::string, std::string>& cstem) {
    for (const auto& [name, s] : cstem) {
        if (s == stem) return name;
    }
    return std::nullopt;
}

OrderedMap<std::string, std::string> kept_as_asm(std::string_view text, std::string_view module) {
    OrderedMap<std::string, std::string> kept;
    for (std::string_view line : text::split(text, '\n')) {
        const std::string_view code = line.substr(0, line.find('#'));
        // module, function, then the rest of the line as the reason
        std::vector<std::string_view> parts;
        std::string_view rest = text::ltrim(code);
        while (parts.size() < 2 && !rest.empty()) {
            const std::size_t end = std::find_if(rest.begin(), rest.end(), [](char c) { return text::is_space(c); }) - rest.begin();
            parts.push_back(rest.substr(0, end));
            rest = text::ltrim(rest.substr(end));
        }
        if (parts.size() == 2 && !rest.empty()) parts.push_back(rest);
        if (parts.size() >= 2 && text::iequals(parts[0], module)) kept.insert_or_assign(std::string(parts[1]), parts.size() > 2 ? std::string(text::trim(parts[2])) : std::string());
    }
    return kept;
}

std::string name_function_pointer_stores(std::string_view text, const std::function<std::optional<std::string>(std::uint64_t)>& lookup) {
    // `  name = 0xhhhh;` -- one store of a plain word: its indent, its target, its value
    struct Store {
        std::string_view indent, target;
        std::uint64_t value = 0;
    };
    const auto parse = [](std::string_view line) -> std::optional<Store> {
        const std::size_t first = line.find_first_not_of(' ');
        if (first == std::string_view::npos) return std::nullopt;
        const std::string_view rest = line.substr(first);
        const std::size_t eq = rest.find(" = 0x");
        if (eq == std::string_view::npos || eq == 0 || !rest.ends_with(';')) return std::nullopt;
        const std::string_view target = rest.substr(0, eq);
        // (a name, an element of an array of words -- `axStack_1c[1]` -- or of one in the frame structure -- `codebreaker_frame.axStack_26[1]`)
        if (!std::all_of(target.begin(), target.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '[' || c == ']' || c == '.'; })) return std::nullopt;
        const std::string_view digits = rest.substr(eq + 5, rest.size() - eq - 6);
        if (digits.empty() || digits.size() > 4) return std::nullopt;
        const std::optional<std::uint64_t> value = text::parse_int<std::uint64_t>(digits, 16);
        if (!value) return std::nullopt;
        return Store{line.substr(0, first), target, *value};
    };
    const std::vector<std::string_view> lines = text::split(text, '\n');
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i != 0) out += '\n';
        bool written = false;
        if (i + 1 < lines.size()) {
            const std::optional<Store> a = parse(lines[i]);
            const std::optional<Store> b = a ? parse(lines[i + 1]) : std::nullopt;
            if (a && b) {
                for (const bool offset_first : {true, false}) {
                    if (written) break;
                    const Store& off = offset_first ? *a : *b;
                    const Store& sel = offset_first ? *b : *a;
                    const std::optional<std::string> fn = lookup((sel.value << 16) | off.value);
                    if (!fn) continue;
                    const std::string offset_line = std::string(off.indent) + std::string(off.target) + " = (uint2)(uint4)(void __far *)&" + *fn + ";";
                    const std::string selector_line = std::string(sel.indent) + std::string(sel.target) + " = (uint2)((uint4)(void __far *)&" + *fn + " >> 16);";
                    out += offset_first ? offset_line : selector_line;
                    out += '\n';
                    out += offset_first ? selector_line : offset_line;
                    ++i;   // (both lines are written)
                    written = true;
                }
            }
        }
        if (!written) out += lines[i];
    }
    return out;
}

std::string name_function_offsets_beside_selectors(std::string_view text,
                                                   const std::function<std::optional<std::string>(const std::string& anchor, std::uint64_t offset)>& lookup) {
    struct Line {
        std::string_view indent, target;
        std::uint64_t value = 0;   // an offset store
        std::string anchor;        // a selector store: the function whose segment it is
        bool selector = false;
        std::string_view word_type = "uint2", long_type = "uint4";   // (as the selector store spells them: the SDK's WORD and DWORD in Windows 1.x's C)
    };
    constexpr std::string_view kSelectors[][3] = {{" = ((uint2)((uint4)(void __far *)&", "uint2", "uint4"}, {" = ((WORD)((DWORD)(void __far *)&", "WORD", "DWORD"}};
    constexpr std::string_view kSelectorEnd = " >> 16));";
    const auto parse = [&](std::string_view line) -> std::optional<Line> {
        const std::size_t first = line.find_first_not_of(' ');
        if (first == std::string_view::npos) return std::nullopt;
        const std::string_view rest = line.substr(first);
        const auto word = [](std::string_view s) {   // (a name, or an element of an array of words, perhaps in the frame structure: `codebreaker_frame.axStack_26[1]`)
            return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '[' || c == ']' || c == '.'; });
        };
        // (a store's target: a word, or any place written through a pointer -- Windows 1.01 CLOCK's window class,
        // `*(WORD *)((BYTE *)(...) + 0x2) = 0x36;` -- with no second assignment in it)
        const auto place = [&](std::string_view s) { return word(s) || (!s.empty() && s.find(" = ") == std::string_view::npos && s.find(';') == std::string_view::npos); };
        Line out;
        out.indent = line.substr(0, first);
        for (const auto& spelled : kSelectors) {
            const std::string_view selector = spelled[0];
            if (const std::size_t at = rest.find(selector); at != std::string_view::npos && rest.ends_with(kSelectorEnd)) {
                out.target = rest.substr(0, at);
                const std::size_t from = at + selector.size();
                const std::string_view anchor = rest.substr(from, rest.size() - from - kSelectorEnd.size());
                if (!place(out.target) || !word(anchor)) return std::nullopt;
                out.anchor = std::string(anchor);
                out.selector = true;
                out.word_type = spelled[1];
                out.long_type = spelled[2];
                return out;
            }
        }
        // (a function at offset 0 of its segment comes as a plain 0: Windows 1.01 CARDFILE's INDEXWNDPROC)
        if (rest.ends_with(" = 0;")) {
            out.target = rest.substr(0, rest.size() - 5);
            if (!place(out.target)) return std::nullopt;
            out.value = 0;
            return out;
        }
        const std::size_t eq = rest.find(" = 0x");
        if (eq == std::string_view::npos || !rest.ends_with(';')) return std::nullopt;
        out.target = rest.substr(0, eq);
        const std::string_view digits = rest.substr(eq + 5, rest.size() - eq - 6);
        if (!place(out.target) || digits.empty() || digits.size() > 4) return std::nullopt;
        const std::optional<std::uint64_t> value = text::parse_int<std::uint64_t>(digits, 16);
        if (!value) return std::nullopt;
        out.value = *value;
        return out;
    };
    const std::vector<std::string_view> lines = text::split(text, '\n');
    std::vector<std::string> out(lines.begin(), lines.end());
    for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::optional<Line> a = parse(lines[i]);
        const std::optional<Line> b = a ? parse(lines[i + 1]) : std::nullopt;
        if (!a || !b || a->selector == b->selector) continue;
        // (a 0 after a selector that has its offset before it is just a 0: the upper half of the lParam in the property page of NETDI's sub_43_0138)
        if (a->selector && b->value == 0 && i > 0 && out[i - 1].find(")(void __far *)&") != std::string::npos && !out[i - 1].ends_with(kSelectorEnd)) continue;
        const Line& offset = a->selector ? *b : *a;
        const Line& selector = a->selector ? *a : *b;
        const std::optional<std::string> fn = lookup(selector.anchor, offset.value);
        if (!fn) continue;
        out[a->selector ? i + 1 : i] = std::string(offset.indent) + std::string(offset.target) + " = (" + std::string(selector.word_type) + ")(" +
                                      std::string(selector.long_type) + ")(void __far *)&" + *fn + ";";
    }
    // ... and the two as arguments side by side, the offset first: Windows 1.01 GDI's AddFontResource hands KERNEL's
    // SetResourceHandler its font loader as `0,((WORD)((DWORD)(void __far *)&sub_5_0000 >> 16))`
    for (std::string& line : out) {
        for (const auto& spelled : kSelectors) {
            const std::string_view selector = spelled[0].substr(3);   // (without " = ")
            const std::string_view end = kSelectorEnd.substr(0, kSelectorEnd.size() - 1);   // (without ";")
            std::size_t from = 0;
            while (true) {
                const std::size_t at = line.find(selector, from);
                if (at == std::string::npos) break;
                from = at + 1;
                const std::size_t name_at = at + selector.size();
                const std::size_t name_end = line.find(end, name_at);
                if (at < 2 || line[at - 1] != ',' || name_end == std::string::npos) continue;
                const std::string anchor = line.substr(name_at, name_end - name_at);
                const std::size_t comma = at - 1;
                const std::size_t start = line.find_last_of("(,", comma - 1);
                if (start == std::string::npos) continue;
                const std::string token = line.substr(start + 1, comma - start - 1);
                std::optional<std::uint64_t> value;
                if (token == "0") {
                    value = 0;
                } else if (token.starts_with("0x") && token.size() > 2 && token.size() <= 6) {
                    value = text::parse_int<std::uint64_t>(std::string_view(token).substr(2), 16);
                }
                const bool plain = !anchor.empty() && std::all_of(anchor.begin(), anchor.end(), cb::text::is_word);
                if (!value || !plain) continue;
                const std::optional<std::string> fn = lookup(anchor, *value);
                if (!fn) continue;
                const std::string named = "(" + std::string(spelled[1]) + ")(" + std::string(spelled[2]) + ")(void __far *)&" + *fn;
                // (its own selector: where the segment did not fit in 64K again, the function that lent its name for the segment may be in the part that went to
                // another -- SYSDETMG's 2:2928 passes 2:2ECE's address with sub_2_0000's)
                line.replace(name_at, anchor.size(), *fn);
                line.replace(start + 1, token.size(), named);
                from = start + 1 + named.size() + 1;
            }
        }
    }
    return text::join(out, "\n");
}

std::string name_segment_function_pointers(std::string_view text,
                                           const std::function<std::optional<std::string>(std::string_view anchor, std::uint64_t offset)>& lookup) {
    // `MK_FP(<segment>, N)`: a far pointer made of a code segment and a number -- where a function begins, that function's address. The segment is
    // the function's own (`codebreaker_cs()`, anchor "": Windows 1.01 CLOCK's MakeProcInstance(About)) or another function's (`&FNOPEN >> 16`:
    // CARDFILE's dialog procedures beside FNOPEN); as the number, the loader had no fix-up to give the function's entry for.
    static constexpr std::string_view kHead = "MK_FP(", kOwn = "codebreaker_cs()";
    static constexpr std::string_view kSelectors[][2] = {{"((WORD)((DWORD)(void __far *)&", " >> 16))"}, {"((uint2)((uint4)(void __far *)&", " >> 16))"}};
    const auto word_char = cb::text::is_word;
    std::string out;
    std::size_t from = 0;
    while (true) {
        const std::size_t at = text.find(kHead, from);
        if (at == std::string_view::npos) break;
        const std::size_t seg = at + kHead.size();
        std::optional<std::string> fn;
        std::size_t close = std::string_view::npos;
        std::optional<std::string_view> anchor;
        std::size_t after = std::string_view::npos;
        if (text.substr(seg).starts_with(kOwn)) {
            anchor = std::string_view();
            after = seg + kOwn.size();
        } else {
            for (const auto& spelled : kSelectors) {
                if (!text.substr(seg).starts_with(spelled[0])) continue;
                const std::size_t name = seg + spelled[0].size();
                std::size_t end = name;
                while (end < text.size() && word_char(text[end])) ++end;
                if (end > name && text.substr(end).starts_with(spelled[1])) {
                    anchor = text.substr(name, end - name);
                    after = end + spelled[1].size();
                }
                break;
            }
        }
        if (anchor && text.substr(after).starts_with(", ")) {
            const std::size_t num = after + 2;
            close = text.find(')', num);
            if (close != std::string_view::npos) {
                const std::string_view digits = text.substr(num, close - num);
                const bool hex = digits.starts_with("0x");
                const std::string_view body = hex ? digits.substr(2) : digits;
                const auto is_digit = [hex](char c) { return hex ? std::isxdigit(static_cast<unsigned char>(c)) != 0 : std::isdigit(static_cast<unsigned char>(c)) != 0; };
                if (!body.empty() && body.size() <= 5 && std::all_of(body.begin(), body.end(), is_digit)) {
                    if (const auto value = text::parse_int<std::uint64_t>(body, hex ? 16 : 10)) fn = lookup(*anchor, *value);
                }
            }
        }
        out.append(text.substr(from, at - from));
        if (fn) {
            out += "(void __far *)&" + *fn;
            from = close + 1;
        } else {
            out.append(kHead);
            from = seg;
        }
    }
    out.append(text.substr(from));
    // ... and its own segment as an argument after the number, 0 left alone: SYSDETMG's 2:4064 passes sub_2_4052 as `0x4052,codebreaker_cs()`
    // (and one in the upper half of the segment, `-0x3738`: its 4:DDF0; the line may end before the comma: its 5:AB04)
    static const Regex kBeside("([(,]\\s*)(-?0x[0-9a-fA-F]{1,4})\\s*,\\s*codebreaker_cs\\(\\)(?=\\s*[,)])");
    std::string named;
    std::size_t done = 0;
    kBeside.for_each_match(out, [&](const RegexMatch& m) {
        const std::string_view number = m.group(2);
        const bool below = number.starts_with("-");
        auto value = text::parse_int<std::uint64_t>(number.substr(below ? 3 : 2), 16);
        if (value && below) value = 0x10000 - *value;
        const std::optional<std::string> function = value && *value != 0 ? lookup("", *value) : std::nullopt;
        if (!function) return true;
        named.append(out, done, m.start() - done);
        named += std::format("{0}((uint2)(uint4)(void __far *)&{1}),((uint2)((uint4)(void __far *)&{1} >> 16))", m.group(1), *function);
        done = m.end();
        return true;
    });
    return named + out.substr(done);
}

std::string keep_parameter_block(std::string text) {
    std::size_t body = text.find("\n{");
    const std::size_t open = body == std::string::npos ? std::string::npos : text.find('(');
    const std::size_t close = open == std::string::npos || open > body ? std::string::npos : text.find(")\n", open);
    if (close == std::string::npos || close > body) return text;
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    std::vector<std::string> names, set;
    for (const std::string_view p : text::split(std::string_view(text).substr(open + 1, close - open - 1), ',')) {
        const std::string name(text::trim(p));
        if (name.empty() || !std::ranges::all_of(name, word)) return text;   // (not a K&R heading)
        names.push_back(name);
    }
    bool taken = false;
    for (const std::string& n : names) {
        bool its_address = false, stored = false;
        for (std::size_t at = text.find(n, body); at != std::string::npos; at = text.find(n, at + 1)) {
            const std::size_t end = at + n.size();
            if (word(text[at - 1]) || (end < text.size() && word(text[end]))) continue;
            const std::string_view after = std::string_view(text).substr(end);
            if (text[at - 1] == '&' && text[at - 2] != '&' && !after.starts_with("->") && !after.starts_with("[") && !after.starts_with(".")) {
                std::size_t before = at - 1;
                while (before > 0 && text[before - 1] == ' ') --before;
                if (before > 0 && (text[before - 1] == '(' || text[before - 1] == ',' || text[before - 1] == '=' || text[before - 1] == ')')) its_address = true;
            }
            if (after.starts_with(" = ") && text[at - 1] != '.' && text[at - 1] != '>' && text[at - 1] != '*') stored = true;
        }
        if (its_address) taken = true;
        else if (stored) set.push_back(n);
    }
    if (!taken) return text;
    for (const std::string& n : set)
        for (std::size_t at = text.find(n + ";\n", close); at < body; at = text.find(n + ";\n", at + 1)) {
            const std::size_t line = text.rfind('\n', at) + 1;
            if (word(text[at - 1]) || text.substr(line, at - line).find('(') != std::string::npos) continue;
            text.insert(at, "volatile ");
            body += std::string_view("volatile ").size();
            break;
        }
    return text;
}

std::string name_near_pointers(std::string_view text, const std::function<std::optional<std::string>(std::uint16_t word, std::uint16_t offset)>& lookup) {
    static const Regex kKept("(\\bg_([0-9a-f]{4}) (?:=|==|!=) )(-?0x[0-9a-fA-F]{1,4}|[0-9]{2,5})(?=[;)\\s])");
    std::string made;
    std::size_t done = 0;
    kKept.for_each_match(text, [&](const RegexMatch& m) {
        std::string_view digits = m.group(3);
        const bool below = digits.starts_with("-");
        if (below) digits.remove_prefix(1);
        const bool hex = digits.starts_with("0x");
        const auto word = text::parse_int<std::uint64_t>(m.group(2), 16), value = text::parse_int<std::uint64_t>(hex ? digits.substr(2) : digits, hex ? 16 : 10);
        if (!word || !value || *value > 0xFFFF) return true;
        const auto f = lookup(static_cast<std::uint16_t>(*word), static_cast<std::uint16_t>(below ? 0x10000 - *value : *value));
        if (!f) return true;
        const std::size_t at = m.start() + m.group(1).size();
        made.append(text.substr(done, at - done));
        made += "(uint2)" + *f;
        done = at + m.group(3).size();
        return true;
    });
    return made + std::string(text.substr(done));
}

std::string name_function_numbers(std::string_view text,
                                  const std::function<std::optional<std::string>(std::string_view anchor, std::uint64_t offset)>& lookup) {
    // the segment: a function's by name (its word type in group 1 of the piece, its name in 3), CS, or a variable that is CS all along
    std::string own = "codebreaker_cs\\(\\)";
    std::string out(text);
    static const Regex kCopy("\\b(\\w+) = codebreaker_cs\\(\\);");
    kCopy.for_each_match(out, [&](const RegexMatch& m) {
        const std::string name(m.group(1));
        std::size_t set = 0;
        for (std::size_t at = out.find(name + " = "); at != std::string::npos; at = out.find(name + " = ", at + 1)) set += at == 0 || !text::is_word(out[at - 1]);
        if (set == 1) own += "|" + name + "\\b";
        return true;
    });
    const std::string segment = "(?:\\(\\((uint2|WORD)\\)\\(\\((uint4|DWORD)\\)\\(void __far \\*\\)&(\\w+) >> 16\\)\\)|" + own + ")";
    const std::string number = "(-?0x[0-9a-fA-F]{1,4}|[0-9]{2,5})";
    const auto function_at = [&](std::string_view anchor, std::string_view digits) -> std::optional<std::string> {
        const bool below = digits.starts_with("-");
        if (below) digits.remove_prefix(1);
        const bool hex = digits.starts_with("0x");
        auto value = text::parse_int<std::uint64_t>(hex ? digits.substr(2) : digits, hex ? 16 : 10);
        if (value && below) value = 0x10000 - *value;
        // (a small number is a count far sooner than a place)
        return value && *value >= 0x10 && *value <= 0xFFFF ? lookup(anchor, *value) : std::nullopt;
    };
    const auto named = [](const RegexMatch& m, std::size_t first, const std::string& function) {
        const bool sdk = m.group(first) == "WORD";
        return std::format("(({})({})(void __far *)&{})", sdk ? "WORD" : "uint2", sdk ? "DWORD" : "uint4", function);
    };
    const auto each = [&](const Regex& pattern, const std::function<std::optional<std::string>(const RegexMatch&)>& instead, std::size_t number_at = 2) {   // (that group is replaced)
        std::string made;
        std::size_t done = 0;
        pattern.for_each_match(out, [&](const RegexMatch& m) {
            const std::optional<std::string> s = instead(m);
            if (!s) return true;
            const std::size_t at = m.start() + m.group(1).size();
            made.append(out, done, at - done);
            made += *s;
            done = at + m.group(number_at).size();
            return true;
        });
        if (done != 0) out = made + out.substr(done);
    };
    each(Regex("([(,]\\s*)" + number + "\\s*,\\s*" + segment + "(?=\\s*[,)])"), [&](const RegexMatch& m) -> std::optional<std::string> {
        const auto f = function_at(m.group(5), m.group(2));
        return f ? std::optional<std::string>(named(m, 3, *f)) : std::nullopt;
    });
    each(Regex("([!=]= )" + number + "\\)?\\s*(?:\\|\\||&&)[^|&;]*[!=]= " + segment), [&](const RegexMatch& m) -> std::optional<std::string> {
        const auto f = function_at(m.group(5), m.group(2));
        return f ? std::optional<std::string>(named(m, 3, *f)) : std::nullopt;
    });
    // (joined to one value, the segment first: NetMeeting's MNMUT_ sets its window procedure with `CONCAT22(<segment of UT_INITTASK>,0x5da)`)
    each(Regex("(\\bCONCAT22\\(\\s*" + segment + "\\s*,\\s*)" + number + "(?=\\s*\\))"), [&](const RegexMatch& m) -> std::optional<std::string> {
        const auto f = function_at(m.group(4), m.group(5));
        return f ? std::optional<std::string>(named(m, 2, *f)) : std::nullopt;
    }, 5);
    std::map<std::string, std::pair<std::string, bool>> passed;   // {variable: the segment beside it, spelled the SDK's way}
    const Regex beside("([(,]\\s*)([A-Za-z_]\\w*)\\s*,\\s*" + segment + "(?=\\s*[,)])");
    beside.for_each_match(out, [&](const RegexMatch& m) {
        passed.try_emplace(std::string(m.group(2)), std::string(m.group(5)), m.group(3) == "WORD");
        return true;
    });
    for (const auto& [variable, where] : passed) {
        each(Regex("(\\b" + variable + " = )" + number + "(?=;)"), [&](const RegexMatch& m) -> std::optional<std::string> {
            const auto f = function_at(where.first, m.group(2));
            if (!f) return std::nullopt;
            return std::format("({})({})(void __far *)&{}", where.second ? "WORD" : "uint2", where.second ? "DWORD" : "uint4", *f);
        });
    }
    // ... and one stored beside the segment, set before that in the branches of an if (DEFRAG's sub_3_48DE: `in_AX = 0x6888;` or `in_AX = 0x6642;`, then
    // `*(WORD *)0x826 = in_AX;` and the segment in the word after it. sub_1_6642 stood elsewhere, and the folders of the disk were written by other code)
    if (out.find(">> 16));") == std::string::npos) return out;
    std::vector<std::string> lines;
    for (std::string_view l : text::split(out, '\n')) lines.emplace_back(l);
    static const Regex stores_segment(" = \\(\\((uint2|WORD)\\)\\(\\((uint4|DWORD)\\)\\(void __far \\*\\)&(\\w+) >> 16\\)\\);$");
    static const Regex stores_variable("^\\s*[^=;]*[^=;!<>\\s] = ([A-Za-z_]\\w*);$");
    const auto names = [](std::string_view line, std::string_view variable) {
        for (std::size_t at = line.find(variable); at != std::string_view::npos; at = line.find(variable, at + 1)) {
            const std::size_t end = at + variable.size();
            if ((at == 0 || !text::is_word(line[at - 1])) && (end == line.size() || !text::is_word(line[end]))) return true;
        }
        return false;
    };
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto store = stores_variable.search(lines[i]);
        if (!store) continue;
        const std::string variable(store->group(1));
        for (const std::size_t beside_it : {i + 1, i - 1}) {
            if (beside_it >= lines.size()) continue;   // (before the first line too)
            const auto selector = stores_segment.search(lines[beside_it]);
            if (!selector) continue;
            const std::string anchor(selector->group(3)), word_type(selector->group(1)), long_type(selector->group(2));
            const Regex sets("^(\\s*" + variable + " = )" + number + ";$");
            for (std::size_t j = i; j-- > 0;) {
                if (const auto set = sets.search(lines[j])) {
                    if (const auto f = function_at(anchor, set->group(2))) lines[j] = std::format("{}({})({})(void __far *)&{};", set->group(1), word_type, long_type, *f);
                } else if (names(lines[j], variable)) {
                    break;   // (what was set before this is for this)
                }
            }
            break;
        }
    }
    return text::join(lines, "\n");
}

void whole_file_image(const stdfs::path& original, const stdfs::path& image) {
    const Bytes head = fs::read_file(original);
    if (head.size() < 6) return;
    const std::int64_t pages = static_cast<std::int64_t>(head[4]) | static_cast<std::int64_t>(head[5]) << 8;
    // (signed: a file shorter than 511 bytes is a stub alone)
    if (pages * 512 < static_cast<std::int64_t>(head.size()) - 511) return;   // (a stub alone: nothing to do)
    Bytes file = fs::read_file(image);
    if (file.size() < 6) return;
    const std::uint16_t last = static_cast<std::uint16_t>(file.size() % 512), count = static_cast<std::uint16_t>((file.size() + 511) / 512);
    file[2] = static_cast<std::uint8_t>(last & 0xFF);
    file[3] = static_cast<std::uint8_t>(last >> 8);
    file[4] = static_cast<std::uint8_t>(count & 0xFF);
    file[5] = static_cast<std::uint8_t>(count >> 8);
    fs::write_file(image, file);
}

// ---- the module as one L2 tree --------------------------------------------------------------------------------------------------

ir::Node* module_document(Arena& arena, std::string_view module, const ct::Module16& m, const OrderedMap<std::string, std::string>& assembled,
                          const std::map<std::string, std::string>& stems, const stdfs::path& folder, const std::map<std::int64_t, std::int64_t>& lengths) {
    std::vector<std::pair<core16::SegOff, std::string>> places;
    for (const auto& [va, name] : m.made.by_va()) {
        if (const auto where = m.where.find(static_cast<core16::Va>(va)); where != m.where.end()) places.emplace_back(where->second, name);
    }
    std::sort(places.begin(), places.end());
    std::vector<ir::Node*> units;
    std::map<std::string, std::string> holder;   // asm stem -> the fragment that holds its text
    std::optional<std::string> holder_without_stem;   // (and the one held under no stem)
    for (std::size_t k = 0; k < places.size(); ++k) {
        const auto& [place, name] = places[k];
        std::optional<std::int64_t> end;
        if (k + 1 < places.size() && places[k + 1].first.seg == place.seg) {
            end = places[k + 1].first.off;
        } else if (const auto len = lengths.find(place.seg); len != lengths.end()) {
            end = len->second;
        }
        const ir::Origin origin = ir::OriginSegment{std::string(module), place.seg, place.off};
        if (assembled.contains(name)) {
            ir::MachineFragment frag;
            frag.name = name;
            frag.reason = assembled.at(name);
            frag.syntax = toolchain::old_names::kFragmentSyntax;
            if (end && *end > static_cast<std::int64_t>(place.off)) frag.length = static_cast<std::uint64_t>(*end - place.off);
            const auto stem = stems.find(name);
            std::optional<std::string> held = holder_without_stem;
            if (stem != stems.end()) {
                const auto h = holder.find(stem->second);
                held = h != holder.end() ? std::optional<std::string>(h->second) : std::nullopt;
            }
            if (held) {
                frag.within = *held;
            } else {
                std::error_code ec;
                if (stem != stems.end() && stdfs::is_regular_file(folder / (stem->second + ".asm"), ec)) frag.assembly = read_text_lossy(folder / (stem->second + ".asm"));
                if (stem != stems.end()) holder[stem->second] = name;
                else holder_without_stem = name;
            }
            units.push_back(l2::fragment_node(arena, std::move(frag), origin));
        } else if (const ir::Node* doc = document_of(m, name)) {
            ir::Node* copy = ir::clone(arena, doc);
            copy->origin = std::make_shared<const ir::Origin>(origin);
            units.push_back(copy);
        } else {
            units.push_back(l2::function_node(arena, {.name = name, .text = std::nullopt, .origin = origin}));
        }
    }
    return l2::module_node(arena, units);
}

ir::Node* module_document32(Arena& arena, std::string_view module, const ct::Compilable32& m) {
    std::vector<ir::Node*> units;
    for (const auto& [va, name] : m.by_va) {   // (ascending addresses)
        const ir::Origin origin = ir::OriginVa{std::string(module), static_cast<std::uint64_t>(va)};
        if (const auto doc = m.docs.find(name); doc != m.docs.end() && doc->second != nullptr) {
            ir::Node* copy = ir::clone(arena, doc->second);
            copy->origin = std::make_shared<const ir::Origin>(origin);
            units.push_back(copy);
        } else {
            units.push_back(l2::function_node(arena, {.name = name, .text = std::nullopt, .origin = origin}));
        }
    }
    return l2::module_node(arena, units);
}

bool holds_offset(std::string_view text, std::uint16_t offset) {
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t from = at;
        while (at < text.size() && text::is_word(text[at])) ++at;
        if (at == from) {
            ++at;
            continue;
        }
        if (text[from] < '0' || text[from] > '9') continue;   // (a name)
        std::string_view number = text.substr(from, at - from);
        while (!number.empty() && std::string_view("uUlL").find(number.back()) != std::string_view::npos) number.remove_suffix(1);
        const bool hex = number.starts_with("0x") || number.starts_with("0X");
        if (hex) number.remove_prefix(2);
        const auto value = text::parse_int<std::uint64_t>(number, hex ? 16 : 10);
        if (!value) continue;
        const std::uint16_t low = static_cast<std::uint16_t>(*value);
        if (low == offset || (from > 0 && text[from - 1] == '-' && static_cast<std::uint16_t>(0 - low) == offset)) return true;
    }
    return false;
}

bool reads_original_frame(std::string_view text) {
    // (`codebreaker_stack(int2 *, 0xffa6)`, a place written so: GDI's 1:9900 pushes a driver's arguments round another call, which its C left there and called the
    // driver without them, and the driver took them from what it was returning through)
    static constexpr std::string_view kPlace = "codebreaker_stack(";
    for (std::size_t at = text.find(kPlace); at != std::string_view::npos; at = text.find(kPlace, at + 1)) {
        const std::size_t comma = text.find(", 0x", at), end = text.find_first_of(";\n", at);
        if (comma == std::string_view::npos || comma > end || comma + 8 >= text.size()) continue;
        if (text[comma + 8] == ')' && std::string_view("89abcdef").find(text[comma + 4]) != std::string_view::npos) return true;
    }
    static constexpr std::string_view kAnchor = "codebreaker_entry_sp()";
    for (std::size_t at = text.find(kAnchor); at != std::string_view::npos; at = text.find(kAnchor, at + kAnchor.size())) {
        std::size_t end = at + kAnchor.size(), depth = 0;
        while (end < text.size()) {   // (the sum it begins: to the ; , or ) that closes it)
            const char ch = text[end];
            if (ch == '(') ++depth;
            else if (ch == ')' && depth-- == 0) break;
            else if ((ch == ';' || ch == ',') && depth == 0) break;
            ++end;
        }
        const std::string_view sum = text.substr(at + kAnchor.size(), end - at - kAnchor.size());
        if (sum.find("+ -") != std::string_view::npos) return true;
        // (`(int2)` as the decompiler writes it, which is what the build judges; `(int)` once the text has the SDK's names)
        for (std::size_t h = sum.find(")0x"); h != std::string_view::npos; h = sum.find(")0x", h + 1)) {
            if (!sum.substr(0, h).ends_with("(int") && !sum.substr(0, h).ends_with("(int2")) continue;
            const std::string_view digits = sum.substr(h + 3, 5);   // (four digits, the first 8 or more: a negative word)
            const auto hex = [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; };
            if (digits.size() >= 4 && std::all_of(digits.begin(), digits.begin() + 4, hex) && (digits.size() == 4 || !hex(digits[4])) &&
                std::string_view("89abcdefABCDEF").find(digits[0]) != std::string_view::npos)
                return true;
        }
    }
    return false;
}

std::string service_asked(std::string_view text, std::uint16_t number) {
    static const Regex call(R"(\(\*([A-Za-z_][A-Za-z_0-9]*)\)\(\))");
    std::string out(text), whole, pointer;
    std::size_t calls = 0;
    call.for_each_match(out, [&](const RegexMatch& m) {
        whole = std::string(m.group(0));
        pointer = std::string(m.group(1));
        ++calls;
        return true;
    });
    if (calls != 1) return out;
    out = text::replace_first(out, whole, std::format("(*(codebreaker_service __far *){})({})", pointer, number < 10 ? std::to_string(number) : std::format("0x{:x}", number)));
    // (the number, in the local at the bottom of the frame, is not what the entry's getter is given: it takes nothing)
    static const Regex given(R"(( = \(code __far \*\)sub_[0-9A-F]+_[0-9A-F]+\()(?:0x[0-9a-f]+|[0-9]+)\);)");
    std::string getter, kept;
    given.for_each_match(out, [&](const RegexMatch& m) {
        getter = std::string(m.group(0));
        kept = std::string(m.group(1)) + ");";
        return false;
    });
    return getter.empty() ? out : text::replace_first(out, getter, kept);
}

void not_exported(std::string& text, std::string& header, const std::string& name) {
    text = text::replace_first(text, " __export ", " ");
    header = text::replace_first(header, " __export " + name + "(", " " + name + "(");
}

std::string frame_for_stack_reads(std::string_view text) {
    std::string out(text);
    if (out.find("codebreaker_stack(") == std::string::npos && out.find("codebreaker_entry_sp(") == std::string::npos && out.find("(codebreaker_service __far *)") == std::string::npos)
        return out;
    const std::size_t body = out.find(")\n{\n");
    if (body == std::string::npos || !(out.substr(0, body).ends_with("(") || out.substr(0, body).ends_with("(void"))) return out;
    return out.insert(body + 4, "  volatile int2 codebreaker_framed = 0;\n");
}

std::string second_halves_reloaded(std::string_view text) {
    std::string out(text);
    static const Regex written(R"(\(\*\((?:uint4|int4|xunknown4|[A-Za-z_0-9]+ __far \*) ?\*\)&((?:a|param_)[0-9]+)\) = )");
    std::set<std::string> firsts;
    written.for_each_match(out, [&](const RegexMatch& m) {
        firsts.emplace(m.group(1));
        return true;
    });
    if (firsts.empty()) return out;
    const std::size_t body = out.find("\n{\n");
    if (body == std::string::npos) return out;
    // (the parameters one to a line above the body, `int2 a2;`: the one after a word written as four bytes)
    static const Regex declared(R"(^(?:int2|uint2|xunknown2) ([A-Za-z_0-9]+);$)");
    std::vector<std::string> lines;
    for (const std::string_view l : text::split(std::string_view(out).substr(0, body), '\n')) lines.emplace_back(l);
    bool after = false;
    for (std::string& line : lines) {
        std::string name;
        declared.for_each_match(line, [&](const RegexMatch& m) {
            name = std::string(m.group(1));
            return false;
        });
        if (after && !name.empty()) line = "volatile " + line;
        after = !name.empty() && firsts.contains(name);
    }
    return text::join(lines, "\n") + out.substr(body);
}

std::string read_segments_where_used(std::string_view text) {
    // `WORD unaff_DS = codebreaker_ds();` read once at the top: in real mode (Windows 1.x and 2.x) KERNEL moves the data segment while a call
    // runs -- a heap that grows -- and puts the new one in DS, and in the DS each far frame saved, but not in a copy the function keeps; the
    // original pushed DS where it made the far pointer (Windows 1.01 WRITE's CreateWindow, its class name in the moved segment). The
    // segment is read where it is used, when nothing else is put in the copy and nothing takes its address.
    std::string out(text);
    for (const auto& [name, reader] : {std::pair<std::string_view, std::string_view>{"unaff_DS", "codebreaker_ds()"}, {"unaff_SS", "codebreaker_ss()"}}) {
        const std::string tail = std::string(" ") + std::string(name) + " = " + std::string(reader) + ";";
        const std::vector<std::string_view> lines = text::split(out, '\n');
        std::optional<std::size_t> decl;
        std::string type;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::string_view l = text::trim(lines[i]);
            if (!l.ends_with(tail)) continue;
            const std::string_view t = l.substr(0, l.size() - tail.size());
            if (t.empty() || t.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != std::string_view::npos) continue;
            decl = i;
            type = std::string(t);
            break;
        }
        if (!decl) continue;
        bool kept = true;   // (another value put in it, or its address taken: left as it is)
        for (std::size_t i = 0; i < lines.size() && kept; ++i) {
            if (i == *decl) continue;
            for (std::size_t at = lines[i].find(name); at != std::string_view::npos; at = lines[i].find(name, at + 1)) {
                const std::string_view after = text::trim(lines[i].substr(at + name.size()));
                const bool assigned = after.starts_with("=") && !after.starts_with("==");
                const bool compound = after.size() > 1 && std::string_view("+-*/%&|^<>").find(after[0]) != std::string_view::npos && after[1] == '=' &&
                                      !(after[0] == '<' || after[0] == '>');
                const bool addressed = at > 0 && lines[i][at - 1] == '&' && (at < 2 || lines[i][at - 2] != '&');
                if (assigned || compound || addressed || after.starts_with("++") || after.starts_with("--") ||
                    (at >= 2 && (lines[i].substr(at - 2, 2) == "++" || lines[i].substr(at - 2, 2) == "--")))
                    kept = false;
            }
        }
        if (!kept) continue;
        std::vector<std::string> rest;
        for (std::size_t i = 0; i < lines.size(); ++i)
            if (i != *decl) rest.emplace_back(lines[i]);
        out = text::replace_identifiers(text::join(rest, "\n"), {{std::string(name), "((" + type + ")" + std::string(reader) + ")"}});
        // (an argument by itself needs no cast: the same two bytes)
        const Regex alone("([(,]\\s*)\\(\\((?:int2|uint2|xunknown2|int|WORD)\\)(codebreaker_[ds]s\\(\\))\\)(?=\\s*[,)])");
        std::string plain;
        std::size_t done = 0;
        alone.for_each_match(out, [&](const RegexMatch& m) {
            plain.append(out, done, m.start() - done);
            plain += std::string(m.group(1)) + std::string(m.group(2));
            done = m.end();
            return true;
        });
        out = plain + out.substr(done);
    }
    return out;
}

}  // namespace cb::build::module
