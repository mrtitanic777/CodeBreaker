#include "toolchain/asm/assembly.hpp"

#include <array>
#include <format>
#include <nlohmann/json.hpp>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/io.hpp"
#include "core/json.hpp"
#include "core/process.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"
#include "toolchain/asm/own_assembler.hpp"

namespace cb::build::assembly {
namespace stdfs = std::filesystem;
namespace {

using cb::text::is_word;
using cb::text::is_lower_hex;
char upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

constexpr std::array<std::pair<std::string_view, std::string_view>, 9> kSpelling = {{
    {"pushal", "pushad"}, {"popal", "popad"}, {"int3", "int 3"}, {"retn", "ret"}, {"fwait", "wait"},
    {"pushaw", "pusha"}, {"popaw", "popa"}, {"retfw", "retf"}, {"iretw", "iret"},
}};

// A tool run as the writers use one: the exit code and everything the tool said, or a reason it could not run.
struct Ran {
    bool ok = false;
    std::string log;
};

Ran run_tool(const Tools& tools, std::vector<std::string> argv, const stdfs::path& work) {
    try {
        const process::ProcessResult r = process::run({.argv = std::move(argv), .cwd = work, .env = tools.env, .err = process::Capture::Merge, .timeout = tools.timeout});
        if (r.timed_out) return {false, std::format("timed out after {} s", std::chrono::duration_cast<std::chrono::seconds>(tools.timeout).count())};
        return {r.exit_code == 0, std::string(text::trim(text::from_latin1(r.out)))};
    } catch (const ToolError& e) {   // the program could not be started: the message says why
        return {false, e.what()};
    }
}

}  // namespace

Made assemble(const Tools& tools, const stdfs::path& source, const stdfs::path& work) {
    if (tools.assembler.empty()) return {std::nullopt, "no assembler"};
    const stdfs::path dir = stdfs::absolute(work);   // the assembler runs with this as its working folder
    const stdfs::path obj = dir / (source.stem().string() + ".obj");
    std::error_code ec;
    stdfs::remove(obj, ec);
    const Ran r = run_tool(tools, {fs::to_text(tools.assembler), "-zq", "-fo=" + fs::to_text(obj), fs::to_text(stdfs::absolute(source))}, dir);
    return {r.ok && stdfs::is_regular_file(obj, ec) ? std::optional<stdfs::path>(obj) : std::nullopt, r.log};
}

Made link(const Tools& tools, std::span<const std::string> lines, const stdfs::path& out, const stdfs::path& work) {
    if (tools.linker.empty()) return {std::nullopt, "no linker"};
    const stdfs::path dir = stdfs::absolute(work), target = stdfs::absolute(out);
    stdfs::path script = target;
    script.replace_extension(".lnk");
    std::string body;
    for (const std::string& line : lines) body += line + "\r\n";
    // (the linker runs in `dir`: a target there is named by its file name, so the script is the same on every machine)
    body += "name " + fs::to_text(target.parent_path() == dir ? target.filename() : target) + "\r\n";
    fs::write_text(script, body);
    std::error_code ec;
    stdfs::remove(target, ec);
    const Ran r = run_tool(tools, {fs::to_text(tools.linker), "@" + fs::to_text(script)}, dir);
    return {r.ok && stdfs::is_regular_file(target, ec) ? std::optional<stdfs::path>(target) : std::nullopt, r.log};
}

std::string operands(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const bool starts = text[i] == '0' && i + 1 < text.size() && text[i + 1] == 'x' && (i == 0 || !is_word(text[i - 1]));
        std::size_t end = i + 2;
        if (starts) {
            while (end < text.size() && is_lower_hex(text[end])) ++end;
        }
        if (starts && end > i + 2 && (end == text.size() || !is_word(text[end]))) {
            out += '0';
            for (std::size_t k = i + 2; k < end; ++k) out += upper(text[k]);
            out += 'h';
            i = end;
        } else {
            out += text[i++];
        }
    }
    return out;
}

std::string_view mnemonic(std::string_view name) {
    for (const auto& [from, to] : kSpelling) {
        if (name == from) return to;
    }
    return name;
}

std::optional<StringOp> string_op(std::string_view text) {
    static constexpr std::string_view kPrefixes[] = {"rep ", "repe ", "repne "};
    static constexpr std::string_view kOps[] = {"movs", "cmps", "stos", "lods", "scas", "ins", "outs"};
    // the prefix is optional, and is tried first as the longest that fits, as `rep ` does not begin `repe `
    for (const std::string_view prefix : {kPrefixes[0], kPrefixes[1], kPrefixes[2], std::string_view()}) {
        if (!text.starts_with(prefix)) continue;
        const std::string_view rest = text.substr(prefix.size());
        for (const std::string_view op : kOps) {
            if (!rest.starts_with(op) || rest.size() <= op.size()) continue;
            const char width = rest[op.size()];
            if ((width != 'b' && width != 'w' && width != 'd') || (rest.size() > op.size() + 1 && is_word(rest[op.size() + 1]))) continue;
            return StringOp{prefix, op, width};
        }
    }
    return std::nullopt;
}

std::string instruction(std::string_view name, std::string_view text) {
    static constexpr std::string_view kFarPointers[] = {"les", "lds", "lss", "lfs", "lgs"}, kTables[] = {"lgdt", "lidt", "sgdt", "sidt"},
                                      kFloating[] = {"fadd", "fmul", "fsub", "fsubr", "fdiv", "fdivr"},
                                      kPopping[] = {"faddp", "fmulp", "fsubp", "fsubrp", "fdivp", "fdivrp"}, kPtr = "ptr ";
    const auto is_one_of = [name](const auto& names) { return std::ranges::find(names, name) != std::end(names); };
    std::string word(mnemonic(name)), shown(text);
    const std::size_t comma = text.find(", "), second = comma == std::string_view::npos ? text.size() : comma + 2;
    if (const auto op = string_op(std::string(name) + " "); op && !text.empty()) {
        // the size is said by the operand; the accumulator is not said
        word = std::string(op->prefix) + std::string(op->op);
        if (op->op == "lods" || op->op == "scas") shown = text.substr(second < text.size() ? second : 0);
        else if (op->op == "stos") shown = text.substr(0, comma);
    } else if (is_one_of(kFloating) && text.starts_with("st(") && second == text.size()) {
        shown = "st, " + shown;
    } else if (is_one_of(kPopping) && text.starts_with("st(") && second == text.size()) {
        shown += ", st";
    } else if (const std::size_t at = text.starts_with(kPtr) ? 0 : second; text.substr(at).starts_with(kPtr)) {
        const std::string_view size = is_one_of(kFarPointers) ? (text.starts_with('e') ? "fword ptr " : "dword ptr ") : is_one_of(kTables) ? "fword ptr " : "";   // (fldenv has only one)
        shown = std::format("{}{}{}", text.substr(0, at), size, text.substr(at + kPtr.size()));
    }
    return std::string(text::rtrim(std::format("{:<6} {}", word, operands(shown))));
}

bool has_another_encoding_in_masm(ByteView code) {
    const std::size_t at = !code.empty() && code[0] == 0x66 ? 1 : 0;
    if (code.size() != at + 2 || code[at + 1] < 0xC0) return false;
    const std::uint8_t op = code[at];
    return op == 0x38 || op == 0x3A || op == 0x86 || op == 0x87;
}

std::string with_its_index_said(std::string_view text) {
    static const Regex index(R"((\[[^\]]*?\be(?:ax|bx|cx|dx|si|di|bp|sp) \+ e(?:ax|bx|cx|dx|si|di|bp))(?![*\w]))");
    return index.replace_first(text, "$1*1");
}

std::vector<std::string> data_lines(ByteView data, std::size_t per_line) {
    std::vector<std::string> out;
    const auto plain = [&](ByteView chunk) {
        for (std::size_t k = 0; k < chunk.size(); k += per_line) {
            std::string line = "        db   ";
            const ByteView part = chunk.subspan(k, std::min(per_line, chunk.size() - k));
            for (std::size_t i = 0; i < part.size(); ++i) line += std::format("{}0{:02X}h", i ? ", " : "", part[i]);
            out.push_back(std::move(line));
        }
    };
    const auto printable = [](std::uint8_t b) { return b >= 0x20 && b <= 0x7E && b != 0x27; };   // everything but the quote
    std::size_t at = 0, i = 0;
    while (i < data.size()) {
        if (!printable(data[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < data.size() && printable(data[end])) ++end;
        if (end - i < 5) {
            i = end;
            continue;
        }
        plain(data.subspan(at, i - at));
        const std::string_view run = as_text(data.subspan(i, end - i));
        for (std::size_t k = 0; k < run.size(); k += 60) out.push_back("        db   '" + std::string(run.substr(k, 60)) + "'");
        at = i = end;
    }
    plain(data.subspan(at));
    return out;
}

namespace {

// Whose answers they are, with a number to raise when what was answered before holds no more (the answers of other numbers are forgotten).
// Our own assembler does not choose as Open Watcom's did, so an answer of one says nothing of the other.
std::string_view answers_of(Mode mode, bool is_ours) {
    switch (mode) {
        case Mode::Flat32: return is_ours ? "flat32 ours 1" : "flat32 2";
        case Mode::Real16: return is_ours ? "real16 ours 1" : "real16 2";
        case Mode::Own16: break;
    }
    return "own16 1";
}

bool is_kept(std::string_view key) {
    const std::string_view whose = key.substr(0, key.find('|'));
    for (const Mode mode : {Mode::Flat32, Mode::Real16, Mode::Own16})
        if (whose == answers_of(mode, true) || whose == answers_of(mode, false)) return true;
    return false;
}

// What the file of known probes calls one: whose answer, the text, and the two byte strings of the candidate.
std::string probe_key(const Candidate& c, std::string_view whose) {
    return std::format("{}|{}|{}|{}", whose, c.text, crypto::to_hex(c.original), crypto::to_hex(c.mask));
}

// The line numbers of the assembler's errors: "file.asm(12): Error! E032 ...".
std::set<int> error_lines(std::string_view messages) {
    std::set<int> lines;
    for (std::size_t i = messages.find('('); i != std::string_view::npos; i = messages.find('(', i + 1)) {
        std::size_t j = i + 1;
        while (j < messages.size() && messages[j] >= '0' && messages[j] <= '9') ++j;
        if (j == i + 1 || j >= messages.size() || messages[j] != ')') continue;
        std::size_t k = j + 1;
        while (k < messages.size() && text::is_space(messages[k])) ++k;
        if (k >= messages.size() || messages[k] != ':') continue;
        ++k;
        while (k < messages.size() && text::is_space(messages[k])) ++k;
        if (!messages.substr(k).starts_with("Error")) continue;
        if (const auto n = text::parse_int<int>(messages.substr(i + 1, j - i - 1))) lines.insert(*n);
    }
    return lines;
}

// What our own assembler makes of each candidate; one that it refuses is not there.
std::map<Candidate, Bytes> assembled_by_ours(const std::vector<Candidate>& candidates, const std::set<std::string>& labels, const std::set<std::string>& near) {
    std::map<Candidate, Bytes> out;
    std::set<Candidate> refused;
    for (;;) {
        std::vector<std::string> lines = {"PC segment para public use16 'PCODE'"};
        for (const std::string& n : labels) lines.push_back(std::format("extrn {}:{}", n, near.contains(n) ? "near" : "byte"));
        std::map<int, const Candidate*> line_of;
        for (const Candidate& c : candidates) {
            if (refused.contains(c)) continue;
            lines.push_back(c.text);
            line_of[static_cast<int>(lines.size())] = &c;
        }
        lines.push_back("nop");   // (the end of the last one)
        const Assembled made = assemble_own(text::join(lines, "\n"), "probe.asm");
        if (made.object) {
            const std::map<std::uint32_t, Bytes> code = last_segment_data(*made.object);
            const Bytes none;
            const Bytes& bytes = code.empty() ? none : code.begin()->second;
            for (std::size_t i = 0; i + 1 < made.lines.size(); ++i) {
                const auto at = line_of.find(static_cast<int>(made.lines[i].line));
                const std::size_t from = made.lines[i].offset, to = made.lines[i + 1].offset;
                if (at != line_of.end() && from <= to && to <= bytes.size())
                    out[*at->second] = Bytes(bytes.begin() + static_cast<std::ptrdiff_t>(from), bytes.begin() + static_cast<std::ptrdiff_t>(to));
            }
            return out;
        }
        const std::size_t before = refused.size();
        for (const int line : error_lines(made.log))
            if (const auto at = line_of.find(line); at != line_of.end()) refused.insert(*at->second);
        if (refused.size() == before) return out;   // (nothing is known good)
    }
}

}  // namespace

// In the file of what is known: its refusals are each instruction's own.
static constexpr const char* kProbesMark = " refusals are sure";

std::map<std::string, bool> Prober::known() const {
    std::map<std::string, bool> out;
    try {
        const Json doc = json::load(known_file_);
        if (!doc.is_object()) return out;
        // (a file without the mark is of a time when a program of more than 2048 different instructions had all of them written down as refused:
        // what it says cannot be assembled is asked again)
        const bool sure = doc.contains(kProbesMark);
        for (auto it = doc.begin(); it != doc.end(); ++it)
            if (it.key() != kProbesMark && (sure || !it.value().is_boolean() || it.value().get<bool>())) out[it.key()] = it.value().is_boolean() ? it.value().get<bool>() : !it.value().is_null();
    } catch (const IoError&) {
        out.clear();   // no file yet
    } catch (const ParseError&) {
        out.clear();   // a damaged file knows nothing; it is written afresh
    }
    return out;
}

std::set<Candidate> Prober::probe(std::span<const Candidate> candidates, const std::set<std::string>& labels, const std::set<std::string>& near,
                                  const stdfs::path& outdir, Mode mode) {
    const std::lock_guard<std::mutex> one_at_a_time(mutex_);   // the probes share the file of what is known
    std::map<std::string, bool> known = this->known();
    std::erase_if(known, [](const auto& answer) { return !is_kept(answer.first); });
    const std::string_view whose = answers_of(mode, !tools_.assembler.empty() && !tools_.assembler.has_parent_path());   // (the bare name: this program does its work)
    const std::set<Candidate> wanted(candidates.begin(), candidates.end());
    std::vector<Candidate> todo;
    for (const Candidate& c : wanted) {
        if (!known.contains(probe_key(c, whose))) todo.push_back(c);
    }
    // (which bytes an instruction has outside its patched fields, against the original's)
    const auto same = [](const Candidate& c, ByteView out) {
        Bytes outside;
        for (std::size_t i = 0; i < out.size() && i < c.mask.size(); ++i) {
            if (c.mask[i] == 0) outside.push_back(out[i]);
        }
        return out.size() == c.mask.size() && outside == c.original;
    };
    if (mode == Mode::Own16 && !todo.empty()) {
        const std::map<Candidate, Bytes> made = assembled_by_ours(todo, labels, near);
        for (const Candidate& c : todo) {
            const auto at = made.find(c);
            known[probe_key(c, whose)] = at != made.end() && same(c, at->second);
        }
        todo.clear();
    }
    const std::string use = mode == Mode::Flat32 ? "use32" : "use16";
    constexpr std::size_t kRoom = 32;   // bytes for each instruction
    const auto probe_file = [&](std::span<const Candidate> of_file) {
        std::set<Candidate> refused;
        for (int attempt = 0; attempt < 16; ++attempt) {
            std::vector<std::string> lines = mode == Mode::Flat32 ? std::vector<std::string>{".386p", ".model flat"} : std::vector<std::string>{".386p"};
            lines.push_back("PD segment para public " + use + " 'PXCODE'");
            for (const std::string& n : labels) lines.push_back(n + " label " + (near.contains(n) ? "near" : "byte"));
            lines.push_back("PD ends");
            lines.push_back("PC segment para public " + use + " 'PCODE'");
            if (mode == Mode::Real16) lines.push_back("        assume cs:PC, ds:nothing, es:nothing, ss:nothing");
            std::map<int, const Candidate*> line_of;   // the line of the source each candidate's instruction is on
            for (std::size_t n = 0; n < of_file.size(); ++n) {
                lines.push_back("        org  " + std::to_string(kRoom * n));
                line_of[static_cast<int>(lines.size()) + 1] = &of_file[n];
                lines.push_back("        " + (refused.contains(of_file[n]) ? std::string("nop") : of_file[n].text));
            }
            lines.push_back("PC ends");
            lines.push_back("end");

            const stdfs::path src = outdir / "probe.asm";
            std::string body;
            for (const std::string& line : lines) body += line + "\r\n";
            fs::write_file(src, text::to_latin1(body));
            const Made made = assemble(tools_, src, outdir);
            if (made.file) {
                const std::map<std::uint32_t, Bytes> got = last_segment_data(fs::read_file(*made.file));
                for (std::size_t n = 0; n < of_file.size(); ++n) {
                    const Candidate& c = of_file[n];
                    const auto at = got.find(static_cast<std::uint32_t>(kRoom * n));
                    const ByteView out = at == got.end() ? ByteView() : ByteView(at->second);
                    known[probe_key(c, whose)] = !refused.contains(c) && same(c, out);
                }
                return;
            }
            std::set<Candidate> failed;
            for (const int line : error_lines(made.log)) {
                if (const auto it = line_of.find(line); it != line_of.end()) failed.insert(*it->second);
            }
            if (failed.empty()) return;   // the probe file itself is refused: nothing is known good, and nothing is written down
            refused.insert(failed.begin(), failed.end());
        }
    };
    constexpr std::size_t kInOneFile = 2000;   // (a 16-bit segment has room for 2048: more instructions go to more files)
    for (std::size_t at = 0; at < todo.size(); at += kInOneFile) probe_file(std::span(todo).subspan(at, std::min(kInOneFile, todo.size() - at)));
    Json doc = Json::object();
    doc[kProbesMark] = true;
    for (const auto& [key, value] : known) doc[key] = value;   // sorted, so the file is the same whenever it is written
    fs::make_dirs(known_file_.parent_path());
    json::save(known_file_, doc, json::Style::PythonCompatible);

    std::set<Candidate> good;
    for (const Candidate& c : wanted) {
        if (const auto it = known.find(probe_key(c, whose)); it != known.end() && it->second) good.insert(c);
    }
    return good;
}

std::map<std::uint32_t, Bytes> last_segment_data(ByteView object) {
    std::map<std::size_t, std::map<std::uint32_t, Bytes>> chunks;   // segment index -> offset -> data
    std::size_t i = 0, segments = 0;
    const std::size_t n = object.size();
    while (i + 3 <= n) {
        const std::uint8_t kind = object[i];
        const std::size_t end = i + 3 + (object[i + 1] | (static_cast<std::size_t>(object[i + 2]) << 8));
        if (end > n) break;
        if (kind == 0x98 || kind == 0x99) {
            ++segments;
        } else if (kind == 0xA0 || kind == 0xA1) {   // LEDATA: segment index, offset, data, checksum
            const std::size_t width = kind == 0xA1 ? 4 : 2;
            const std::size_t q = i + 4;
            if (q + width + 1 > end) throw FormatError("omf", i, "a data record too short to hold its offset");
            std::uint32_t off = 0;
            for (std::size_t b = 0; b < width; ++b) off |= static_cast<std::uint32_t>(object[q + b]) << (8 * b);
            chunks[object[i + 3]][off] = Bytes(object.begin() + static_cast<std::ptrdiff_t>(q + width), object.begin() + static_cast<std::ptrdiff_t>(end - 1));
        }
        i = end;
    }
    std::map<std::uint32_t, Bytes> out;
    const auto last = chunks.find(segments);
    if (last == chunks.end()) return out;
    std::optional<std::uint32_t> open;   // the record being extended
    for (const auto& [off, data] : last->second) {
        if (open && *open + out[*open].size() == off) {
            Bytes& joined = out[*open];
            joined.insert(joined.end(), data.begin(), data.end());
        } else {
            out[off] = data;
            open = off;
        }
    }
    return out;
}

}  // namespace cb::build::assembly
