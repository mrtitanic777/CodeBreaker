// build/module_microsoft.cpp -- a 32-bit module's second build, with Microsoft's tools of the time (module_microsoft.hpp).
#include "build/module_microsoft.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <format>
#include <map>
#include <system_error>

#include "build/microsoft_cpp.hpp"
#include "build/module_internal.hpp"
#include "build/resources.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "decompile/data.hpp"
#include "formats/pe.hpp"
#include "symbols/libraries/coff.hpp"

namespace cb::build::module::microsoft {

namespace {

namespace stdfs = std::filesystem;
namespace coff = symbols::libraries::coff;

constexpr std::string_view kSharedSection = "CBSHARED";   // what all processes share, where a module has other data too

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '@' || c == '?' || c == '$'; }
bool all_hex(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](unsigned char c) { return std::isxdigit(c) != 0; }); }
bool all_digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](unsigned char c) { return std::isdigit(c) != 0; }); }

// ---- the tools ------------------------------------------------------------------------------------------------------------

struct Ran {
    bool ok = false;
    std::string said;
};
Ran run(const stdfs::path& exe, std::vector<std::string> args, const stdfs::path& folder, const Tools& tools) {
    process::ProcessSpec spec;
    spec.argv.push_back(fs::to_text(exe));
    spec.argv.insert(spec.argv.end(), std::make_move_iterator(args.begin()), std::make_move_iterator(args.end()));
    spec.cwd = folder;
    // (the compiler finds its passes, and the linker its DLLs, by PATH; a CL or LINK variable of the user's would add options)
    spec.env["PATH"] = fs::to_text(tools.compiler) + ";" + fs::to_text(tools.linker) + ";" + env::inherited("PATH").value_or("");
    spec.env["LIB"] = fs::to_text(tools.libraries);
    spec.env_remove = {"INCLUDE", "CL", "LINK", "ML"};
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::minutes(10);   // (a hang only: on a busy computer one of thousands took more than two, and nothing was linked)
    const process::ProcessResult r = process::run(spec);
    std::string said = text::from_latin1(r.out);
    if (r.timed_out) said += " (stopped after ten minutes)";
    return {r.exit_code == 0 && !r.timed_out, std::move(said)};
}

// The lines of a tool's output that say what is wrong, the first few.
std::string errors_of(std::string_view said) {
    std::vector<std::string> out;
    for (const std::string_view line : text::lines(said))
        if (line.find("error") != std::string_view::npos && out.size() < 3) out.emplace_back(text::trim(line));
    return out.empty() ? std::string(text::trim(said).substr(0, 200)) : text::join(out, "; ");
}

// ---- the C ----------------------------------------------------------------------------------------------------------------

constexpr std::string_view kEight = "struct codebreaker_eight";

// What OpenWatcom writes and Microsoft's compilers of the time do not: `long long`, `ULL`.
std::string c_text(std::string_view text, bool has_int64) {
    std::string out = text::replace_all(text, "\r", "");
    if (has_int64) {
        out = text::replace_all(out, "long long", "__int64");
    } else {
        // (as a structure eight bytes keep their size and come back in EDX:EAX, and arithmetic on them is an error instead of wrong)
        out = text::replace_all(out, "unsigned long long", kEight);
        out = text::replace_all(out, "long long", kEight);
    }
    std::string done;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const bool suffix = out.compare(i, 3, "ULL") == 0 && i > 0 && std::isxdigit(static_cast<unsigned char>(out[i - 1])) && (i + 3 == out.size() || !name_char(out[i + 3]));
        if (suffix) {
            done += has_int64 ? "ui64" : "UL";
            i += 2;
        } else {
            done += out[i];
        }
    }
    return done;
}

// How a function takes its arguments where neither __stdcall nor __cdecl says it: OpenWatcom is told by a `#pragma aux` behind the declaration.
struct Convention {
    bool said = false;              // Microsoft's compilers have a word for it
    bool object = false;            // the first argument in ECX and the others on the stack: a C++ method, as C sees it
    std::size_t parameters = 0;
};

// The parameters of a heading or a declaration, one by one ("" and "void": none).
std::vector<std::string_view> parameters_of(std::string_view heading) {
    std::vector<std::string_view> out;
    const std::size_t open = heading.find('('), close = heading.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close <= open) return out;
    int depth = 0;
    std::size_t from = open + 1;
    for (std::size_t i = from; i <= close; ++i) {
        if (heading[i] == '(') ++depth;
        if (heading[i] == ')' && i < close) --depth;
        if (i != close && (heading[i] != ',' || depth != 0)) continue;
        const std::string_view one = text::trim(heading.substr(from, i - from));
        if (!one.empty() && one != "void") out.push_back(one);
        from = i + 1;
    }
    return out;
}

// `#pragma aux sub_001000 "_*" parm routine [ecx] value [eax] ...` behind `declaration`.
Convention convention_of(std::string_view pragma, std::string_view declaration) {
    Convention c;
    c.parameters = parameters_of(declaration).size();
    const std::size_t parm = pragma.find(" parm routine ");
    const std::size_t value = std::min(pragma.find(" value [eax] modify "), pragma.find(" modify "));   // (none is said of a result not in EAX: a float)
    if (parm == std::string_view::npos || value == std::string_view::npos || value < parm) return c;
    const std::string_view registers = text::trim(pragma.substr(parm + 14, value - parm - 14));
    c.said = registers == "[ecx]" || registers == "[ecx] [edx]";
    c.object = registers == "[ecx]" && c.parameters > 1;
    return c;
}

// `int4 f(int4 self,int4 a1)` as a __fastcall, which takes its first two arguments in ECX and EDX: a method's EDX holds nothing.
std::string fast_heading(std::string_view heading, std::string_view name, bool object) {
    const std::size_t at = heading.find(std::string(name) + "(");
    if (at == std::string_view::npos) return std::string(heading);
    std::string out = std::string(heading.substr(0, at)) + "__fastcall " + std::string(name) + "(";
    std::vector<std::string> parameters;
    for (const std::string_view p : parameters_of(heading.substr(at))) parameters.emplace_back(p);
    if (object && !parameters.empty()) parameters.insert(parameters.begin() + 1, "int codebreaker_edx");
    return out + (parameters.empty() ? "void" : text::join(parameters, ",")) + ")";
}

// The calls of a method, with nothing for EDX put in: `#define f(p0,p1) (f)(p0,0,p1)`.
std::string method_call(std::string_view name, std::size_t parameters) {
    std::vector<std::string> names;
    for (std::size_t i = 0; i < parameters; ++i) names.push_back(std::format("p{}", i));
    std::vector<std::string> given = names;
    given.insert(given.begin() + 1, "0");
    return std::format("#define {}({}) ({})({})\n", name, text::join(names, ","), name, text::join(given, ","));
}

// A declaration with its bracket right behind the name: some are written `int4 f (int4 self);`, and what is known of f was not found for them.
std::string closed_up(std::string_view line) {
    const std::size_t open = line.find('(');
    if (!line.ends_with(");") || open == std::string_view::npos || open < 2 || line[open - 1] != ' ' || !name_char(line[open - 2]) || line.starts_with("#") || line.starts_with("typedef"))
        return std::string(line);
    if (open + 1 < line.size() && line[open + 1] == '*') return std::string(line);   // (a pointer to a function)
    std::size_t end = open;
    while (end > 0 && line[end - 1] == ' ') --end;
    return std::string(line.substr(0, end)) + std::string(line.substr(open));
}

// The functions of the header a `#pragma aux` speaks of.
std::map<std::string, Convention> conventions_of(std::string_view header) {
    std::map<std::string, Convention> out;
    std::string before;
    for (const std::string_view line : text::lines(header)) {
        if (line.starts_with("#pragma aux ")) {
            const std::string_view name = line.substr(12, line.find(' ', 12) - 12);
            if (before.find(std::string(name) + "(") != std::string_view::npos) out[std::string(name)] = convention_of(line, before);
            else if (line.find(" parm ") != std::string_view::npos) out.try_emplace(std::string(name));   // (not lost: C that calls it does not compile)
        }
        before = closed_up(line);
    }
    return out;
}

// Where `name` and the bracket of its parameters are in a function's text, what is between them (a space, a line's end) taken out.
std::size_t close_heading(std::string& text, const std::string& name) {
    for (std::size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
        const std::size_t end = at + name.size(), open = text.find_first_not_of(" \t\r\n", end);
        if ((at > 0 && name_char(text[at - 1])) || open == std::string::npos || text[open] != '(') continue;
        text.erase(end, open - end);
        return at;
    }
    return std::string::npos;
}

// ---- the original's bytes ---------------------------------------------------------------------------------------------------

std::uint32_t word32(ByteView b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}
void put16(Bytes& b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32(Bytes& b, std::uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}
void set32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}

// Whether an object's code is the original's at `rva`, the fields the linker fills in left out. (What is behind the function up to the
// next one, INT 3 or NOP, is no part of it.)
bool same_code(const Bytes& object, const formats::pe::Image& original, std::uint64_t rva) {
    const coff::Object o = coff::Object::parse(object);
    for (const coff::Section& s : o.sections()) {
        if ((s.chars & coff::kSectionCode) == 0 || s.size == 0) continue;
        const ByteView raw = o.raw_data(s);
        Bytes ours(raw.begin(), raw.end());
        std::vector<bool> filled(ours.size());
        for (const coff::Relocation& r : o.relocations(s))
            for (std::size_t i = r.offset; i < std::min<std::size_t>(ours.size(), r.offset + 4ULL); ++i) filled[i] = true;
        while (!ours.empty() && !filled[ours.size() - 1] && (ours.back() == 0xCC || ours.back() == 0x90)) ours.pop_back();
        const std::optional<ByteView> theirs = original.read_rva(rva, ours.size());
        if (!theirs) return false;
        for (std::size_t i = 0; i < ours.size(); ++i)
            if (!filled[i] && ours[i] != (*theirs)[i]) return false;
        return !ours.empty();
    }
    return false;
}

// ---- the build's working folder -----------------------------------------------------------------------------------------------

// What the build told our linker (m.lnk).
struct Lines {
    struct Imported {
        std::string symbol, module, name;   // name "" = by number
        std::uint16_t number = 0;
    };
    std::vector<Imported> imports;
    std::map<std::uint64_t, std::string> exports;   // {ordinal: the symbol}
    std::set<std::string> files;                    // the objects, "f0003"
    std::string entry, module, resources;
    bool shared_data = false, shared_bss = false;   // all it writes is every process's
    bool shared_apart = false;                      // some of it is: that has a segment of its own (SHELL32)
};

std::string unquoted(std::string_view s) { return std::string(text::trim(s, "' ")); }

}  // namespace

std::pair<std::string, std::string> imported_from(std::string_view s) {
    std::size_t dot = s.find("'.");   // (behind the module's quote: a module's own name may have a dot)
    if (dot != std::string_view::npos) ++dot;
    else dot = s.rfind('.');
    if (dot == std::string_view::npos) return {};
    return {unquoted(s.substr(0, dot)), unquoted(s.substr(dot + 1))};
}

namespace {

Lines read_lines(std::string_view text) {
    Lines out;
    for (const std::string_view raw : text::lines(text)) {
        const std::string_view line = text::trim(raw);
        const auto after = [&](std::string_view prefix) -> std::optional<std::string_view> {
            return line.starts_with(prefix) ? std::optional(line.substr(prefix.size())) : std::nullopt;
        };
        if (const auto rest = after("import ")) {   // import '_X@0' 'KERNEL32'.'CloseHandle'    import '_X@0' 'KERNEL32'.35
            const std::size_t space = rest->find(' ');
            if (space == std::string_view::npos) continue;
            const auto [module, name] = imported_from(rest->substr(space));
            if (name.empty()) continue;
            Lines::Imported i{unquoted(rest->substr(0, space)), module, name, 0};
            if (all_digits(i.name)) {
                i.number = static_cast<std::uint16_t>(text::parse_int<int>(i.name).value_or(0));
                i.name.clear();
            }
            out.imports.push_back(std::move(i));
        } else if (const auto e = after("export ")) {   // export Name.12='_Name@4'
            const std::size_t equals = e->find('=');
            const std::size_t dot = e->substr(0, equals).rfind('.');
            if (equals == std::string_view::npos || dot == std::string_view::npos) continue;
            const std::string_view number = e->substr(dot + 1, equals - dot - 1);
            const std::string_view symbol = e->substr(equals + 1);
            out.exports[text::parse_int<std::uint64_t>(number).value_or(0)] = unquoted(symbol.substr(0, symbol.find("' ") == std::string_view::npos ? symbol.size() : symbol.find("' ") + 1));
        } else if (const auto f = after("file ")) {
            out.files.insert(std::string(f->substr(0, f->rfind('.'))));
        } else if (const auto s = after("option start=")) {
            out.entry = unquoted(*s);
        } else if (const auto m = after("option modname=")) {
            out.module = unquoted(*m);
        } else if (const auto r = after("option resource=")) {
            out.resources = unquoted(*r);
        } else if (line.starts_with("segment ") && line.ends_with(" shared")) {
            if (line.find(decompile::data::kSharedSegment) != std::string_view::npos) out.shared_apart = true;
            else (line.find("'BSS'") != std::string_view::npos ? out.shared_bss : out.shared_data) = true;
        }
    }
    return out;
}

// A piece of the assembly source: a function, or what is linked beside the functions.
struct Piece {
    std::string symbol;
    std::vector<std::string> lines;
    std::optional<std::uint64_t> address;   // of its first label
    std::vector<std::string> inner;         // the functions further on in it: what stands before each runs on into it
};

std::optional<std::uint64_t> label_address(std::string_view label) {
    if (label.size() < 5 || (label[0] != 'L' && label[0] != 'D') || !all_hex(label.substr(1))) return std::nullopt;
    return text::parse_int<std::uint64_t>(label.substr(1), 16);
}

std::string_view without_comment(std::string_view line);
std::vector<std::string> symbols_of(std::string_view line);
std::vector<std::string_view> operands_of(std::string_view s);

// Does what these lines hold run on into whatever stands behind them? (`mov cl, 10` before the body that several thunks share.) The int3 the
// original fills up with say nothing; bytes that are not read as instructions may be a jump over their neighbour, so they stay with it.
bool runs_on(const std::vector<std::string>& lines) {
    for (std::size_t n = lines.size(); n-- > 0;) {
        const std::string_view line = text::trim(without_comment(lines[n]));
        if (line.empty() || line.ends_with(":") || line.starts_with("global ") || line == "int3" || line.find(" equ $") != std::string_view::npos) continue;
        const std::string_view mnemonic = line.substr(0, line.find(' '));
        if (mnemonic == "db") {
            const std::vector<std::string_view> values = operands_of(line.substr(2));
            if (std::ranges::all_of(values, [](std::string_view v) { return text::iequals(v, "0xcc") || text::iequals(v, "0cch"); })) continue;
        }
        return !mnemonic.starts_with("ret") && !mnemonic.starts_with("iret") && mnemonic != "jmp" && mnemonic != "dd";
    }
    return false;
}

// `jecxz` and `loop` reach 127 bytes and no further, so MASM takes no label of another file for them: a piece that has one to a neighbour's label is one with
// it. (USER32's EnumChildWindows, among several that share their ends.)
void join_short_jumps(std::vector<Piece>& pieces) {
    constexpr std::size_t kNear = 8;   // pieces apart
    for (std::size_t n = 0; n < pieces.size(); ++n) {
        std::size_t first = n, last = n;
        for (const std::string& l : pieces[n].lines) {
            const std::string_view line = text::trim(without_comment(l));
            const std::size_t bytes = line.starts_with("db ") ? line.find("-($+1)") : std::string_view::npos;   // (`db 0x74`, `db L1000-($+1)`: a short jump by its bytes)
            if (bytes == std::string_view::npos && !line.starts_with("jecxz ") && !line.starts_with("jcxz ") && !line.starts_with("loop")) continue;
            const std::string label = std::string(bytes == std::string_view::npos ? line.substr(line.rfind(' ') + 1) : text::trim(line.substr(3, bytes - 3))) + ":";
            const auto has = [&](const Piece& p) { return std::ranges::find(p.lines, label) != p.lines.end(); };
            if (has(pieces[n])) continue;
            for (std::size_t d = 1; d <= kNear; ++d) {
                if (n + d < pieces.size() && has(pieces[n + d])) last = std::max(last, n + d);
                else if (n >= d && has(pieces[n - d])) first = std::min(first, n - d);
                else continue;
                break;
            }
        }
        if (first == last) continue;
        Piece& whole = pieces[first];
        for (std::size_t i = first + 1; i <= last; ++i) {
            whole.inner.push_back(pieces[i].symbol);
            whole.lines.push_back("global " + pieces[i].symbol);
            whole.inner.insert(whole.inner.end(), pieces[i].inner.begin(), pieces[i].inner.end());
            whole.lines.insert(whole.lines.end(), pieces[i].lines.begin(), pieces[i].lines.end());
        }
        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(first) + 1, pieces.begin() + static_cast<std::ptrdiff_t>(last) + 1);
        n = first - 1;   // (once more: what it is made of may name others')
    }
}

// The assembly source cut into its pieces. (A place inside a function that others name, `global _codebreaker_at_...`, begins none, unless it is
// what the source begins with: SS3DFO.SCR has numbers in front of its first function.)
std::vector<Piece> pieces_of(std::string_view source) {
    std::vector<Piece> out;
    bool code = false;
    for (const std::string_view raw : text::lines(source)) {
        const std::string_view line = text::rtrim(raw);
        if (line.starts_with("segment ")) {
            code = true;
            continue;
        }
        if (!code || line.starts_with("group ")) continue;
        if (line.starts_with("global ")) {
            const std::string_view symbol = text::trim(line.substr(7));
            if (out.empty() || !symbol.starts_with("_codebreaker_at_")) {
                if (out.empty() || !runs_on(out.back().lines)) {
                    out.push_back({std::string(symbol), {}, std::nullopt, {}});
                    continue;
                }
                out.back().inner.emplace_back(symbol);   // (the linker would put its filling between the two)
            }
        }
        if (line.starts_with("extern ") || out.empty()) continue;
        if (!out.back().address && line.ends_with(":")) out.back().address = label_address(line.substr(0, line.size() - 1));
        out.back().lines.emplace_back(line);
    }
    // `L401003 equ $-0x2`, a place inside what stands before it: MASM's EQU would keep the text, and its `$` mean another place wherever it is used. So the
    // label is written there, or left out where nothing names it (DPLAY's tables that reach past the end).
    std::set<std::string> named;
    for (const Piece& p : out)
        for (const std::string& l : p.lines)
            if (l.find(" equ $") == std::string::npos && !l.ends_with(":"))
                for (std::string& s : symbols_of(without_comment(l))) named.insert(std::move(s));
    for (Piece& p : out) {
        std::vector<std::string> lines;
        for (std::string& l : p.lines) {
            const std::size_t equ = l.find(" equ $");
            const std::string distance = equ == std::string::npos ? std::string() : std::string(text::trim(without_comment(l).substr(equ + 6)));
            if (equ == std::string::npos || (!distance.empty() && distance[0] != '-' && distance[0] != '+')) {
                lines.push_back(std::move(l));
                continue;
            }
            const std::string name(text::trim(std::string_view(l).substr(0, equ)));
            if (!named.contains(name)) continue;
            if (distance.empty()) lines.push_back(name + ":");
            else lines.insert(lines.end(), {"org $" + distance, name + ":", "org $" + std::string(distance[0] == '-' ? "+" : "-") + distance.substr(1)});
        }
        p.lines = std::move(lines);
    }
    join_short_jumps(out);
    return out;
}

// ---- NASM's operands as MASM's --------------------------------------------------------------------------------------------------

constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kSizes = {
    {{"byte", "BYTE"}, {"word", "WORD"}, {"dword", "DWORD"}, {"qword", "QWORD"}, {"tword", "TBYTE"}}};
constexpr std::array<std::string_view, 30> kRegisters = {"al", "ah", "ax", "eax", "bl", "bh", "bx", "ebx", "cl", "ch", "cx", "ecx", "dl", "dh", "dx",
                                                         "edx", "si", "esi", "di", "edi", "bp", "ebp", "sp", "esp", "cs", "ds", "es", "ss", "fs", "gs"};
bool is_register(std::string_view s) {
    return std::ranges::find(kRegisters, s) != kRegisters.end() || ((s.starts_with("cr") || s.starts_with("dr")) && s.size() == 3 && std::isdigit(static_cast<unsigned char>(s[2])));
}
bool is_symbol(std::string_view s) { return !s.empty() && name_char(s[0]) && !std::isdigit(static_cast<unsigned char>(s[0])) && !is_register(s); }

// `0x1f` as `1Fh`, NASM's own words that say how to encode a displacement left out, brackets of a sum taken off (`L1000-($+1)` is `L1000-$-1`).
std::string expression(std::string_view s) {
    std::string out;
    std::vector<bool> turned = {false};   // (for each bracket still open: a minus stands in front of it)
    for (std::size_t i = 0; i < s.size();) {
        if (!name_char(s[i])) {
            if (s[i] == '(') turned.push_back(turned.back() != text::rtrim(out).ends_with("-"));
            else if (s[i] == ')') turned.resize(std::max<std::size_t>(1, turned.size() - 1));
            else if (turned.back() && (s[i] == '+' || s[i] == '-')) out += s[i] == '+' ? '-' : '+';
            else out += s[i];
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < s.size() && name_char(s[end])) ++end;
        const std::string_view word = s.substr(i, end - i);
        i = end;
        if (word == "nosplit" || word == "strict" || word == "dword" || word == "byte") {
            while (i < s.size() && s[i] == ' ') ++i;
        } else if (word.starts_with("0x") || word.starts_with("0X")) {
            std::string digits = text::upper(word.substr(2));
            if (std::isalpha(static_cast<unsigned char>(digits[0]))) digits.insert(0, "0");
            out += digits + "h";
        } else {
            out += word;
        }
    }
    return std::string(text::trim(out));
}

// `ebp + eax - 10h`: NASM takes the first register as the base, MASM the last. `eax*1` says which is the index to both.
std::string index_said(std::string address) {
    std::vector<std::size_t> ends;   // of the registers nothing scales
    for (std::size_t i = 0; i < address.size();) {
        if (!name_char(address[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < address.size() && name_char(address[end])) ++end;
        if (address.find('*') != std::string::npos) return address;
        if (is_register(std::string_view(address).substr(i, end - i))) ends.push_back(end);
        i = end;
    }
    if (ends.size() == 2) address.insert(ends[1], "*1");
    return address;
}

// The operands of an instruction, at the commas that are not in brackets or in quotes.
std::vector<std::string_view> operands_of(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t from = 0;
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || (s[i] == ',' && depth == 0 && quote == 0)) {
            const std::string_view one = text::trim(s.substr(from, i - from));
            if (!one.empty()) out.push_back(one);
            from = i + 1;
        } else if (quote != 0) {
            if (s[i] == quote) quote = 0;
        } else if (s[i] == '\'' || s[i] == '"') {
            quote = s[i];
        } else if (s[i] == '[' || s[i] == '(') {
            ++depth;
        } else if (s[i] == ']' || s[i] == ')') {
            --depth;
        }
    }
    return out;
}

// `text` with the symbol `from` written `to` wherever it is a whole word.
std::string replaced(std::string text, std::string_view from, std::string_view to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at)) {
        const std::size_t end = at + from.size();
        if ((at > 0 && name_char(text[at - 1])) || (end < text.size() && name_char(text[end]))) {
            at = end;
            continue;
        }
        text.replace(at, from.size(), to);
        at += to.size();
    }
    return text;
}

// The part of a line in front of its comment.
std::string_view without_comment(std::string_view line) {
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (quote != 0) {
            if (line[i] == quote) quote = 0;
        } else if (line[i] == '\'' || line[i] == '"') {
            quote = line[i];
        } else if (line[i] == ';') {
            return text::rtrim(line.substr(0, i));
        }
    }
    return line;
}

bool is_branch(std::string_view m) { return m == "call" || m == "jmp" || m.starts_with("loop") || m[0] == 'j'; }

std::string operand(std::string_view mnemonic, std::string_view s) {
    std::string distance;
    std::string_view size;
    bool again = true;
    while (again) {
        again = false;
        const std::size_t space = s.find(' ');
        if (space == std::string_view::npos) break;
        const std::string_view word = s.substr(0, space);
        const auto known = std::ranges::find(kSizes, word, &std::pair<std::string_view, std::string_view>::first);
        if (word == "strict") again = true;
        else if (word == "short") distance = "SHORT ", again = true;
        else if (word == "near") distance = "NEAR PTR ", again = true;
        else if (known != kSizes.end()) size = known->second, again = true;
        if (again) s = text::trim(s.substr(space));
    }
    if (s.starts_with("[")) {
        std::string_view inside = s.substr(1, s.rfind(']') - 1);
        std::string segment;
        if (const std::size_t colon = inside.find(':'); colon != std::string_view::npos) {
            segment = std::string(text::trim(inside.substr(0, colon))) + ":";
            const std::size_t space = segment.rfind(' ');
            if (space != std::string::npos) segment.erase(0, space + 1);
            inside = inside.substr(colon + 1);
        }
        const std::string address = index_said(expression(inside));
        // (an address that is a number alone needs its segment said, or MASM reads the number)
        const bool number = std::ranges::none_of(address, [](char c) { return c == '_' || c == '+' || c == '?' || c == '@'; }) && !address.empty() &&
                            std::isdigit(static_cast<unsigned char>(address[0])) != 0 && address.find('*') == std::string::npos;
        if (segment.empty() && number) segment = "ds:";
        if (size.empty() && mnemonic == "lea") size = "DWORD";
        return (size.empty() ? std::string() : std::string(size) + " PTR ") + segment + "[" + address + "]";
    }
    if (s.size() == 3 && s.starts_with("st") && std::isdigit(static_cast<unsigned char>(s[2]))) return std::format("st({})", s[2]);
    if (is_register(s)) return std::string(s);
    const std::string value = expression(s);
    // (code among the data, KERNEL32's ways into VWIN32: the symbol is declared DWORD, and MASM would call through it, not to it)
    if (is_branch(mnemonic)) return (distance.empty() && value.find("codebreaker_data") != std::string::npos ? "NEAR PTR " : distance) + value;
    return is_symbol(value) ? "OFFSET " + value : value;
}

// The symbols a line names: ours (`_...`, `??...`) and the labels.
std::vector<std::string> symbols_of(std::string_view line) {
    std::vector<std::string> out;
    char quote = 0;
    for (std::size_t i = 0; i < line.size();) {
        if (quote != 0 || line[i] == '\'' || line[i] == '"') {
            if (quote == 0) quote = line[i];
            else if (line[i] == quote) quote = 0;
            ++i;
            continue;
        }
        if (!name_char(line[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < line.size() && name_char(line[end])) ++end;
        const std::string_view word = line.substr(i, end - i);
        i = end;
        if (word[0] == '_' || word[0] == '?' || word[0] == '@' || label_address(word)) out.emplace_back(word);
    }
    return out;
}

// `[bp + di + 0x74]`: MASM takes no 16-bit address in 32-bit code. The 32-bit one with the same bytes, `[ebx + 0x74]`, behind the prefix 67h is it. (Texts among
// the code that read as instructions, NE2000.SYS.) Nothing for the few that have no such one: a distance of more than a byte, `[si]`, `[di]` alone.
std::optional<std::string> short_address(std::string_view code) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kSame = {
        {{"bx + si", "eax"}, {"bx + di", "ecx"}, {"bp + si", "edx"}, {"bp + di", "ebx"}, {"bp", "esi"}, {"bx", "edi"}}};
    const std::size_t open = code.find('['), close = code.find(']');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) return std::nullopt;
    const std::string_view inside = code.substr(open + 1, close - open - 1);
    for (const auto& [address, same] : kSame) {
        const std::size_t at = inside.find(address);
        if (at == std::string_view::npos || (at != 0 && inside[at - 1] != ':')) continue;
        const std::string_view distance = inside.substr(at + address.size());
        if (distance.empty() ? address == "bp" : (!distance.starts_with(" + 0x") && !distance.starts_with(" - 0x")) || text::parse_int<std::uint32_t>(distance.substr(5), 16).value_or(0x80) >= 0x80) return std::nullopt;
        return std::string(code.substr(0, open + 1 + at)) + std::string(same) + std::string(code.substr(open + 1 + at + address.size()));
    }
    return std::nullopt;
}

}  // namespace

namespace {

constexpr std::array<std::string_view, 8> kWords32 = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
std::optional<int> number_of_register(std::string_view s) {
    if (s.size() == 3 && s.starts_with("mm") && s[2] >= '0' && s[2] <= '7') return s[2] - '0';
    const auto at = std::ranges::find(kWords32, s);
    return at == kWords32.end() ? std::nullopt : std::optional(static_cast<int>(at - kWords32.begin()));
}

// The bytes of an instruction: the opcode's, this register field with this operand, a register or a place in memory, and the line `behind`. "" for an address
// that is not read here.
std::string by_bytes(std::vector<int> bytes, int field, std::string_view what, const std::string& behind = {}) {
    std::string symbol;   // (an address the linker fills in)
    if (const std::optional<int> r = number_of_register(what)) {
        bytes.push_back(0xC0 | field << 3 | *r);
    } else {
        const std::size_t open = what.find('['), close = what.rfind(']');
        if (open == std::string_view::npos || close == std::string_view::npos || what.find(':') != std::string_view::npos) return {};
        const std::string_view inside = what.substr(open + 1, close - open - 1);
        const std::string address = expression(inside);
        int base = -1, index = -1, scale = 0;
        std::int64_t away = 0;
        for (std::size_t i = 0; i < address.size();) {
            bool minus = false;
            for (; i < address.size() && !name_char(address[i]); ++i) minus = minus != (address[i] == '-');
            std::size_t end = i;
            while (end < address.size() && (name_char(address[end]) || address[end] == '*')) ++end;
            const std::string_view term = std::string_view(address).substr(i, end - i);
            i = end;
            if (term.empty()) continue;
            const std::size_t star = term.find('*');
            if (const std::optional<int> reg = number_of_register(term.substr(0, star)); reg && !minus) {
                if (star == std::string_view::npos && base < 0) {
                    base = *reg;
                } else {
                    if (index >= 0) return {};
                    index = *reg;
                    const std::string_view times = star == std::string_view::npos ? "1" : term.substr(star + 1);
                    if (times != "1" && times != "2" && times != "4" && times != "8") return {};
                    scale = times == "1" ? 0 : times == "2" ? 1 : times == "4" ? 2 : 3;
                }
            } else if (std::isdigit(static_cast<unsigned char>(term[0])) != 0) {
                const bool hex = term.ends_with("h");
                const auto value = text::parse_int<std::uint32_t>(term.substr(0, term.size() - (hex ? 1 : 0)), hex ? 16 : 10);
                if (!value) return {};
                away += minus ? -static_cast<std::int64_t>(*value) : static_cast<std::int64_t>(*value);
            } else {
                if (minus || !symbol.empty() || !is_symbol(term)) return {};
                symbol = term;
            }
        }
        if (index == 4 && base != 4 && scale == 0) std::swap(base, index);   // (ESP is no index)
        if (index == 4) return {};
        const auto distance = static_cast<std::int32_t>(static_cast<std::uint32_t>(away));
        const bool wide = !symbol.empty() || base < 0 || inside.find("dword ") != std::string_view::npos || distance < -128 || distance > 127;
        const bool none = !wide && distance == 0 && base != 5 && inside.find("byte ") == std::string_view::npos;
        const int mode = base < 0 || none ? 0 : wide ? 2 : 1;
        if (index >= 0 || base == 4) {
            bytes.push_back(mode << 6 | field << 3 | 4);
            bytes.push_back(scale << 6 | (index < 0 ? 4 : index) << 3 | (base < 0 ? 5 : base));
        } else {
            bytes.push_back(mode << 6 | field << 3 | (base < 0 ? 5 : base));
        }
        if (!symbol.empty()) symbol += distance == 0 ? "" : std::format("{}0{:X}h", distance < 0 ? "-" : "+", distance < 0 ? -static_cast<std::int64_t>(distance) : distance);
        else if (!none)
            for (int n = 0; n < (wide ? 4 : 1); ++n) bytes.push_back(static_cast<int>(static_cast<std::uint32_t>(distance) >> (8 * n) & 0xFF));
    }
    std::string out = "    db ";
    for (std::size_t n = 0; n < bytes.size(); ++n) out += std::format("{}0{:02X}h", n == 0 ? "" : ", ", bytes[n]);
    if (!symbol.empty()) out += "\r\n    dd OFFSET " + symbol;
    if (!behind.empty()) out += "\r\n    " + behind;
    return out;
}

// Arithmetic that MASM would write with other bytes of the same meaning: from register to register (`add bl, al` is 00 C3 to NASM, 02 D8 to MASM; what Microsoft's
// compilers write is `add_`), and a small number NASM is told to give its full size. The bytes matter where numbers among the code read as it. "" for all others.
std::string as_said(std::string_view mnemonic, const std::vector<std::string_view>& o) {
    constexpr std::string_view kStrict = "strict ";
    const auto number_behind = [&](std::string_view s, bool word) -> std::string {   // (a symbol has its full size with MASM too)
        const std::string value = expression(s.substr(s.rfind(' ') + 1));
        return !value.empty() && (std::isdigit(static_cast<unsigned char>(value[0])) != 0 || value[0] == '-') ? (word ? "dw " : "dd ") + value : std::string();
    };
    // (a word pushed: MASM would push a double word, and all that stands on the stack behind it be two bytes off. KERNEL32's QT_Thunk)
    if (mnemonic == "push" && o.size() == 1 && (o[0].starts_with("strict ") || o[0].starts_with("word ")) && o[0].find('[') == std::string_view::npos) {
        const bool word = o[0].find("word ") != std::string_view::npos && o[0].find("dword ") == std::string_view::npos;
        if (!word && o[0].find("dword ") == std::string_view::npos) return {};
        const std::string value = number_behind(o[0], word);
        return value.empty() ? std::string() : std::format("    db {}68h\r\n    {}", word ? "66h, " : "", value);
    }
    if (o.size() != 2) return {};
    static constexpr std::array<std::string_view, 8> kArithmetic = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
    static constexpr std::array<std::string_view, 8> kBytes = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"}, kWords = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
    const auto known = std::ranges::find(kArithmetic, mnemonic) - kArithmetic.begin();
    if (known == 8 && mnemonic != "mov") return {};
    const int kind = static_cast<int>(known);
    for (const auto* registers : {&kBytes, &kWords, &kWords32}) {
        const auto to = std::ranges::find(*registers, o[0]) - registers->begin(), by = std::ranges::find(*registers, o[1]) - registers->begin();
        if (to == 8 || by == 8) continue;
        const int opcode = (kind == 8 ? 0x88 : kind * 8) + (registers == &kBytes ? 0 : 1);
        return std::format("    db {}0{:02X}h, 0{:02X}h", registers == &kWords ? "66h, " : "", opcode, 0xC0 | static_cast<int>(by) << 3 | static_cast<int>(to));
    }
    const bool word = o[1].starts_with("strict word ");
    if (kind == 8 || !o[1].starts_with(kStrict) || (!word && !o[1].starts_with("strict dword "))) return {};
    const std::string value = number_behind(o[1], word);
    if (value.empty()) return {};
    std::vector<int> bytes;
    if (word) bytes.push_back(0x66);
    if (o[0] == (word ? "ax" : "eax")) return std::format("    db {}0{:02X}h\r\n    {}", word ? "66h, " : "", kind * 8 + 5, value);
    bytes.push_back(0x81);
    const auto wide = std::ranges::find(kWords, o[0]) - kWords.begin();
    return by_bytes(std::move(bytes), kind, wide < 8 ? kWords32[static_cast<std::size_t>(wide)] : o[0], value);
}

// MMX, which MASM knows from 6.12 on: "" for all others.
std::string mmx(std::string_view mnemonic, const std::vector<std::string_view>& o) {
    if (mnemonic == "emms") return "    db 0Fh, 77h";
    const auto is_mm = [](std::string_view s) { return s.starts_with("mm") && number_of_register(s).has_value(); };
    if (o.size() != 2 || (!is_mm(o[0]) && !is_mm(o[1]))) return {};
    if (mnemonic == "movq" || mnemonic == "movd") {
        const bool load = is_mm(o[0]);
        return by_bytes({0x0F, (load ? 0x6E : 0x7E) + (mnemonic == "movq" ? 1 : 0)}, *number_of_register(o[load ? 0 : 1]), o[load ? 1 : 0]);
    }
    if (!is_mm(o[0])) return {};
    if (std::isdigit(static_cast<unsigned char>(o[1][0])) != 0) {   // a shift by a number
        static constexpr std::array<std::string_view, 3> kShifts = {"psrl", "psra", "psll"};
        const auto shift = std::ranges::find(kShifts, mnemonic.substr(0, 4)) - kShifts.begin();
        const std::size_t size = mnemonic.size() == 5 ? std::string_view("wdq").find(mnemonic[4]) : std::string_view::npos;
        return shift == 3 || size == std::string_view::npos ? std::string() : by_bytes({0x0F, 0x71 + static_cast<int>(size)}, 2 + 2 * static_cast<int>(shift), o[0], "db " + expression(o[1]));
    }
    static constexpr std::array<std::pair<std::string_view, int>, 44> kMmx = {{
        {"punpcklbw", 0x60}, {"punpcklwd", 0x61}, {"punpckldq", 0x62}, {"packsswb", 0x63}, {"pcmpgtb", 0x64}, {"pcmpgtw", 0x65}, {"pcmpgtd", 0x66},
        {"packuswb", 0x67},  {"punpckhbw", 0x68}, {"punpckhwd", 0x69}, {"punpckhdq", 0x6A}, {"packssdw", 0x6B}, {"pcmpeqb", 0x74}, {"pcmpeqw", 0x75},
        {"pcmpeqd", 0x76},   {"psrlw", 0xD1},     {"psrld", 0xD2},     {"psrlq", 0xD3},    {"pmullw", 0xD5},   {"psubusb", 0xD8}, {"psubusw", 0xD9},
        {"pand", 0xDB},      {"paddusb", 0xDC},   {"paddusw", 0xDD},   {"pandn", 0xDF},    {"psraw", 0xE1},    {"psrad", 0xE2},   {"pmulhw", 0xE5},
        {"psubsb", 0xE8},    {"psubsw", 0xE9},    {"por", 0xEB},       {"paddsb", 0xEC},   {"paddsw", 0xED},   {"pxor", 0xEF},    {"psllw", 0xF1},
        {"pslld", 0xF2},     {"psllq", 0xF3},     {"pmaddwd", 0xF5},   {"psubb", 0xF8},    {"psubw", 0xF9},    {"psubd", 0xFA},   {"paddb", 0xFC},
        {"paddw", 0xFD},     {"paddd", 0xFE},
    }};
    const auto known = std::ranges::find(kMmx, mnemonic, &std::pair<std::string_view, int>::first);
    return known == kMmx.end() ? std::string() : by_bytes({0x0F, known->second}, *number_of_register(o[0]), o[1]);
}

// Instructions MASM 6.11 does not know or gives no such operands, by bytes in front of one it does: "" for all others.
std::string by_another(std::string_view mnemonic, const std::vector<std::string_view>& o) {
    if (std::string bytes = mmx(mnemonic, o); !bytes.empty()) return bytes;
    if ((mnemonic == "aam" || mnemonic == "aad") && o.size() == 1) return std::format("    db {}, {}", mnemonic == "aam" ? "0D4h" : "0D5h", expression(o[0]));   // (a base other than ten)
    if (mnemonic == "salc") return "    db 0D6h";   // (no manual has it; data among the code reads as it)
    if (o.size() != 2) return {};
    // (MASM wants both operands of one size here, and the bytes say nothing of it)
    if ((mnemonic == "lsl" || mnemonic == "lar") && o[0].size() == 3 && (o[1].starts_with("word ") || o[1].size() == 2))
        return std::format("    {} {}, {}", mnemonic, o[0], o[1].size() == 2 ? "e" + std::string(o[1]) : operand(mnemonic, "d" + std::string(o[1])));
    if (mnemonic.starts_with("fcmov") && o[0] == "st0" && o[1].size() == 3 && o[1].starts_with("st") && o[1][2] >= '0' && o[1][2] <= '7') {   // (the Pentium Pro's)
        static constexpr std::array<std::string_view, 8> kWhen = {"b", "e", "be", "u", "nb", "ne", "nbe", "nu"};
        const auto when = std::ranges::find(kWhen, mnemonic.substr(5)) - kWhen.begin();
        if (when < 8) return std::format("    db 0{}h, 0{:X}h", when < 4 ? "DA" : "DB", 0xC0 + 8 * (when % 4) + (o[1][2] - '0'));
    }
    // A segment register to or from memory: MASM puts the prefix 66h in front of the word's, which changes nothing but the length; the double word's has none.
    constexpr std::array<std::string_view, 6> kSegments = {"es", "cs", "ss", "ds", "fs", "gs"};
    for (const std::size_t n : {0, 1})
        if (mnemonic == "mov" && std::ranges::find(kSegments, o[1 - n]) != kSegments.end() && o[n].starts_with("word ")) {
            const std::string memory = operand(mnemonic, "d" + std::string(o[n]));
            return n == 0 ? std::format("    mov {}, {}", memory, o[1]) : std::format("    mov {}, {}", o[0], memory);
        }
    // A word from a word: the longer register's instruction, which has the same bytes, behind the prefix 66h.
    if ((mnemonic == "movzx" || mnemonic == "movsx") && o[0].size() == 2 && o[0][1] != 'l' && o[0][1] != 'h' && (o[1].starts_with("word ") || (o[1].size() == 2 && o[1][1] != 'l' && o[1][1] != 'h')))
        return std::format("    db 66h\r\n    {} e{}, {}", mnemonic, o[0], operand(mnemonic, o[1]));
    // 0F 10 and 0F 11 (data among the code that reads as them): 10 and 11 alone are `adc`, their operands written the same way.
    if (mnemonic == "movups") {
        static constexpr std::array<std::string_view, 8> kBytes = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"}, kWords = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
        const bool load = o[0].starts_with("xmm");
        const std::string_view reg = load ? o[0] : o[1], memory = load ? o[1] : o[0];
        const std::size_t open = memory.find('[');
        if (reg.size() != 4 || !reg.starts_with("xmm") || reg[3] < '0' || reg[3] > '7' || open == std::string_view::npos) return {};
        const auto n = static_cast<std::size_t>(reg[3] - '0');
        return "    db 0Fh\r\n    adc " + operand("adc", (load ? "byte " : "dword ") + std::string(memory.substr(open))) + ", " + std::string(load ? kBytes[n] : kWords[n]);
    }
    return {};
}

}  // namespace

std::string masm_line(std::string_view line) {
    const std::string_view code = without_comment(line);
    if (const std::optional<std::string> same = short_address(code); same && !text::trim(code).starts_with("db ")) return "    db 67h\r\n" + masm_line(*same);
    std::string_view rest = text::trim(code);
    if (rest.empty() || rest.ends_with(":")) return std::string(code);
    std::string out = "    ";
    std::string_view mnemonic;
    while (true) {
        const std::size_t space = rest.find(' ');
        mnemonic = rest.substr(0, space);
        rest = space == std::string_view::npos ? std::string_view() : text::trim(rest.substr(space));
        if (!mnemonic.starts_with("rep") && mnemonic != "lock") break;
        out += std::string(mnemonic) + " ";
    }
    if (mnemonic == "db" || mnemonic == "dw") {
        std::vector<std::string> values;
        for (const std::string_view o : operands_of(rest)) values.push_back(o[0] == '\'' || o[0] == '"' ? std::string(o) : expression(o));
        return out + std::string(mnemonic) + " " + text::join(values, ", ");
    }
    if (mnemonic == "org") return out + "org " + expression(rest);
    if (mnemonic == "int3") return out + "int 3";
    if (mnemonic.ends_with("_")) mnemonic.remove_suffix(1);   // (`mov_ eax, ecx`: the way round Microsoft's tools write it, which is MASM's own)
    else if (const std::string bytes = as_said(mnemonic, operands_of(rest)); !bytes.empty() && text::trim(out).empty()) return bytes;
    if (const std::string other = by_another(mnemonic, operands_of(rest)); !other.empty()) return other;
    std::vector<std::string> operands;
    for (const std::string_view o : operands_of(rest)) operands.push_back(operand(mnemonic, o));
    // (NASM lets the arithmetic of the floating-point stack leave its top unsaid)
    if (operands.size() == 1 && operands[0].starts_with("st(")) {
        static constexpr std::array<std::string_view, 6> kTop = {"fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr"};
        static constexpr std::array<std::string_view, 6> kPop = {"faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp"};
        if (std::ranges::find(kTop, mnemonic) != kTop.end()) operands.insert(operands.begin(), "st");
        else if (std::ranges::find(kPop, mnemonic) != kPop.end()) operands.emplace_back("st");
    }
    out += mnemonic;
    if (!operands.empty()) out += " " + text::join(operands, ", ");
    return out;
}

// The function a C file defines: the name before the first bracket at the start of a line -- or of the next, where the name ends its line.
std::string function_defined(std::string_view text) {
    std::string_view before;
    for (const std::string_view line : text::lines(text)) {
        const bool goes_on = line.starts_with(" ") && text::trim(line).starts_with("(") && !before.empty();
        if (!goes_on && (line.empty() || line[0] == '#' || line[0] == '/' || line[0] == ' ' || line[0] == '{')) continue;
        const std::string_view heading = goes_on ? before : line.substr(0, line.find('('));
        if (!goes_on && (line.find('(') == std::string_view::npos || line.ends_with(";"))) {
            before = line.ends_with(";") ? std::string_view() : line;
            continue;
        }
        const std::string_view named = text::trim(heading);
        std::size_t from = named.size();
        while (from > 0 && name_char(named[from - 1])) --from;
        return std::string(named.substr(from));
    }
    return {};
}

// A function's text with its heading as its convention has it. (The heading may take several lines.)
std::string defined_as(std::string text, const std::string& name, const Convention& c) {
    const std::size_t at = close_heading(text, name);
    if (at == std::string::npos) return text;
    const std::size_t line = text.rfind('\n', at) + 1, end = text.find(')', at);
    std::string heading = fast_heading(std::string_view(text).substr(line, end + 1 - line), name, c.object);
    if (c.object) heading = "#undef " + name + "\n" + heading + "\n" + method_call(name, c.parameters);
    text.replace(line, end + 1 - line, heading);
    return text;
}

std::string in_section(std::string_view text, std::string_view section) {
    const std::size_t include = text.find("#include");   // (behind the header, which may have code of its own)
    const std::size_t at = include == std::string_view::npos ? 0 : std::min(text.size(), text.find('\n', include) == std::string_view::npos ? text.size() : text.find('\n', include) + 1);
    return std::string(text.substr(0, at)) + std::format("#pragma code_seg(\"{}\")\n", section) + std::string(text.substr(at));
}

Bytes marked_as_code(Bytes object, std::string_view section) {
    constexpr std::size_t kHead = 20, kSection = 40, kName = 8, kFlags = 36;
    constexpr std::uint32_t kCode = 0x60300020;   // (code, read and run, at every fourth byte)
    if (object.size() < kHead) return object;
    const std::size_t count = object[2] | static_cast<std::size_t>(object[3]) << 8, optional = object[16] | static_cast<std::size_t>(object[17]) << 8;
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t at = kHead + optional + kSection * n;
        if (at + kSection > object.size()) break;
        std::string name;
        for (std::size_t k = 0; k < kName && object[at + k] != 0; ++k) name += static_cast<char>(object[at + k]);
        if (name == section) set32(object, at + kFlags, kCode);
    }
    return object;
}

Bytes with_rights_of(Bytes image, const formats::pe::Image& original) {
    constexpr std::uint32_t kDiscarded = 0x02000000, kNotPaged = 0x08000000, kShared = 0x10000000, kRead = 0x40000000, kWritten = 0x80000000;
    constexpr std::uint32_t kRights = kDiscarded | kNotPaged | 0xF0000000;   // (the last: shared, run, read, written)
    const auto named = [&](std::string_view name) { return std::ranges::find(original.sections(), name, &formats::pe::Section::name); };
    const auto rights_at = [&](std::uint32_t rva) -> std::uint32_t {   // of the section the original has a table in
        for (const formats::pe::Section& s : original.sections())
            if (rva >= s.virtual_address && rva - s.virtual_address < std::max(s.virtual_size, s.raw_size)) return s.characteristics;
        return 0;
    };
    const auto code = std::ranges::find_if(original.sections(), &formats::pe::Section::is_code);
    const std::uint32_t code_rights = code == original.sections().end() ? 0 : code->characteristics;
    const formats::pe::Image made = formats::pe::Image::parse(image);
    std::size_t row = made.header().e_lfanew + 24 + made.header().opt_size;
    for (const formats::pe::Section& s : made.sections()) {
        const auto its = named(s.name);
        const bool there = its != original.sections().end();
        std::uint32_t now = s.characteristics;
        if (s.name == ".data" || s.name == ".bss" || s.name == kSharedSection) {
            const auto data = there ? its : named(".data");
            now |= (data == original.sections().end() ? code_rights : data->characteristics) & kNotPaged;
        } else if (there) {
            now = (now & ~kRights) | (its->characteristics & kRights);
        } else if (s.name == ".idata") {
            now = (now & ~kRights) | kRead | (rights_at(original.directory(1).rva) & (kShared | kNotPaged | kWritten));
        } else {
            now |= (s.name == ".edata" ? rights_at(original.directory(0).rva) : code_rights) & (kShared | kNotPaged);
        }
        set32(image, row + 36, now);
        row += 40;
    }
    return image;
}

bool leaves_out_its_result(std::string_view text) {
    const std::string name = function_defined(text);
    const std::size_t body = text.find("\n{");
    if (name.empty() || body == std::string_view::npos) return false;
    std::size_t at = text.rfind(name, body);   // (what stands before the name, back to the line that is none of the heading's)
    if (at == std::string_view::npos) return false;
    std::string_view result;
    for (std::size_t end = at; result.empty();) {
        const std::size_t line = text.rfind('\n', end == 0 ? 0 : end - 1);
        result = text::trim(text.substr(line == std::string_view::npos ? 0 : line + 1, end - (line == std::string_view::npos ? 0 : line + 1)));
        if (line == std::string_view::npos) break;
        end = line;
    }
    if (result.starts_with("static ")) result = text::trim(result.substr(7));
    if (result.empty() || (result.starts_with("void") && result.find('*') == std::string_view::npos && (result.size() == 4 || !name_char(result[4])))) return false;
    for (std::size_t k = text.find("return", body); k != std::string_view::npos; k = text.find("return", k + 6)) {
        const std::size_t next = text.find_first_not_of(" \t\r\n", k + 6);
        if (!name_char(text[k - 1]) && next != std::string_view::npos && text[next] == ';') return true;
    }
    return false;
}

std::string function_for(std::string_view text, std::string_view header) {
    const std::string name = function_defined(text);
    const std::map<std::string, Convention> conventions = conventions_of(header);
    const auto c = conventions.find(name);
    return c != conventions.end() && c->second.said ? defined_as(std::string(text), name, c->second) : std::string(text);
}

// What a header says to other compilers than OpenWatcom: of `#ifdef __WATCOMC__ .. #else .. #endif` the second part.
std::string not_for_watcom(std::string_view header) {
    std::string out;
    std::size_t inside = 0;   // (how deep in #if's, counted from that one)
    bool theirs = false;
    for (const std::string_view line : text::lines(header)) {
        if (inside == 0 && line == "#ifdef __WATCOMC__") {
            inside = 1;
            theirs = true;
            continue;
        }
        if (inside != 0) {
            if (line.starts_with("#if")) ++inside;
            if (inside == 1 && line == "#else") {
                theirs = false;
                continue;
            }
            if (line.starts_with("#endif") && --inside == 0) {
                theirs = false;
                continue;
            }
        }
        if (!theirs) out += std::string(line) + "\n";
    }
    return out;
}

std::string header_for(std::string_view header, const std::set<std::string>& imports, bool has_int64) {
    std::string out;
    if (!has_int64) out += std::string(kEight) + " { unsigned long low, high; };\n";
    out += "#ifdef CODEBREAKER_DATA\n#define CODEBREAKER_IMPORT\n#else\n#define CODEBREAKER_IMPORT __declspec(dllimport)\n#endif\n";
    // (code that ends at bytes which are no instruction: a table in the code that was taken for a function. OPENGL32 and WMSUI32 of Windows 95)
    if (header.find("halt_baddata(") == std::string_view::npos) out += "static void codebreaker_halt(void) { __asm int 3 }\n#define halt_baddata() codebreaker_halt()\n";
    // (where OpenWatcom is told of a segment, Microsoft's linker is told of a section, or the place does not matter)
    int depth = 0;
    std::string text;
    for (const std::string& as_c = c_text(not_for_watcom(header), has_int64); const std::string_view line : text::lines(as_c)) text += closed_up(line) + "\n";
    const std::map<std::string, Convention> conventions = conventions_of(text);
    bool unsaid = false;
    for (const std::string_view line : text::lines(text)) {
        if (line.starts_with("#pragma aux ")) continue;
        if (line.ends_with(");") && line.find('(') != std::string_view::npos && !line.starts_with("#") && !line.starts_with("typedef")) {
            const std::size_t open = line.find('(');
            std::size_t from = open;
            while (from > 0 && name_char(line[from - 1])) --from;
            const std::string name(line.substr(from, open - from));
            const auto c = conventions.find(name);
            // Microsoft's compilers have this one built in and take no other declaration of it, nor a definition: the data may name it, C that calls it does not compile.
            if (name == "_setjmp" && (c != conventions.end() || line.find("__stdcall ") != std::string_view::npos)) {
                if (!unsaid) out += "struct codebreaker_unsaid;\n";
                unsaid = true;
                out += "int __cdecl _setjmp();\nextern struct codebreaker_unsaid codebreaker_setjmp;\n#define _setjmp(p0) codebreaker_setjmp(p0)\n";
                continue;
            }
            if (c != conventions.end()) {
                if (!c->second.said) {   // (a call of it is an error: a function that makes one stays its instructions)
                    if (!unsaid) out += "struct codebreaker_unsaid;\n";
                    unsaid = true;
                    out += "extern struct codebreaker_unsaid " + name + ";\n";
                    continue;
                }
                out += fast_heading(line.substr(0, line.size() - 1), name, c->second.object) + ";\n";
                if (c->second.object) out += method_call(name, c->second.parameters);
                continue;
            }
        }
        if (line == "#ifdef CODEBREAKER_DEFINES_SHARED") {
            depth = 1;
            continue;
        }
        if (depth == 1) {
            if (line == "#else") depth = 2;
            continue;
        }
        if (depth == 2 && line == "#endif") {
            depth = 0;
            continue;
        }
        if (line.starts_with("int __stdcall ") || line.starts_with("int __cdecl ")) {
            const std::size_t from = line.find("__", 4), name = line.find(' ', from) + 1, end = line.find('(', name);
            if (end != std::string_view::npos && line.substr(end) == "();" && imports.contains(std::string(line.substr(name, end - name)))) out += "CODEBREAKER_IMPORT ";
        }
        if (line.starts_with("double ") && line.ends_with(";")) {   // (the C library's: the module's own convention is another)
            std::string mine;
            for (const std::string_view one : text::split(line, ';')) {
                const std::string_view d = text::trim(one);
                if (d.starts_with("double ")) mine += "double __cdecl " + std::string(d.substr(7)) + "; ";
                else if (!d.empty()) mine += std::string(d) + "; ";
            }
            out += mine + "\n";
            continue;
        }
        out += std::string(line) + "\n";
    }
    return out;
}

Bytes import_object(const std::vector<ImportedModule>& modules, const std::set<std::string>& called) {
    struct Section {
        std::string_view name;
        std::uint32_t characteristics;
        Bytes data;
        struct Fix {
            std::uint32_t at;
            std::size_t section;
            std::uint16_t type;
        };
        std::vector<Fix> fixes;
    };
    enum : std::size_t { kText, kModules, kEnd, kNames, kSlots, kHints, kFiles };
    constexpr std::uint32_t kCode = 0x60500020, kData = 0xC0300040, kStrings = 0xC0200040;
    std::array<Section, 7> s = {{{".text", kCode, {}, {}}, {".idata$2", kData, {}, {}}, {".idata$3", kData, {}, {}}, {".idata$4", kData, {}, {}},
                                 {".idata$5", kData, {}, {}}, {".idata$6", kStrings, {}, {}}, {".idata$7", kStrings, {}, {}}}};
    constexpr std::uint16_t kAddress = 6, kRelative = 7;   // IMAGE_REL_I386_DIR32, _DIR32NB
    const auto here = [&](std::size_t n) { return static_cast<std::uint32_t>(s[n].data.size()); };
    const auto point = [&](std::size_t from, std::size_t to, std::uint16_t type) {
        s[from].fixes.push_back({here(from), to, type});
        put32(s[from].data, here(to));
    };
    const auto put_text = [&](std::size_t n, std::string_view t) {
        append(s[n].data, as_bytes(t));
        s[n].data.push_back(0);
        if (s[n].data.size() % 2 != 0) s[n].data.push_back(0);
    };
    struct Symbol {
        std::string name;
        std::size_t section;
        std::uint32_t value;
    };
    std::vector<Symbol> symbols;
    for (const ImportedModule& m : modules) {
        point(kModules, kNames, kRelative);
        put32(s[kModules].data, 0);
        put32(s[kModules].data, 0);
        point(kModules, kFiles, kRelative);
        point(kModules, kSlots, kRelative);
        put_text(kFiles, m.name);
        for (const Import& i : m.imports) {
            for (const std::string& symbol : i.symbols) {
                symbols.push_back({"__imp_" + symbol, kSlots, here(kSlots)});
                if (!called.contains(symbol)) continue;
                symbols.push_back({symbol, kText, here(kText)});
                s[kText].data.push_back(0xFF);
                s[kText].data.push_back(0x25);
                point(kText, kSlots, kAddress);
            }
            if (i.name.empty()) {
                for (const std::size_t n : {kNames, kSlots}) put32(s[n].data, 0x80000000U | i.number);
            } else {
                point(kNames, kHints, kRelative);
                point(kSlots, kHints, kRelative);
                put16(s[kHints].data, i.number);
                put_text(kHints, i.name);
            }
        }
        put32(s[kNames].data, 0);
        put32(s[kSlots].data, 0);
    }
    s[kEnd].data.resize(20);

    constexpr std::size_t kHeader = 20, kEntry = 40;
    Bytes out(kHeader + kEntry * s.size());
    const auto place16 = [&](std::size_t at, std::uint32_t v) {
        out[at] = static_cast<std::uint8_t>(v);
        out[at + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    place16(0, coff::kI386);
    place16(2, static_cast<std::uint32_t>(s.size()));
    for (std::size_t n = 0; n < s.size(); ++n) {
        const std::size_t at = kHeader + kEntry * n;
        std::ranges::copy(s[n].name, out.begin() + static_cast<std::ptrdiff_t>(at));
        set32(out, at + 16, here(n));
        set32(out, at + 20, s[n].data.empty() ? 0 : static_cast<std::uint32_t>(out.size()));
        append(out, s[n].data);
        set32(out, at + 24, s[n].fixes.empty() ? 0 : static_cast<std::uint32_t>(out.size()));
        place16(at + 32, static_cast<std::uint32_t>(s[n].fixes.size()));
        set32(out, at + 36, s[n].characteristics);
        for (const Section::Fix& f : s[n].fixes) {
            put32(out, f.at);
            put32(out, static_cast<std::uint32_t>(f.section));   // (the sections' own symbols are the first)
            put16(out, f.type);
        }
    }
    set32(out, 8, static_cast<std::uint32_t>(out.size()));
    set32(out, 12, static_cast<std::uint32_t>(s.size() + symbols.size()));
    Bytes strings(4);
    const auto symbol = [&](std::string_view name, std::uint32_t value, std::size_t section, std::uint8_t storage) {
        if (name.size() <= 8) {
            append(out, as_bytes(name));
            out.resize(out.size() + 8 - name.size());
        } else {
            put32(out, 0);
            put32(out, static_cast<std::uint32_t>(strings.size()));
            append(strings, as_bytes(name));
            strings.push_back(0);
        }
        put32(out, value);
        put16(out, static_cast<std::uint32_t>(section + 1));
        put16(out, 0);
        out.push_back(storage);
        out.push_back(0);
    };
    for (std::size_t n = 0; n < s.size(); ++n) symbol(s[n].name, 0, n, 3);
    for (const Symbol& y : symbols) symbol(y.name, y.value, y.section, 2);
    set32(strings, 0, static_cast<std::uint32_t>(strings.size()));
    append(out, strings);
    return out;
}

// The build's .rc as Microsoft's resource compiler reads it: there the quotes around a name or a kind are part of it.
Bytes with_symbol_renamed(Bytes object, std::string_view from, std::string_view to) {
    constexpr std::size_t kHead = 20, kSymbol = 18, kShort = 8;
    if (from.size() != to.size()) throw InternalError("a symbol's new name is not as long as its old one");
    if (object.size() < kHead) return object;
    const std::size_t table = word32(object, 8), entries = word32(object, 12), strings = table + kSymbol * entries;
    for (std::size_t n = 0; n < entries; ++n) {
        const std::size_t row = table + kSymbol * n;
        const bool is_long = word32(object, row) == 0;
        const std::size_t at = is_long ? strings + word32(object, row + 4) : row, limit = is_long ? object.size() : row + kShort;
        if (at + from.size() <= limit && std::equal(from.begin(), from.end(), object.begin() + static_cast<std::ptrdiff_t>(at), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; }) &&
            (at + from.size() == limit || object[at + from.size()] == 0))
            std::ranges::copy(to, object.begin() + static_cast<std::ptrdiff_t>(at));
        n += object[row + 17];
    }
    return object;
}

std::set<std::string> also_in_library(std::string_view said) {
    constexpr std::string_view kTwice = "error LNK2005: ", kAlready = " already defined in ";
    std::set<std::string> out;
    for (const std::string_view line : text::lines(said)) {
        const std::size_t at = line.find(kTwice), end = line.find(kAlready);
        if (at == std::string_view::npos || end == std::string_view::npos || end < at || line.substr(0, at).find("LIBC.LIB(") == std::string_view::npos) continue;
        std::string name(line.substr(at + kTwice.size(), end - at - kTwice.size()));
        if (name.size() > 1 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
        out.insert(std::move(name));
    }
    return out;
}

Bytes join_objects(const std::vector<Bytes>& objects) {
    constexpr std::size_t kHead = 20, kSection = 40, kSymbol = 18, kFix = 10;
    constexpr std::uint8_t kFile = 103;
    const auto word16 = [](ByteView b, std::size_t at) { return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8; };
    const auto set16 = [](Bytes& b, std::size_t at, std::uint32_t v) {
        b[at] = static_cast<std::uint8_t>(v);
        b[at + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    std::size_t count = 0;
    for (const Bytes& o : objects) count += word16(o, 2);
    Bytes heads, contents, symbols, strings(4);
    const std::size_t first = kHead + kSection * count;   // (where the contents begin)
    std::uint32_t sections = 0;
    for (const Bytes& o : objects) {
        const ByteView all(o);
        const std::uint32_t own = word16(o, 2), table = word32(o, 8), entries = word32(o, 12);
        const auto symbols_before = static_cast<std::uint32_t>(symbols.size() / kSymbol), strings_before = static_cast<std::uint32_t>(strings.size() - 4);
        for (std::uint32_t n = 0; n < own; ++n) {
            const std::size_t from = kHead + word16(o, 16) + kSection * n;
            Bytes head(all.begin() + static_cast<std::ptrdiff_t>(from), all.begin() + static_cast<std::ptrdiff_t>(from + kSection));
            const std::uint32_t size = word32(head, 16), raw = word32(head, 20), fixes = word32(head, 24), many = word16(head, 32);
            if (raw != 0 && size != 0) {
                set32(head, 20, static_cast<std::uint32_t>(first + contents.size()));
                append(contents, all.subspan(raw, size));
            }
            set32(head, 28, 0), set16(head, 34, 0);   // (line numbers)
            if (many != 0) {
                set32(head, 24, static_cast<std::uint32_t>(first + contents.size()));
                const std::size_t at = contents.size();
                append(contents, all.subspan(fixes, kFix * many));
                for (std::uint32_t k = 0; k < many; ++k) set32(contents, at + kFix * k + 4, word32(contents, at + kFix * k + 4) + symbols_before);
            }
            append(heads, head);
        }
        const std::size_t start = symbols.size();
        append(symbols, all.subspan(table, kSymbol * entries));
        for (std::uint32_t n = 0; n < entries; ++n) {
            const std::size_t at = start + kSymbol * n;
            if (word32(symbols, at) == 0) set32(symbols, at + 4, word32(symbols, at + 4) + strings_before);
            if (const std::uint32_t section = word16(symbols, at + 12); section != 0 && section < 0x8000) set16(symbols, at + 12, section + sections);
            if (symbols[at + 16] == kFile) set32(symbols, at + 8, 0);   // (where the next one is)
            n += symbols[at + 17];
        }
        const std::size_t texts = table + kSymbol * entries;
        if (texts + 4 <= all.size() && word32(o, texts) > 4) append(strings, all.subspan(texts + 4, word32(o, texts) - 4));
        sections += own;
    }
    set32(strings, 0, static_cast<std::uint32_t>(strings.size()));
    Bytes out(kHead);
    set16(out, 0, coff::kI386), set16(out, 2, sections);
    set32(out, 8, static_cast<std::uint32_t>(first + contents.size()));
    set32(out, 12, static_cast<std::uint32_t>(symbols.size() / kSymbol));
    for (const Bytes* part : {&heads, &contents, &symbols, &strings}) append(out, *part);
    return out;
}

std::string resource_script(std::string_view text) {
    std::vector<std::string> out;
    int depth = 0;
    for (const std::string_view line : text::lines(text)) {
        const std::string_view word = text::trim(line);
        if (word == "BEGIN") ++depth;
        std::string mine(line);
        if (depth == 0) {
            std::size_t at = 0;
            for (int n = 0; n < 2 && at < mine.size(); ++n) {   // (the name, then the kind)
                std::size_t end = mine.find(' ', at);
                if (end == std::string::npos) break;
                if (mine[at] == '"' && mine[end - 1] == '"' && std::ranges::all_of(std::string_view(mine).substr(at + 1, end - at - 2), name_char)) {
                    mine.erase(end - 1, 1);
                    mine.erase(at, 1);
                    end -= 2;
                }
                at = end + 1;
            }
        }
        if (word == "END") --depth;
        out.push_back(std::move(mine));
    }
    return text::join(out, "\r\n") + "\r\n";
}

Bytes resource_file(const std::vector<formats::resources::Resource>& all) {
    Bytes out;
    const auto align = [&] { out.resize((out.size() + 3) / 4 * 4); };
    const auto ident = [](Bytes& to, const formats::resources::Ident& i) {
        if (const std::uint32_t* number = std::get_if<std::uint32_t>(&i)) {
            put16(to, 0xFFFF);
            put16(to, *number);
        } else {
            append(to, text::to_utf16le(std::get<std::string>(i)));
            put16(to, 0);
        }
    };
    const auto entry = [&](const formats::resources::Ident& type, const formats::resources::Ident& name, std::uint32_t language, std::uint32_t flags, const Bytes& data) {
        Bytes head;
        ident(head, type);
        ident(head, name);
        head.resize((head.size() + 3) / 4 * 4);
        align();
        put32(out, static_cast<std::uint32_t>(data.size()));
        put32(out, static_cast<std::uint32_t>(8 + head.size() + 16));
        append(out, head);
        put32(out, 0);
        put16(out, flags);
        put16(out, language);
        put32(out, 0);
        put32(out, 0);
        append(out, data);
    };
    entry(0U, 0U, 0, 0, {});   // (the empty one says that the file is a 32-bit one)
    for (const formats::resources::Resource& r : all) entry(r.type, r.name, r.language.value_or(0), 0x1030, r.data);
    align();
    return out;
}

Tools tools_for(int linker_major, int linker_minor, const stdfs::path& compilers) {
    // Which Visual C++ a linker came with (docs/development/not-in-repo.md): 2.23 is 1.10 for Windows NT; 2.50 and 2.60 are 2.0; 2.55 is
    // 2.1; from 2.42's successor 3.0 on it is 4.0, whose own linker is not at hand: 2.1's is the nearest.
    const int version = linker_major * 100 + linker_minor;
    struct Kit {
        std::string_view name, compiler, linker, libraries;
        bool has_int64;
        std::string_view optimize, note;
    };
    const Kit kit = version < 240    ? Kit{"Visual C++ 1.10 for Windows NT", "msvc-1.10-nt", "msvc-1.10-nt", "msvc-1.10-nt", false, "-Oxs", ""}
                    : version == 255 ? Kit{"Visual C++ 2.1", "msvc-2.1", "msvc-2.1", "msvc-2.0", true, "-O1", ""}
                    : version == 242 || version >= 300
                        ? Kit{"Visual C++ 4.0", "msvc-4.0", "msvc-2.1", "msvc-4.0", true, "-O1", "linked with Visual C++ 2.1's LINK: 4.0's is not here"}
                        : Kit{"Visual C++ 2.0", "msvc-2.0", "msvc-2.0", "msvc-2.0", true, "-O1", ""};
    Tools t;
    t.name = kit.name;
    t.compiler = compilers / kit.compiler / "BIN";
    t.linker = compilers / kit.linker / "BIN";
    t.libraries = compilers / kit.libraries / "LIB";
    t.flags = {std::string(kit.optimize), "-Gz", "-W1"};
    t.has_int64 = kit.has_int64;
    t.note = kit.note;
    std::error_code ec;
    t.resource_compiler = t.linker / "RC.EXE";   // (each kit's linker comes with one)
    for (const stdfs::path& need : {t.compiler / "CL.EXE", t.linker / "LINK.EXE", t.resource_compiler})
        if (!stdfs::is_regular_file(need, ec))
            throw UsageError(std::format("{} is not here: {} (docs/development/not-in-repo.md says what goes where)", kit.name, fs::to_text(need)));
    const stdfs::path microsoft = compilers.parent_path();
    for (const stdfs::path& ml : {microsoft / "expanded" / "Microsoft_Macro_Assembler_6.11__3.5_" / "ML.EXE", microsoft / "assemblers" / "masm-6.11" / "ML.EXE",
                                  microsoft / "assemblers" / "masm-6.13" / "ML.EXE"})
        if (t.assembler.empty() && stdfs::is_regular_file(ml, ec)) t.assembler = ml;
    if (t.assembler.empty()) throw UsageError(std::format("Microsoft's Macro Assembler 6.11 is not in {}", fs::to_text(microsoft)));
    for (const std::string_view with : {kit.linker, std::string_view("msvc-2.0"), std::string_view("msvc-2.1")})
        if (const stdfs::path cvtres = compilers / with / "BIN" / "CVTRES.EXE"; t.resources.empty() && stdfs::is_regular_file(cvtres, ec)) t.resources = cvtres;
    return t;
}

namespace {

// The C name in a linker symbol: `_CloseHandle@4`, and `@method@8` of a __fastcall.
std::string c_name(std::string_view symbol) {
    if (!symbol.starts_with("_") && !symbol.starts_with("@")) return std::string(symbol);
    symbol.remove_prefix(1);
    const std::size_t at = symbol.rfind('@');
    return std::string(at != std::string_view::npos && at > 0 && all_digits(symbol.substr(at + 1)) ? symbol.substr(0, at) : symbol);
}

}  // namespace

std::vector<std::string> export_lines(const std::vector<Exported>& exports, std::map<std::string, std::string>& linked_as) {
    std::set<std::string> taken;
    for (const Exported& e : exports) taken.insert(e.name);
    std::vector<std::string> out;
    for (const Exported& e : exports) {
        std::string name = e.name.empty() ? e.symbol : e.name;
        if (e.name.empty() && !taken.insert(name).second) name = std::format("codebreaker_export_{}", e.ordinal);   // (it goes by its number alone, so this is seen nowhere)
        if (!e.name.empty() && name.find('@') != std::string::npos) {
            std::ranges::replace(name, '@', '$');
            linked_as.emplace(name, e.name);
        }
        out.push_back(std::format("    {}{} @{}{}", name, e.symbol == name ? "" : "=" + e.symbol, e.ordinal, e.name.empty() ? " NONAME" : ""));
    }
    return out;
}

// (Microsoft's compilers name a section for what is initialised between two pragmas, where OpenWatcom's is told of each variable)
std::string shared_apart(std::string_view definition) {
    const std::string based = std::format(" __based(__segname(\"{}\"))", decompile::data::kSharedSegment);
    const std::size_t at = definition.find(based);
    if (at == std::string_view::npos) return std::string(definition);
    std::string out = text::replace_all(definition, based, "");
    const std::size_t line = out.rfind('\n', at) + 1, end = out.find("\n};\n", line);
    if (end == std::string::npos) throw Error("a shared variable that is not initialised");
    out.insert(end + 4, "#pragma data_seg()\n");
    out.insert(line, std::format("#pragma data_seg(\"{}\")\n", kSharedSection));
    return out;
}

namespace {

// The data's C: a section's zeros behind what it holds in memory are the file's filling, and an uninitialised one gets no bytes.
// A section that holds one text and zeros, and that nothing refers to, is the linker's own: the DESCRIPTION of the .DEF.
struct Data {
    std::string text, description;
};
Data data_for(std::string_view source, const formats::pe::Image& original, const std::set<std::string>& used, bool has_int64, std::string_view header) {
    std::string whole = c_text(source, has_int64);
    whole = text::replace_all(whole, " __based(__segname(\"_CODE\"))", "");
    whole = text::replace_all(whole, "(void *)sub_", "(void *)&sub_");   // (one whose convention cannot be said is an object of no known type to these compilers)
    constexpr std::string_view kUnsaid = "extern struct codebreaker_unsaid ";
    for (const std::string_view line : text::lines(header))
        if (line.starts_with(kUnsaid) && line.ends_with(";") && !line.substr(kUnsaid.size()).starts_with("sub_")) {
            const std::string name(line.substr(kUnsaid.size(), line.size() - kUnsaid.size() - 1));
            whole = replaced(whole, "(void *)" + name, "(void *)&" + name);
        }
    Data out;
    std::vector<std::string> parts;
    for (std::size_t from = 0; from < whole.size();) {
        const std::size_t next = whole.find("/* section ", from + 1);
        parts.push_back(whole.substr(from, next == std::string::npos ? std::string::npos : next - from));
        from = next == std::string::npos ? whole.size() : next;
    }
    for (std::string& part : parts) {
        const std::string apart = shared_apart(part);
        const bool shared = apart != part;
        if (shared) part = apart;
        if (!part.starts_with("/* section ")) {
            out.text += part;
            continue;
        }
        const std::string name = part.substr(11, part.find(' ', 11) - 11);
        const std::size_t tag = part.find("struct layout_of_"), tag_end = part.find(' ', tag + 17);
        const std::string variable = part.substr(tag + 17, tag_end - tag - 17);
        const auto section = std::ranges::find(original.sections(), name, &formats::pe::Section::name);
        const bool whole_section = part.find(" + 0x0:") != std::string::npos && section != original.sections().end();
        const std::size_t open = part.find(" = {\n");
        if (whole_section && !shared && name == ".bss" && open != std::string::npos && part.find("    { 0 },\n};", open) == open + 5) {
            part = part.substr(0, open) + ";\n\n";
        } else if (whole_section && name == ".rdata" && !used.contains("_" + variable)) {
            const ByteView raw = original.section_data(*section);
            const std::string_view text = as_text(raw).substr(0, as_text(raw).find('\0'));
            const bool alone = std::ranges::all_of(raw.subspan(text.size()), [](std::uint8_t c) { return c == 0; });
            if (alone && !text.empty() && text::all_printable(as_bytes(text)) && text.find('\'') == std::string_view::npos) {
                out.description = text;
                continue;
            }
        }
        // (the last member, when it is zeros and reaches past the section's size in memory)
        const std::size_t end = part.find("\n};"), last = end == std::string::npos ? end : part.rfind("    uint1 z_", end);
        if (whole_section && last != std::string::npos && part.find('\n', last) == end && section->virtual_size != 0) {
            const std::uint64_t at = text::parse_int<std::uint64_t>(std::string_view(part).substr(last + 12, part.find('[', last) - last - 12), 16).value_or(0);
            const std::uint64_t count = text::parse_int<std::uint64_t>(std::string_view(part).substr(part.find('[', last) + 1, part.find(']', last) - part.find('[', last) - 1)).value_or(0);
            if (at < section->virtual_size && at + count > section->virtual_size)
                part.replace(last, end - last, std::format("    uint1 z_{:05x}[{}];", at, section->virtual_size - at));
            else if (at >= section->virtual_size && at > 0)
                part.erase(last - 1, end - last + 1);
        }
        out.text += part;
    }
    return out;
}

// What a symbol means when it is an import: the entry of `imports` the build named so.
struct ImportNames {
    std::map<std::string, const Lines::Imported*> by_symbol, by_name;   // `_codebreaker_import_3`; `CloseHandle`
    explicit ImportNames(const std::vector<Lines::Imported>& imports) {
        for (const Lines::Imported& i : imports) (i.symbol.starts_with("_codebreaker_import_") ? by_symbol[i.symbol] : by_name[c_name(i.symbol)]) = &i;
    }
    const Lines::Imported* find(std::string_view symbol) const {
        if (const auto i = by_symbol.find(std::string(symbol)); i != by_symbol.end()) return i->second;
        const auto n = by_name.find(c_name(symbol));
        return n == by_name.end() ? nullptr : n->second;
    }
};

// The original's import table with the build's symbols at the imports they mean; an import the original has not is added.
std::vector<ImportedModule> import_table(const formats::pe::Image& original, const std::set<std::string>& symbols, const ImportNames& names) {
    std::vector<ImportedModule> out;
    for (const formats::pe::ImportModule& m : original.import_table(false)) {
        ImportedModule mine{m.module, {}};
        for (const formats::pe::ImportSymbol& i : m.symbols)
            mine.imports.push_back({i.name.value_or(""), static_cast<std::uint16_t>(i.name ? i.hint.value_or(0) : i.ordinal.value_or(0)), {}});
        out.push_back(std::move(mine));
    }
    for (const std::string& symbol : symbols) {
        const Lines::Imported* i = names.find(symbol);
        if (i == nullptr) continue;
        const auto stem = [](std::string_view file) { return text::lower(file.substr(0, file.rfind('.'))); };
        auto m = std::ranges::find_if(out, [&](const ImportedModule& x) { return stem(x.name) == text::lower(i->module) || text::iequals(x.name, i->module); });
        if (m == out.end()) m = out.insert(out.end(), ImportedModule{i->module + ".dll", {}});
        auto e = std::ranges::find_if(m->imports, [&](const Import& x) { return x.name == i->name && (!i->name.empty() || x.number == i->number); });
        if (e == m->imports.end()) e = m->imports.insert(e, Import{i->name, i->number, {}});
        e->symbols.insert(symbol);
    }
    return out;
}

}  // namespace

void rename_exports(Bytes& data, const std::map<std::string, std::string>& names) {
    const formats::pe::Image made = formats::pe::Image::parse(data);
    const auto place = [&](std::uint32_t rva) -> std::size_t {
        for (const formats::pe::Section& s : made.sections())
            if (rva >= s.virtual_address && rva - s.virtual_address < s.raw_size) return s.raw_ptr + (rva - s.virtual_address);
        throw FormatError("the linked file", rva, "an export table that names a place the file does not hold");
    };
    const std::size_t table = place(word32(data, made.header().e_lfanew + 24 + 96));
    const std::uint32_t count = word32(data, table + 24);
    const std::size_t texts = place(word32(data, table + 32)), numbers = place(word32(data, table + 36));
    struct Entry {
        std::string name;
        std::uint32_t text;
        std::uint8_t low, high;
    };
    std::vector<Entry> entries;
    for (std::uint32_t n = 0; n < count; ++n) {
        const std::uint32_t text = word32(data, texts + 4 * n);
        const std::size_t at = place(text);
        std::size_t end = at;
        while (data.at(end) != 0) ++end;
        std::string name(data.begin() + static_cast<std::ptrdiff_t>(at), data.begin() + static_cast<std::ptrdiff_t>(end));
        if (const auto real = names.find(name); real != names.end()) {
            name = real->second;
            std::ranges::copy(name, data.begin() + static_cast<std::ptrdiff_t>(at));
        }
        entries.push_back({std::move(name), text, data.at(numbers + 2 * n), data.at(numbers + 2 * n + 1)});
    }
    std::ranges::stable_sort(entries, {}, &Entry::name);
    for (std::uint32_t n = 0; n < count; ++n) {
        set32(data, texts + 4 * n, entries[n].text);
        data[numbers + 2 * n] = entries[n].low;
        data[numbers + 2 * n + 1] = entries[n].high;
    }
}

std::vector<std::vector<std::string>> assembly_pieces(std::string_view source) {
    std::vector<std::vector<std::string>> out;
    for (const Piece& p : pieces_of(source)) {
        out.push_back({p.symbol});
        out.back().insert(out.back().end(), p.inner.begin(), p.inner.end());
    }
    return out;
}

namespace {

// Give the finished file what these linkers do not: where the import table is (they know it by the libraries it comes from, and ours is one
// object), and an end behind the last section (1.10's leaves two megabytes of nothing). `names` are the exports whose names a .DEF cannot say
// (it ends a name at its `@`), by the names they were linked under, which are as long.
void finish(const stdfs::path& image, const std::map<std::string, std::string>& names) {
    Bytes data = fs::read_file(image);
    const formats::pe::Image made = formats::pe::Image::parse(data, fs::to_text(image));
    std::uint64_t end = made.optional_header().headers_size;
    for (const formats::pe::Section& s : made.sections()) {
        if (s.raw_size != 0) end = std::max<std::uint64_t>(end, static_cast<std::uint64_t>(s.raw_ptr) + s.raw_size);
        if (s.name != ".idata") continue;
        const std::size_t directory = made.header().e_lfanew + 24 + 96 + 8;
        set32(data, directory, s.virtual_address);
        set32(data, directory + 4, std::max(s.virtual_size, 1U));
    }
    if (end < data.size()) data.resize(end);
    if (!names.empty()) rename_exports(data, names);
    fs::write_file(image, data);
}

}  // namespace

std::string Made::report(const Tools& tools) const {
    std::vector<std::string> out;
    if (image) {
        out.push_back(std::format("  Microsoft   {}, linked: {} bytes (the original is {}); {} functions from C, {} pieces kept as instructions", tools.name, size, original_size, compiled, assembled));
        out.push_back(std::format("              the original's bytes again: {} of {} from C, {} of {} assembled", compiled_same, compiled, assembled_same, assembled));
    } else {
        out.push_back(std::format("  Microsoft   {}: NOT linked", tools.name));
    }
    if (image && cpp_the_same != 0) out.push_back(std::format("              {} functions are from the program's C++ ({} of it have the original's code)", from_cpp, cpp_the_same));
    if (image && resources != 0) out.back() += std::format("; {} of {} resources the same", resources_same, resources);
    if (!tools.note.empty()) out.push_back("              " + tools.note);
    for (const std::string& n : notes) out.push_back("              " + n);
    for (std::size_t i = 0; i < std::min<std::size_t>(problems.size(), 8); ++i) out.push_back("              " + problems[i]);
    if (problems.size() > 8) out.push_back(std::format("              ... and {} more", problems.size() - 8));
    if (image) out.push_back("              " + fs::to_text(*image));
    return text::join(out, "\n");
}

Made build(const Built& b, const Tools& tools, const stdfs::path& folder, int workers, const std::vector<std::pair<std::string, std::string>>& cpp) {
    if (!b.folder || !b.linked()) throw UsageError(std::format("{}: there is no finished build to make again", b.name));
    const stdfs::path& from = *b.folder;
    const formats::pe::Image original = formats::pe::Image::open(b.original);
    const std::uint64_t base = original.header().image_base;
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    fs::make_dirs(folder);
    Made made;
    made.original_size = original.data().size();

    const Lines lines = read_lines(internal::read_text_lossy(from / "m.lnk"));
    const ImportNames import_names(lines.imports);
    std::set<std::string> import_c_names;
    for (const auto& [name, i] : import_names.by_name) import_c_names.insert(name);
    const std::string header = internal::read_text_lossy(from / "m.h");
    const std::map<std::string, Convention> conventions = conventions_of(header);
    const std::string their_header = header_for(header, import_c_names, tools.has_int64);
    fs::write_text(folder / "m.h", their_header);

    // ---- what is to be made, each with its place in the original
    std::map<std::string, std::uint64_t> exported;
    for (const formats::pe::Export& e : original.exports())
        if (e.name) exported.emplace(*e.name, e.rva);
    const auto place_of = [&](const std::string& name) -> std::optional<std::uint64_t> {
        if (name.starts_with("sub_") && all_hex(std::string_view(name).substr(4))) return text::parse_int<std::uint64_t>(std::string_view(name).substr(4), 16);
        const auto e = exported.find(name);
        return e == exported.end() ? std::nullopt : std::optional(e->second);
    };
    const std::optional<internal::Pieces32::Section> kept = internal::section_found_by_name(original);
    const auto in_kept = [&](std::optional<std::uint64_t> place) { return kept && place && base + *place >= kept->from && base + *place < kept->to; };
    struct Item {
        std::string stem, name;
        std::optional<std::uint64_t> place;   // RVA
        bool c = false;
        bool ok = false, same = false;
        std::string problem;
        Bytes object;
        bool no_result = false;   // (its C leaves it out: not compiled)
        bool cpp = false;         // from the C++
        bool better_in_cpp = false;
    };
    std::vector<Item> items;
    std::uint64_t last = 0;
    std::vector<std::pair<std::uint64_t, std::size_t>> order;   // (place, item)
    for (const std::string& stem : lines.files) {
        if (stem.size() < 2 || stem[0] != 'f' || !all_digits(std::string_view(stem).substr(1))) continue;
        std::string text = c_text(internal::read_text_lossy(from / (stem + ".c")), tools.has_int64);
        const std::string name = function_defined(text);
        const bool no_result = leaves_out_its_result(text);
        if (const auto c = conventions.find(name); c != conventions.end() && c->second.said) text = defined_as(text, name, c->second);
        if (in_kept(place_of(name))) text = in_section(text, kept->name);
        fs::write_text(folder / (stem + ".c"), text);
        Item i;
        i.stem = stem;
        i.name = name;
        i.place = place_of(name);
        i.c = true;
        if (no_result) {
            i.no_result = true;
            i.problem = stem + ": its C leaves out its result";
            made.without_result.push_back(name);
        }
        last = i.place.value_or(last);   // (the files are in the order of their addresses)
        order.emplace_back(last, items.size());
        items.push_back(std::move(i));
    }
    if (lines.files.contains("entry")) {   // (the build's own, for a module whose entry point is no function of its)
        fs::write_text(folder / "entry.c", c_text(internal::read_text_lossy(from / "entry.c"), tools.has_int64));
        order.emplace_back(last, items.size());
        items.push_back({"entry", "", std::nullopt, true, false, false, {}, {}});
    }
    std::vector<Piece> pieces;
    if (stdfs::is_regular_file(from / "asm.asm", ec)) pieces = pieces_of(internal::read_text_lossy(from / "asm.asm"));
    // A table at the module's very beginning, which another module reads by number (KRNL386 KERNEL32's): the piece that is linked first.
    const bool front = lines.files.contains("front");
    if (front) {
        std::string table = internal::read_text_lossy(from / "front.asm");
        const std::size_t segment = table.find("segment ");
        const std::size_t body = segment == std::string::npos ? segment : table.find('\n', segment);
        if (body == std::string::npos || original.sections().empty()) throw Error(std::format("{}: the table at its beginning has no source", b.name));
        table.insert(body + 1, "global _codebreaker_front\n_codebreaker_front:\n");
        std::vector<Piece> first = pieces_of(table);
        first.front().address = base + original.sections().front().virtual_address;
        pieces.insert(pieces.begin(), std::make_move_iterator(first.begin()), std::make_move_iterator(first.end()));
    }
    const std::size_t first_piece = items.size();
    last = 0;
    for (std::size_t n = 0; n < pieces.size(); ++n) {
        Item i;
        i.stem = std::format("a{:04}", n);
        if (pieces[n].address && *pieces[n].address >= base) i.place = *pieces[n].address - base;
        last = i.place.value_or(last);
        if (n == 0 && front) order.emplace(order.begin(), 0, items.size());
        else order.emplace_back(last, items.size());
        items.push_back(std::move(i));
    }
    std::ranges::stable_sort(order, {}, &std::pair<std::uint64_t, std::size_t>::first);

    // ---- the C
    parallel::ThreadPool pool(static_cast<std::size_t>(std::max(1, workers)));
    const auto take = [&](Item& i, const Ran& r) {
        i.ok = r.ok;
        if (!r.ok) {
            i.problem = i.stem + ": " + errors_of(r.said);
            return;
        }
        i.object = fs::read_file(folder / (i.stem + ".obj"));
        if (!i.c && in_kept(i.place)) {
            i.object = marked_as_code(std::move(i.object), kept->name);
            fs::write_file(folder / (i.stem + ".obj"), i.object);
        }
        if (i.place) i.same = same_code(i.object, original, *i.place);
    };
    // Many functions a run: the compiler starts three programs each time, which takes as long as the function. A run that fails says nothing of the others
    // in it for certain, and each of its functions is compiled by itself.
    constexpr std::size_t kPerRun = 20;
    std::vector<std::size_t> functions;
    for (std::size_t n = 0; n < first_piece; ++n)
        if (!items[n].no_result) functions.push_back(n);
    std::vector<char> together(first_piece, 0);
    parallel::parallel_for(pool, (functions.size() + kPerRun - 1) / kPerRun, [&](std::size_t batch) {
        const std::size_t from_here = batch * kPerRun, to_here = std::min(functions.size(), from_here + kPerRun);
        std::vector<std::string> args = {"-nologo", "-c"};
        args.insert(args.end(), tools.flags.begin(), tools.flags.end());
        for (std::size_t k = from_here; k < to_here; ++k) args.push_back(items[functions[k]].stem + ".c");
        if (!run(tools.compiler / "CL.EXE", std::move(args), folder, tools).ok) return;
        for (std::size_t k = from_here; k < to_here; ++k) together[functions[k]] = 1;
    });
    parallel::parallel_for(pool, functions.size(), [&](std::size_t k) {
        const std::size_t n = functions[k];
        std::vector<std::string> args = {"-nologo", "-c"};
        args.insert(args.end(), tools.flags.begin(), tools.flags.end());
        args.push_back(items[n].stem + ".c");
        take(items[n], together[n] != 0 ? Ran{true, {}} : run(tools.compiler / "CL.EXE", args, folder, tools));
        // (Visual C++ 4.0 divides by its library's __adj_fdiv for the first Pentiums, which brings all of the library in: SSFLWBOX.SCR was built without)
        constexpr std::string_view kDivides = "__adj_f";
        if (const Bytes& made_of = items[n].object; items[n].ok && !items[n].same && !std::ranges::search(made_of, kDivides, {}, {}, [](char c) { return static_cast<std::uint8_t>(c); }).empty()) {
            args.insert(args.end() - 1, "-QIfdiv-");
            take(items[n], run(tools.compiler / "CL.EXE", std::move(args), folder, tools));
        }
    });
    std::set<std::string> defined, wanted;
    const auto note_symbols = [&](const Bytes& object) {
        const coff::Object o = coff::Object::parse(object);
        for (const auto& y : o.symbols())
            if (y && y->cls == 2) (y->sec == 0 && y->value == 0 ? wanted : defined).insert(y->name);
    };
    for (const Item& i : items)
        if (i.ok) note_symbols(i.object);

    // ---- the data (a variable the instructions name is written `_codebreaker_data_3` in them)
    std::set<std::string> used = wanted;
    for (const Piece& p : pieces)
        for (const std::string& l : p.lines)
            for (const std::string& symbol : symbols_of(without_comment(l)))
                if (symbol.starts_with("_codebreaker_")) used.insert(symbol);
    Data data = data_for(internal::read_text_lossy(from / "data.c"), original, used, tools.has_int64, their_header);
    if (wanted.contains("__fltused")) data.text += "\nint _fltused = 0x9875;\n";   // (the C library's sign that floating point is used)
    fs::write_text(folder / "data.c", data.text);
    if (const Ran r = run(tools.compiler / "CL.EXE", {"-nologo", "-c", "-W1", "-Gz", "-DCODEBREAKER_DATA", "data.c"}, folder, tools); r.ok) note_symbols(fs::read_file(folder / "data.obj"));
    else made.problems.push_back("data: " + errors_of(r.said));

    // ---- the instructions: a function or an import has the symbol the C calls it by (its arguments' size is the compiler's count), else its plain name
    std::map<const Lines::Imported*, std::string> import_symbol;
    for (const std::string& w : wanted)
        if (w.starts_with("__imp_"))
            if (const Lines::Imported* i = import_names.find(std::string_view(w).substr(6))) import_symbol.emplace(i, w.substr(6));
    // (a function's symbol is the compiler's: how it takes its arguments is in it. The instructions say `_name`, or what OpenWatcom made of it)
    std::map<std::string, std::set<std::string>> c_symbols;
    for (const std::set<std::string>* set : {&defined, &wanted})
        for (const std::string& y : *set)
            if (!y.starts_with("__imp_") && import_names.find(y) == nullptr) c_symbols[c_name(y)].insert(y);
    std::map<std::string, std::string> renamed;
    const auto rename = [&](const std::string& symbol) -> const std::string& {
        const auto [at, fresh] = renamed.try_emplace(symbol, symbol);
        const auto c = c_symbols.find(c_name(symbol));
        if (fresh && !symbol.starts_with("__imp_") && c != c_symbols.end() && !c->second.contains(symbol)) {
            const auto has_it = std::ranges::find_if(c->second, [&](const std::string& y) { return defined.contains(y); });
            at->second = has_it != c->second.end() ? *has_it : *c->second.begin();
        }
        return at->second;
    };
    const auto with_symbols = [&](const std::string& line) {
        std::string out = line;
        for (const std::string& symbol : symbols_of(line))
            if (const std::string& to = rename(symbol); to != symbol) out = replaced(out, symbol, to);
        return out;
    };
    const auto import_text = [&](std::string line) {
        for (std::size_t at = line.find("_codebreaker_import_"); at != std::string::npos; at = line.find("_codebreaker_import_", at)) {
            std::size_t end = at + 20;
            while (end < line.size() && std::isdigit(static_cast<unsigned char>(line[end]))) ++end;
            const Lines::Imported* i = import_names.find(std::string_view(line).substr(at, end - at));
            // (the same import under its C name and under its number: one symbol)
            const Lines::Imported* named = nullptr;
            if (i != nullptr)
                for (const auto& [other, symbol] : import_symbol)
                    if (other->module == i->module && other->name == i->name && other->number == i->number) named = other;
            const std::string symbol = named != nullptr ? import_symbol.at(named) : std::string();
            if (symbol.empty()) {
                at = end;
                continue;
            }
            line.replace(at, end - at, symbol);
            at += symbol.size();
        }
        return line;
    };
    for (Piece& p : pieces) {
        // every way the C calls a function of the piece is a name of its beginning
        const auto call_names = [&](const std::string& symbol, std::size_t at) {
            const std::string own = rename(symbol);
            const auto c = c_symbols.find(c_name(symbol));
            if (c == c_symbols.end()) return;
            for (const std::string& other : c->second)
                if (other != own) p.lines.insert(p.lines.begin() + static_cast<std::ptrdiff_t>(at), {"global " + other, other + ":"});
        };
        call_names(p.symbol, 0);
        for (const std::string& symbol : p.inner)
            if (const auto at = std::ranges::find(p.lines, symbol + ":"); at != p.lines.end()) call_names(symbol, static_cast<std::size_t>(at - p.lines.begin()));
        for (std::string& l : p.lines) {
            if (l.ends_with(":")) l = rename(l.substr(0, l.size() - 1)) + ":";
            else if (l.starts_with("global ")) l = "global " + rename(std::string(text::trim(std::string_view(l).substr(7))));
        }
        p.symbol = rename(p.symbol);
    }
    std::map<std::string, std::size_t> label_owner;
    for (std::size_t n = 0; n < pieces.size(); ++n)
        for (const std::string& l : pieces[n].lines)
            if (l.ends_with(":")) label_owner.emplace(l.substr(0, l.size() - 1), n);
    std::vector<std::set<std::string>> outside(pieces.size());   // what each names of the others
    std::vector<std::vector<std::string>> written(pieces.size());
    std::vector<std::set<std::string>> open(pieces.size());      // the labels of each that others name
    for (std::size_t n = 0; n < pieces.size(); ++n) {
        for (const std::string& l : pieces[n].lines) {
            if (l.starts_with("global ")) {
                open[n].insert(std::string(text::trim(std::string_view(l).substr(7))));
                continue;
            }
            std::string line = with_symbols(import_text(masm_line(l)));
            for (const std::string& symbol : symbols_of(line)) {
                const auto owner = label_owner.find(symbol);
                if (owner != label_owner.end() && owner->second == n) continue;
                outside[n].insert(symbol);
                if (owner != label_owner.end()) open[owner->second].insert(symbol);
            }
            if (!text::trim(line).empty()) written[n].push_back(std::move(line));
        }
    }
    for (std::size_t n = 0; n < pieces.size(); ++n) open[n].insert(pieces[n].symbol);
    // One assembly file of the pieces `which`, in that order.
    const auto write_pieces = [&](const std::string& stem, const std::vector<std::size_t>& which) {
        std::set<std::string> named, given;
        std::string of;
        for (const std::size_t n : which) {
            named.insert(outside[n].begin(), outside[n].end());
            given.insert(open[n].begin(), open[n].end());
            if (of.size() < 300) of += (of.empty() ? "" : ", ") + pieces[n].symbol;   // (a line of MASM's has 512 characters at most)
            else if (!of.ends_with(" ...")) of += " ...";
        }
        std::vector<std::string> text = {"; " + of + ", kept as the original's instructions", " .586P", " .MODEL FLAT", " OPTION CASEMAP:NONE, DOTNAME, NOSCOPED"};
        for (const std::string& x : named)
            if (!given.contains(x)) text.push_back(std::format(" EXTRN {}:{}", x, x.starts_with("__imp_") || x.find("codebreaker_data") != std::string::npos ? "DWORD" : "NEAR"));
        for (const std::string& x : given) text.push_back(" PUBLIC " + x);
        text.insert(text.end(), {" .CODE", " ASSUME fs:NOTHING, gs:NOTHING"});
        bool apart = false;
        for (const std::size_t n : which) {
            if (const bool now = in_kept(items[first_piece + n].place); now != apart) {
                if (now) text.push_back(std::format("{} SEGMENT DWORD PUBLIC 'CODE'", kept->name));
                else text.insert(text.end(), {kept->name + " ENDS", " .CODE"});
                text.emplace_back(" ASSUME fs:NOTHING, gs:NOTHING");
                apart = now;
            }
            if (which.size() > 1) text.emplace_back(" ALIGN 4");   // (what each has as an object of its own)
            text.insert(text.end(), written[n].begin(), written[n].end());
        }
        if (apart) text.push_back(kept->name + " ENDS");
        text.emplace_back(" END");
        fs::write_text(folder / (stem + ".asm"), text::join(text, "\r\n") + "\r\n");
    };
    for (std::size_t n = 0; n < pieces.size(); ++n) write_pieces(items[first_piece + n].stem, {n});
    parallel::parallel_for(pool, pieces.size(), [&](std::size_t n) {
        Item& i = items[first_piece + n];
        take(i, run(tools.assembler, {"-nologo", "-c", "-coff", "-Cp", i.stem + ".asm"}, folder, tools));
        if (!i.ok) i.problem = pieces[n].symbol + ", " + i.problem;
    });
    // ---- the C++: each function that has the original's code there takes the place of its C or its instructions
    if (!cpp.empty()) {
        const stdfs::path of_cpp = folder / "cpp";
        fs::make_dirs(of_cpp);
        // (4.0's headers are not at hand: what the source reads of them, 2.0's have too)
        const std::string headers = "-I" + fs::to_text(tools.compiler.parent_path().parent_path() / "msvc-2.0" / "INCLUDE");
        const CppTools with = {
            [&](const std::vector<std::string>& flags, const std::string& source, const std::string& object) {
                std::vector<std::string> args = {"-nologo", "-c", headers};
                args.insert(args.end(), flags.begin(), flags.end());
                args.insert(args.end(), {"-Fo" + object, source});
                Ran r = run(tools.compiler / "CL.EXE", std::move(args), of_cpp, tools);
                return std::make_pair(r.ok, std::move(r.said));
            },
            [&](const std::string& name, const std::string& body) { fs::write_text(of_cpp / name, body); },
            [&](const std::string& name) { return fs::read_file(of_cpp / name); },
        };
        // (a program's own files for speed or not optimised at all, and Microsoft's library in it for size: WB32 is the last two)
        const std::vector<std::vector<std::string>> ways = {{"-O2", "-Gy", "-GX"}, {"-O1", "-Gy", "-GX"}, {"-Od", "-Ob1", "-Gy", "-GX"}};
        const CppMade of_source = compile_cpp(cpp, ways, original, with, workers);
        made.cpp_the_same = of_source.functions.size();
        for (std::size_t n = 0; n < items.size(); ++n) {
            Item& i = items[n];
            const auto f = i.place && i.ok ? of_source.functions.find(*i.place) : of_source.functions.end();
            if (f == of_source.functions.end()) continue;
            if (!i.same) {
                i.better_in_cpp = i.c;
                continue;
            }
            Bytes object = object_of_cpp(i.object, f->second);
            if (object.empty()) continue;
            i.object = std::move(object);
            i.cpp = true;
            fs::write_file(folder / (i.stem + ".obj"), i.object);
            stdfs::remove(folder / (i.stem + (i.c ? ".c" : ".asm")), ec);
            ++made.from_cpp;
        }
        for (const std::string& why : of_source.not_compiled) made.notes.push_back("C++ not compiled: " + why);
    }
    for (std::size_t n = 0; n < first_piece; ++n) {
        const Item& i = items[n];
        if (!i.name.empty() && !i.no_result) (!i.ok ? made.refused_c : i.better_in_cpp ? made.better_in_cpp : made.kept_c).push_back(i.name);
    }
    for (std::size_t n = first_piece; n < items.size(); ++n) {
        if (items[n].ok) note_symbols(items[n].object);
        if (items[n].ok && !items[n].same) made.assembled_different.push_back(pieces[n - first_piece].symbol);
    }
    for (const Item& i : items) {
        if (!i.problem.empty()) made.problems.push_back(i.problem);
        (i.c ? made.compiled : made.assembled) += i.ok ? 1 : 0;
        (i.c ? made.compiled_same : made.assembled_same) += i.same ? 1 : 0;
    }

    if (!made.problems.empty()) return made;

    // ---- the imports
    std::set<std::string> import_symbols, called;
    bool library = false;
    for (const std::string& w : wanted) {
        if (defined.contains(w)) continue;
        const bool slot = w.starts_with("__imp_");
        const std::string symbol = slot ? w.substr(6) : w;
        if (import_names.find(symbol) == nullptr) {
            library = true;
            continue;
        }
        import_symbols.insert(symbol);
        if (!slot) called.insert(symbol);
    }
    // (the library's part of a `__try` unwinds the stack with the system's RtlUnwind, which nothing of the module may name itself: MPR.DLL)
    const bool tries = std::ranges::any_of(wanted, [&](const std::string& w) { return !defined.contains(w) && (w.starts_with("__except_handler") || w.ends_with("_unwind2")); });
    if (constexpr const char* kUnwind = "_RtlUnwind@16"; tries && !defined.contains(kUnwind) && import_names.find(kUnwind) != nullptr) {
        import_symbols.insert(kUnwind);
        called.insert(kUnwind);
    }
    const std::vector<ImportedModule> imports = import_table(original, import_symbols, import_names);
    if (!imports.empty()) fs::write_file(folder / "imports.obj", import_object(imports, called));

    // ---- linked in the original's order
    std::vector<std::string> def = {(original.header().is_dll() ? "LIBRARY " : "NAME ") + lines.module};
    if (!data.description.empty()) def.push_back("DESCRIPTION '" + data.description + "'");
    if (!lines.exports.empty()) def.emplace_back("EXPORTS");
    std::map<std::string, std::string> linked_as;   // {what a decorated export is called in the .DEF: its name}
    std::vector<Exported> asked_for;
    for (const formats::pe::Export& e : original.exports())
        if (const auto symbol = lines.exports.find(e.ordinal); symbol != lines.exports.end()) asked_for.push_back({static_cast<std::uint32_t>(e.ordinal), e.name.value_or(""), c_name(symbol->second)});   // (the linker finds `_Name@4` by `Name`)
    for (std::string& line : export_lines(asked_for, linked_as)) def.push_back(std::move(line));
    fs::write_text(folder / "m.def", text::join(def, "\r\n") + "\r\n");
    if (!lines.resources.empty()) {
        if (tools.resources.empty()) {
            made.problems.emplace_back("the resources are left out: there is no CVTRES.EXE");
        } else {
            // (the build's own .rc, which names its files from the working folder: Microsoft's compiler is run there)
            const stdfs::path script = stdfs::absolute(folder / "m.rc");
            fs::write_text(script, resource_script(internal::read_text_lossy(from / stdfs::path(b.name).stem().concat(".rc"))));
            const std::vector<formats::resources::Resource> theirs = resources::read_module(b.original).resources;
            const stdfs::path res = stdfs::absolute(folder / "m.res");
            Ran r = run(tools.resource_compiler, {"-r", "-fo" + res.string(), script.string()}, from, tools);
            resources::Rebuilt compared;
            if (r.ok) resources::compare(theirs, resources::read_res(fs::read_file(res), true), true, compared);
            if (!r.ok || !compared.same()) {   // (a statement OpenWatcom's takes and this one does not, or takes otherwise)
                made.notes.push_back("the resources are carried as the original's bytes: " + (r.ok ? compared.line() : errors_of(r.said)));
                fs::write_file(res, resource_file(theirs));
            }
            r = run(tools.resources, {"-i386", "-o", "resources.obj", "m.res"}, folder, tools);
            if (!r.ok) made.problems.push_back("resources: " + errors_of(r.said));
        }
    }
    const formats::pe::OptionalHeader asked = original.optional_header();
    static constexpr std::array<std::string_view, 4> kSubsystems = {"NATIVE", "NATIVE", "WINDOWS", "CONSOLE"};
    // The old linkers break ("INTERNAL ERROR") at some 355 objects: of a module with more, neighbouring pieces of instructions are assembled as one, and what is
    // still beside each other after that is put into one object (join_objects).
    constexpr std::size_t kObjects = 300, kTogether = 32;
    std::vector<std::string> objects;
    std::vector<std::vector<std::size_t>> joined;
    for (const auto& [place, n] : order) {
        const bool piece = n >= first_piece && order.size() > kObjects && !items[n].cpp;
        if (piece && !objects.empty() && objects.back().empty() && joined.back().size() < kTogether) {
            joined.back().push_back(n - first_piece);
            continue;
        }
        objects.push_back(piece ? std::string() : items[n].stem + ".obj");
        if (piece) joined.push_back({n - first_piece});
    }
    std::vector<std::string> not_joined(joined.size());
    parallel::parallel_for(pool, joined.size(), [&](std::size_t n) {
        const std::string stem = std::format("j{:04}", n);
        write_pieces(stem, joined[n]);
        if (const Ran r = run(tools.assembler, {"-nologo", "-c", "-coff", "-Cp", stem + ".asm"}, folder, tools); !r.ok) not_joined[n] = stem + ": " + errors_of(r.said);
        else if (kept) fs::write_file(folder / (stem + ".obj"), marked_as_code(fs::read_file(folder / (stem + ".obj")), kept->name));
    });
    for (const std::string& problem : not_joined)
        if (!problem.empty()) made.problems.push_back(problem);
    if (!made.problems.empty()) return made;
    for (std::size_t n = 0, group = 0; n < objects.size(); ++n)
        if (objects[n].empty()) objects[n] = std::format("j{:04}.obj", group++);
    if (objects.size() > kObjects) {
        std::vector<std::string> fewer;
        for (std::size_t n = 0; n < objects.size(); n += kTogether) {
            std::vector<Bytes> several;
            for (std::size_t k = n; k < std::min(n + kTogether, objects.size()); ++k) several.push_back(fs::read_file(folder / objects[k]));
            fewer.push_back(std::format("k{:04}.obj", fewer.size()));
            fs::write_file(folder / fewer.back(), join_objects(several));
        }
        objects = std::move(fewer);
    }

    std::vector<std::string> link = {"-NOLOGO", "-DEF:m.def", "-NODEFAULTLIB", "-MAP:m.map", std::format("-OUT:{}", b.name), std::format("-BASE:0x{:x}", base)};
    link.push_back(std::format("-SUBSYSTEM:{},{}.{}", kSubsystems[std::min<std::size_t>(asked.subsystem, 3)], asked.subsystem_version.major, asked.subsystem_version.minor));
    link.push_back(std::format("-HEAP:0x{:x},0x{:x}", asked.heap_reserve, asked.heap_commit));
    if (original.header().is_dll()) link.emplace_back("-DLL");
    else link.push_back(std::format("-STACK:0x{:x},0x{:x}", asked.stack_reserve, asked.stack_commit));
    if (!lines.entry.empty()) link.push_back("-ENTRY:" + c_name(lines.entry));
    else if (original.header().is_dll()) link.emplace_back("-NOENTRY");
    if (lines.shared_data) link.emplace_back("-SECTION:.data,RWS");
    if (lines.shared_bss) link.emplace_back("-SECTION:.bss,RWS");
    if (lines.shared_apart) link.push_back(std::format("-SECTION:{},RWS", kSharedSection));
    link.insert(link.end(), objects.begin(), objects.end());
    link.emplace_back("data.obj");
    if (!imports.empty()) link.emplace_back("imports.obj");
    if (stdfs::is_regular_file(folder / "resources.obj", ec)) link.emplace_back("resources.obj");
    if (library) link.push_back(fs::to_text(tools.libraries / "LIBC.LIB"));   // (what the compiler itself calls: _ftol, the stack probe)
    fs::write_text(folder / "m.rsp", text::join(link, "\r\n") + "\r\n");
    Ran r = run(tools.linker / "LINK.EXE", {"@m.rsp"}, folder, tools);
    // (a module that was linked with a C library has that library's functions, by their names once they are known, and what the compiler calls may bring
    // the library's own in beside them: __local_unwind2 of WININET. The module's get another name, as long, in every object; one it exports keeps its name.)
    for (int round = 0; round < 4 && !r.ok; ++round) {
        std::map<std::string, std::string> others;
        for (const std::string& symbol : also_in_library(r.said))
            if (!linked_as.contains(symbol) && std::ranges::none_of(asked_for, [&](const Exported& e) { return c_name(symbol) == e.symbol; })) others.emplace(symbol, symbol.substr(0, symbol.size() - 1) + "$");
        if (others.empty()) break;
        std::vector<std::string> ours = objects;
        ours.emplace_back("data.obj");
        for (const std::string& object : ours) {
            const Bytes before = fs::read_file(folder / object);
            Bytes changed = before;
            for (const auto& [symbol, other] : others) changed = with_symbol_renamed(std::move(changed), symbol, other);
            if (changed != before) fs::write_file(folder / object, changed);
        }
        r = run(tools.linker / "LINK.EXE", {"@m.rsp"}, folder, tools);
    }
    if (const stdfs::path image = folder / b.name; r.ok && stdfs::is_regular_file(image, ec)) {
        finish(image, linked_as);
        fs::write_file(image, with_rights_of(fs::read_file(image), original));
        if (kept) {
            const formats::pe::Image linked = formats::pe::Image::open(image);
            if (std::ranges::count(linked.sections(), kept->name, &formats::pe::Section::name) != 1) {
                made.problems.push_back(std::format("the linked file has not one section {}, which the module looks for", kept->name));
                return made;
            }
        }
        // (a linker leaves an export out without a word, and only the program that needs it notices)
        std::map<std::uint32_t, std::string> there;
        for (const formats::pe::Export& e : formats::pe::Image::open(image).exports()) there.emplace(static_cast<std::uint32_t>(e.ordinal), e.name.value_or(""));
        std::vector<std::string> lacking;
        for (const Exported& e : asked_for)
            if (const auto at = there.find(e.ordinal); at == there.end() || at->second != e.name) lacking.push_back(std::format("{}{}", e.ordinal, e.name.empty() ? "" : " " + e.name));
        if (!lacking.empty()) {
            made.problems.push_back(std::format("{} exports are not in the linked file as they are in the original: {}", lacking.size(), text::join(lacking, ", ").substr(0, 300)));
            return made;
        }
        std::set<std::string> theirs_named;   // (and an import of a name the module has not is a program that does not start)
        for (const formats::pe::Import& i : original.imports()) theirs_named.insert(text::lower(i.dll) + " " + i.name);
        std::vector<std::string> strange;
        for (const formats::pe::Import& i : formats::pe::Image::open(image).imports())
            if (!theirs_named.contains(text::lower(i.dll) + " " + i.name) && !(library && text::lower(i.dll) == "kernel32.dll")) strange.push_back(i.dll + " " + i.name);   // (the compiler's library has calls of its own)
        if (!strange.empty()) {
            made.problems.push_back(std::format("{} imports of the linked file are not in the original: {}", strange.size(), text::join(strange, ", ").substr(0, 300)));
            return made;
        }
        made.image = image;
        made.size = fs::file_size(image);
        const std::vector<formats::resources::Resource> theirs = resources::read_module(b.original).resources;
        if (!theirs.empty()) {
            resources::Rebuilt compared;
            resources::compare(theirs, resources::read_module(image).resources, true, compared);
            made.resources = compared.total;
            made.resources_same = compared.identical + compared.equivalent;
        }
    } else {
        for (const std::string_view line : text::lines(r.said))
            if (line.find("error") != std::string_view::npos) made.problems.emplace_back(text::trim(line));
        if (made.problems.empty()) made.problems.push_back("the linker: " + errors_of(r.said));
    }
    return made;
}

}  // namespace cb::build::module::microsoft
