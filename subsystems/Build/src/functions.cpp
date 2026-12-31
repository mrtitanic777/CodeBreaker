#include "build/functions.hpp"
#include "build/own_front.hpp"
#include "build/x86cc/x86cc.hpp"
#include "build/period_link.hpp"
#include "build/library_routines32.hpp"
#include "build/long_routines16.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <functional>
#include <iterator>
#include <set>
#include <condition_variable>
#include <format>

#include "base/cache.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/dos_name.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/c_text.hpp"
#include "decompile/period16.hpp"
#include "formats/omf.hpp"
#include "toolchain/asm/own_assembler.hpp"
#include "tool_calls.hpp"

namespace cb::build::functions {

namespace stdfs = std::filesystem;
using std::chrono::milliseconds;

namespace {

constexpr std::size_t kMaxReason = 100;           // how much of a compiler's message is kept
constexpr std::size_t kClBatch = 32;              // texts to one cl.exe at most (build_msvc)
constexpr int kCppRepairRounds = 6;               // a C++ function's rounds of casts the compiler asked for (build_msvc)
constexpr std::size_t kMaxSourceLine = 200;       // and of the source line it is about
constexpr std::size_t kMaxLinkReason = 200;
constexpr std::size_t kMaxLinkLogTail = 160;
constexpr int kMaxLinkRepairs = 80;               // how often a failed 16-bit link is repaired by standing in for a function
constexpr std::string_view kMarkedFolder = std::string_view("\0here\0", 6);   // a folder in a kept message
constexpr std::string_view kHeaderInclude = "#include \"m.h\"\n\n";
constexpr milliseconds kLinkTimeout = std::chrono::minutes(15);
constexpr milliseconds kAssemblerTimeout = std::chrono::minutes(5);

// OMF record kinds the object digest and omf_here single out: the header, comments, and the module end.
constexpr std::uint8_t kOmfTheadr = 0x80, kOmfComent = 0x88, kOmfModend = 0x8A, kOmfModend32 = 0x8B;
constexpr std::uint8_t kComentDependency = 0xE9;   // COMENT class of a dependency record: file, with its date

// ---- small helpers ----------------------------------------------------------------------------------------------------

std::string text_of(const Bytes& b) { return text::sanitize_utf8(as_text(b)); }

// The first `n` bytes, cut at a character boundary.
std::string head_of(std::string_view s, std::size_t n) {
    if (s.size() <= n) return std::string(s);
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return std::string(s.substr(0, n));
}

// The last `n` bytes, cut at a character boundary.
std::string tail_of(std::string_view s, std::size_t n) {
    if (s.size() <= n) return std::string(s);
    std::size_t from = s.size() - n;
    while (from < s.size() && (static_cast<unsigned char>(s[from]) & 0xC0) == 0x80) ++from;
    return std::string(s.substr(from));
}

std::string folder_text(const stdfs::path& folder) {
    std::error_code ec;
    stdfs::path p = stdfs::absolute(folder, ec).lexically_normal();
    std::string out = fs::to_text(p);
    std::replace(out.begin(), out.end(), '/', '\\');   // (the backslashes the tools write)
    return out;
}

void remove_quietly(const stdfs::path& p) {
    std::error_code ec;
    stdfs::remove(p, ec);
}

bool contains(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

std::string stem_name(std::size_t i) { return std::format("f{:04}", i); }

std::string get_or(const Env& env, const char* name) {
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
}

std::vector<std::string> plus(std::span<const std::string> flags, std::span<const std::string> more) {
    std::vector<std::string> out(flags.begin(), flags.end());
    out.insert(out.end(), more.begin(), more.end());
    return out;
}

std::vector<std::string> plus(std::span<const std::string> flags, std::string extra) {
    std::vector<std::string> out(flags.begin(), flags.end());
    out.push_back(std::move(extra));
    return out;
}

std::vector<std::string> flags_for(std::span<const std::string> flags, const ExtraFlags& more, const std::string& name) {
    const auto it = more.find(name);
    return it == more.end() ? std::vector<std::string>(flags.begin(), flags.end()) : plus(flags, std::span<const std::string>(it->second));
}

// A digest of fields that cannot run into each other: each is written with its length.
class KeyBuilder {
public:
    KeyBuilder() : hasher_(crypto::Hasher::Algorithm::Sha256) {}
    KeyBuilder& add(std::string_view field) {
        std::uint8_t length[8];
        for (int i = 0; i < 8; ++i) length[i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(field.size()) >> (8 * i));
        hasher_.update(ByteView(length, 8));
        hasher_.update(as_bytes(field));
        return *this;
    }
    KeyBuilder& add(std::span<const std::string> fields) {
        add(std::to_string(fields.size()));
        for (const std::string& f : fields) add(f);
        return *this;
    }
    std::string finish() {
        const auto digest = hasher_.finish();
        return crypto::to_hex(ByteView(digest.data(), digest.size()));
    }

private:
    crypto::Hasher hasher_;
};

// A text file, UTF-8, '\n' line ends.
void write_source(const stdfs::path& p, std::string_view text) { fs::write_text(p, text); }

process::ProcessResult run_tool(const stdfs::path& exe, std::span<const std::string> args, const stdfs::path& cwd, const Env& env,
                                milliseconds timeout) {
    process::ProcessSpec spec;
    spec.argv.push_back(fs::to_text(exe));
    spec.argv.insert(spec.argv.end(), args.begin(), args.end());
    spec.cwd = cwd;
    spec.env = env;
    spec.timeout = timeout;
    return process::run(spec);
}

std::string log_of(const process::ProcessResult& r) { return text_of(r.out) + text_of(r.err); }

// ---- the compilers' messages ------------------------------------------------------------------------------------------

// What a compiler said about a rejected function: its first error, with the source line it names.
struct Complaint {
    std::string why;
    bool with_line = false;
};

Complaint complaint_wcc(std::string_view log, std::string_view text) {
    static const Regex error_line(R"(\((\d+)\): Error! (E\d+: [^\r\n]*))");
    Complaint c;
    if (const auto m = error_line.search(log)) {
        c.with_line = true;
        c.why = head_of(m->group(2), kMaxReason);
        // (with the line it is about: the source is the header include, a blank line, then the text)
        std::vector<std::string_view> source = {"#include \"m.h\"", ""};
        for (std::string_view line : text::lines(text)) source.push_back(line);
        const auto line_no = text::parse_int<std::size_t>(m->group(1));
        if (line_no && *line_no > 0 && *line_no <= source.size())
            c.why += " -- " + head_of(text::trim(source[*line_no - 1]), kMaxSourceLine);
    } else {
        c.why = head_of(tail_of(text::trim(log), kMaxReason), kMaxReason);
        if (c.why.empty()) c.why = "the compiler failed";
    }
    return c;
}

// The same of WinCompiler's own compiler. The line is that of the text, as above.
Complaint complaint_own(std::string_view log, std::string_view file, std::string_view text) {
    const auto error = own_front::first_error(log, file);
    if (!error) return complaint_wcc(log, text);
    Complaint c{head_of(error->text, kMaxReason), true};
    const std::vector<std::string_view> lines = text::lines(text);
    if (error->line > 2 && error->line - 3 < lines.size()) c.why += " -- " + head_of(text::trim(lines[error->line - 3]), kMaxSourceLine);
    return c;
}

// ---- OMF objects ------------------------------------------------------------------------------------------------------

struct OmfRecord {
    std::uint8_t kind;
    Bytes body;
    std::uint8_t check;
};

// The records of an object file; nullopt if it is not one whole (records that end where they should).
std::optional<std::vector<OmfRecord>> omf_records(ByteView obj) {
    std::vector<OmfRecord> out;
    std::size_t i = 0;
    const std::size_t n = obj.size();
    while (i + 3 <= n) {
        const std::size_t end = i + 3 + (obj[i + 1] | (static_cast<std::size_t>(obj[i + 2]) << 8));
        if (end > n || end < i + 4) return std::nullopt;
        out.push_back({obj[i], Bytes(obj.begin() + static_cast<std::ptrdiff_t>(i) + 3, obj.begin() + static_cast<std::ptrdiff_t>(end) - 1), obj[end - 1]});
        i = end;
    }
    if (i != n) return std::nullopt;
    return out;
}

// (time, date) as DOS keeps them (OpenWatcom's dependency record).
std::optional<std::pair<std::uint16_t, std::uint16_t>> dos_time(std::chrono::system_clock::time_point time) {
    // (OpenWatcom's C library: with no TZ, its local time is UTC)
    const auto when = std::chrono::floor<std::chrono::seconds>(time);
    const auto day = std::chrono::floor<std::chrono::days>(when);
    const std::chrono::year_month_day ymd(day);
    const std::chrono::hh_mm_ss<std::chrono::seconds> hms(when - day);
    const int year = static_cast<int>(ymd.year());
    const unsigned month = static_cast<unsigned>(ymd.month()), mday = static_cast<unsigned>(ymd.day());
    const auto clock = static_cast<std::uint16_t>((hms.hours().count() << 11) | (hms.minutes().count() << 5) | (hms.seconds().count() / 2));
    const auto date = static_cast<std::uint16_t>(((year - 1980) << 9) | (month << 5) | mday);
    return std::pair{clock, date};
}

// ... of a file's modification.
std::optional<std::pair<std::uint16_t, std::uint16_t>> dos_stamp(const stdfs::path& p) {
    std::error_code ec;
    const auto written = cb::fs::last_write_time(p, ec);
    if (ec) return std::nullopt;
    return dos_time(std::chrono::time_point_cast<std::chrono::system_clock::duration>(std::chrono::clock_cast<std::chrono::system_clock>(written)));
}

bool starts_with_bytes(const Bytes& b, const Bytes& prefix, std::size_t from = 0) {
    return b.size() >= from + prefix.size() && std::equal(prefix.begin(), prefix.end(), b.begin() + static_cast<std::ptrdiff_t>(from));
}

}  // namespace

// ---- constants ------------------------------------------------------------------------------------------------------

bool with_wincompiler() {
    static const bool wanted = env::flag("CB_WINCOMPILER") || own_front::wanted();
    return wanted;
}

MadeOf MadeOf::this_program() {
    const tool_calls::Calls& calls = tool_calls::calls();
    MadeOf out{own_front::wanted(), with_wincompiler(), calls.compilers, calls.own_compiler, calls.own_assembler, calls.own_linker};
    if (period_link::is_chosen()) out.linker = env::get("CB_WLINK").value();
    return out;
}

std::string made_by(const MadeOf& tools) {
    if (tools.is_own) return " made by the own compiler " + tools.compiler + " and assembler " + tools.assembler;
    return tools.has_own_generator ? " made by the own generator " + tools.x86cc : std::string();
}

std::string linked_by(const MadeOf& tools) { return " linked by " + tools.linker; }

std::string compiler_stamp(const stdfs::path& wcc, const MadeOf& tools) {
    return tools.is_own ? "ours" : base::cache::tool_id(wcc) + " x86cc " + tools.x86cc;
}

std::string built_in_compiler(const stdfs::path& exe, const MadeOf& tools) {
    const std::string stem = text::lower(fs::to_text(exe.stem()));
    if (stem != "wcc" && stem != "wcc386") return {};
    if (tools.is_own) return "own compiler " + tools.compiler;
    return x86cc::available() && env::get("CB_WCC").value_or("") != "exe" ? "x86cc" + tools.x86cc : std::string();
}

bool without_optimization() {
    static const bool wanted = with_wincompiler() && env::flag("CB_WINCOMPILER_OD");
    return wanted;
}

const std::vector<std::string>& cflags16() {
    static const std::vector<std::string> own = [] {
        // (not -bt=windows, which gives every far function the entry for Windows: in Microsoft's modules few have it, and those get -zW)
        std::vector<std::string> out = {"-bt=dos", "-d_WINDOWS", "-mm", "-ecd", "-zu", "-zc", "-zl", "-zq", "-w0", "-s", "-3", "-zfp", "-zgp", "-zastd=c99", "-e=20", "-j"};
        out.emplace_back("-zmsc");
        if (without_optimization()) out.emplace_back("-od");
        else out.insert(out.end(), {"-obmilr", "-os", "-oh"});
        return out;
    }();
    if (with_wincompiler()) return own;
    static const std::vector<std::string> flags = {"-bt=windows", "-mm", "-ecd", "-zu", "-zc", "-zl", "-zq", "-w0", "-s", "-3",
                                                   "-zfp", "-zgp", "-zastd=c99", "-e=20", "-j",
                                                   // (a test of a pointer already read through is made all the same: Windows' code reads through null far pointers
                                                   // and tests them after -- SETUPX's WILDCARDSTRCMPI called AnsiNext with the null the original kept from it)
                                                   "-oz"};
    return flags;
}

const std::vector<std::string>& cflags32() {
    static const std::vector<std::string> flags = [] {
        std::vector<std::string> out;
        for (const std::string_view f : decompile::c_text::cflags()) out.emplace_back(f);
        if (with_wincompiler())
            for (const char* f : {"-4r", "-zmss", "-oilr", "-oh"}) out.emplace_back(f);
        if (const auto version = env::get("CB_OWN_FRONT_VC"); version && own_front::wanted()) out.push_back("-vc=" + *version);
        return out;
    }();
    return flags;
}

const std::vector<std::string>& cflags_powerpc() {
    static const std::vector<std::string> flags = {"/nologo", "/c", "/TC", "/O2", "/GS-", "/Zl", "/Gy", "/W0", "/FIm.h"};
    return flags;
}

// ---- texts ----------------------------------------------------------------------------------------------------------

std::string prototype(std::string_view text) {
    std::string_view head = text.substr(0, text.find('{'));
    if (const auto close = head.find(')'); close != std::string_view::npos) head = head.substr(0, close + 1);   // without old-style argument lines
    return text::join(text::split_ws(head), " ") + ";";
}

std::string stand_in(std::string_view text) {
    std::string head = prototype(text);
    head.pop_back();
    // (with the old-style argument lines kept: a parameter they declare, left out, is an int -- not what the header's
    // prototype of the function says)
    const std::string_view whole = text::rtrim(text.substr(0, text.find('{')));
    const auto words = text::split_ws(head);
    const bool is_void = !words.empty() && words.front() == "void";
    return std::string(whole) + (is_void ? "\n{\n}\n" : "\n{\n  return 0;\n}\n");
}

bool is_member_name(std::string_view name) { return name.find("::") != std::string_view::npos; }

std::string member_symbol_prefix(std::string_view qualified) {
    std::vector<std::string> parts;
    for (std::size_t from = 0;;) {
        const std::size_t at = qualified.find("::", from);
        parts.emplace_back(qualified.substr(from, at == std::string_view::npos ? std::string_view::npos : at - from));
        if (at == std::string_view::npos) break;
        from = at + 2;
    }
    if (parts.size() < 2) return {};
    std::string out = "?" + parts.back() + "@";
    for (std::size_t k = parts.size() - 1; k-- > 0;) out += parts[k] + "@";
    return out + "@";
}

std::string stand_in_member(std::string_view text) {
    // (the method's alternate name kept: C that calls it by its C name still links)
    std::string out = stand_in(text);
    const std::size_t pragma = text.find("#pragma comment(linker, \"/ALTERNATENAME:");
    if (pragma == std::string_view::npos) return out;
    const std::size_t brace = out.find("\n{\n");
    if (brace == std::string::npos) return out;
    const std::string_view line = text.substr(pragma, text.find('\n', pragma) - pragma);
    return out.insert(brace + 3, std::string(line) + "\n");
}

std::optional<std::string> cpp_repair(std::string_view text, std::span<const std::pair<std::size_t, std::string>> errors) {
    static const Regex wanted(R"(^C2440: '(=|initializing|return)': cannot convert from '.*' to '(.*)'$)");
    std::vector<std::string> lines;
    for (const std::string_view l : text::split(text, '\n')) lines.emplace_back(l);
    std::set<std::size_t> touched;
    for (const auto& [line, message] : errors) {
        const auto m = wanted.match(message);
        if (!m || line == 0 || line > lines.size() || touched.contains(line)) continue;
        const std::string op(m->group(1)), type(m->group(2));
        std::string& l = lines[line - 1];
        const std::size_t end = l.rfind(';');
        if (end == std::string::npos || text::trim(l.substr(end + 1)) != "") continue;
        if (op == "return") {
            const std::size_t at = l.find("return ");
            if (at == std::string::npos || text::trim(l.substr(0, at)) != "") continue;
            l = l.substr(0, at) + "return (" + type + ")(" + std::string(text::trim(l.substr(at + 7, end - at - 7))) + ");";
            touched.insert(line);
            continue;
        }
        // the statement's assignment: the first `=` outside brackets that is not part of ==, !=, <=, >= or a compound operator
        int depth = 0;
        std::size_t eq = std::string::npos;
        for (std::size_t k = 0; k < end; ++k) {
            const char c = l[k];
            if (c == '(' || c == '[') ++depth;
            else if (c == ')' || c == ']') --depth;
            else if (c == '=' && depth == 0) {
                const char before = k > 0 ? l[k - 1] : ' ', after = k + 1 < l.size() ? l[k + 1] : ' ';
                if (after == '=' || std::string_view("=!<>+-*/%&|^").find(before) != std::string_view::npos) continue;
                eq = k;
                break;
            }
        }
        if (eq == std::string::npos || depth != 0) continue;
        const std::string rhs(text::trim(l.substr(eq + 1, end - eq - 1)));
        if (rhs.empty()) continue;
        l = l.substr(0, eq + 1) + " (" + type + ")(" + rhs + ");";
        touched.insert(line);
    }
    if (touched.empty()) return std::nullopt;
    return text::join(lines, "\n");
}

std::string clang_errors_as_cl(std::string_view log) {
    static const Regex an_error(R"(^([^\r\n(]+)\((\d+)(?:,\d+)?\)\s*:\s*(?:fatal )?error: ([^\r\n]*)$)");
    static const Regex conversion(
        R"(^(?:.*\b(assigning to|initializing|returning)|cannot initialize (return object|a variable|a member subobject) of type|assigning to) .*$)");
    // the two types: the one wanted, then the one given (`(aka '...')` after either says what it stands for)
    static const Regex wanted_first(R"(^.*?(?:assigning to|object of type|variable of type) '([^']*)'(?: \(aka '[^']*'\))?.*? (?:from|with an? [lrx]value of)(?: incompatible)?(?: type)? '([^']*)'.*$)");
    static const Regex given_first(R"(^.*?returning '([^']*)'(?: \(aka '[^']*'\))?.*? result type '([^']*)'.*$)");
    std::vector<std::string> out;
    for (const std::string_view l : text::split(log, '\n')) {
        const std::string line(text::trim(l));
        const auto e = an_error.match(line);
        if (!e) {
            out.push_back(line);
            continue;
        }
        const std::string what(e->group(3));
        std::string said = "clang: " + what;
        if (conversion.match(what)) {
            const char* op = what.find("return") != std::string::npos ? "return" : what.find("a variable") != std::string::npos ? "initializing" : "=";
            if (const auto w = wanted_first.match(what)) said = std::format("C2440: '{}': cannot convert from '{}' to '{}'", op, w->group(2), w->group(1));
            else if (const auto g = given_first.match(what)) said = std::format("C2440: '{}': cannot convert from '{}' to '{}'", op, g->group(1), g->group(2));
        }
        out.push_back(std::format("{}({}) : error {}", e->group(1), e->group(2), said));
    }
    return text::join(out, "\n");
}

std::string cpp_as_c(std::string_view text) {
    std::vector<std::string> kept;
    for (const std::string_view l : text::split(text, '\n'))
        if (!l.starts_with("#pragma comment(linker, \"/ALTERNATENAME:")) kept.emplace_back(l);
    return text::replace_all(text::join(kept, "\n"), "(*)(...))", "(*)())");
}

std::string plain_symbol(std::string_view symbol) {
    const std::string_view before_at = symbol.substr(0, symbol.find('@'));
    return std::string(text::trim(before_at, "_"));
}

std::vector<std::string> adjust_flags(std::span<const std::string> cflags, std::string_view text) {
    std::vector<std::string> out(cflags.begin(), cflags.end());
    const auto has = [&](std::string_view flag) { return std::find(out.begin(), out.end(), flag) != out.end(); };
    if (contains(text, "__export ") && !has("-zW")) out.push_back("-zW");   // (the Windows prologue, which the loader rewrites for an export)
    if ((contains(text, "codebreaker_entry_sp(") || contains(text, "codebreaker_stack(") || contains(text, "(codebreaker_service __far *)")) && !has("-of+"))
        out.push_back("-of+");                                              // (it reads the frame: BP+2 is where SP stood on entry)
    return out;
}

// ---- objects --------------------------------------------------------------------------------------------------------

std::optional<Bytes> omf_here(ByteView object, const stdfs::path& folder, bool in_memory) {
    if (env::get("TZ")) return std::nullopt;   // (its dates are then of that zone: the tool says)
    const auto parsed = omf_records(object);
    if (!parsed || parsed->empty() || parsed->front().kind != kOmfTheadr || parsed->front().body.empty()) return std::nullopt;
    const std::vector<OmfRecord>& recs = *parsed;
    const Bytes& first = recs.front().body;
    const std::size_t name_length = first[0];
    if (1 + name_length > first.size()) return std::nullopt;
    const Bytes name(first.begin() + 1, first.begin() + 1 + static_cast<std::ptrdiff_t>(name_length));
    const auto cut_at = std::find(name.rbegin(), name.rend(), static_cast<std::uint8_t>('\\'));
    if (cut_at == name.rend()) return std::nullopt;
    const std::size_t cut = static_cast<std::size_t>(name.rend() - cut_at) - 1;
    const Bytes was(name.begin(), name.begin() + static_cast<std::ptrdiff_t>(cut));
    const Bytes now = text::to_latin1(folder_text(folder));
    Bytes was_slash = was;
    was_slash.push_back('\\');
    Bytes out;
    for (const OmfRecord& r : recs) {
        Bytes body = r.body;
        // A zero check byte means "no checksum" only when the record does not already add up to zero: a real checksum can be zero too.
        std::uint8_t had = static_cast<std::uint8_t>(r.kind + ((r.body.size() + 1) & 0xFF) + (((r.body.size() + 1) >> 8) & 0xFF));
        for (std::uint8_t b : r.body) had = static_cast<std::uint8_t>(had + b);
        const bool unchecked = r.check == 0 && had != 0;
        if (r.kind == kOmfTheadr) {
            if (now.size() + name.size() - cut > 255) return std::nullopt;
            body.assign(1, static_cast<std::uint8_t>(now.size() + name.size() - cut));
            body.insert(body.end(), now.begin(), now.end());
            body.insert(body.end(), name.begin() + static_cast<std::ptrdiff_t>(cut), name.end());
        } else if (r.kind == kOmfComent && body.size() > 7 && body[1] == kComentDependency) {
            const std::size_t dep_length = body[6];
            if (7 + dep_length > body.size()) return std::nullopt;
            Bytes dep(body.begin() + 7, body.begin() + 7 + static_cast<std::ptrdiff_t>(dep_length));
            if (starts_with_bytes(dep, was_slash)) {
                Bytes moved = now;
                moved.insert(moved.end(), dep.begin() + static_cast<std::ptrdiff_t>(was.size()), dep.end());
                if (moved.size() > 255) return std::nullopt;
                const stdfs::path there = fs::from_text(fs::dos_name(text::from_latin1(moved)));
                std::error_code ec;
                const bool on_disk = stdfs::is_regular_file(there, ec);
                if (!on_disk && !in_memory) return std::nullopt;
                const auto stamp = on_disk ? dos_stamp(there) : dos_time(std::chrono::system_clock::now());
                if (!stamp) return std::nullopt;
                Bytes rebuilt(body.begin(), body.begin() + 2);
                rebuilt.push_back(static_cast<std::uint8_t>(stamp->first & 0xFF));
                rebuilt.push_back(static_cast<std::uint8_t>(stamp->first >> 8));
                rebuilt.push_back(static_cast<std::uint8_t>(stamp->second & 0xFF));
                rebuilt.push_back(static_cast<std::uint8_t>(stamp->second >> 8));
                rebuilt.push_back(static_cast<std::uint8_t>(moved.size()));
                rebuilt.insert(rebuilt.end(), moved.begin(), moved.end());
                rebuilt.insert(rebuilt.end(), body.begin() + 7 + static_cast<std::ptrdiff_t>(dep_length), body.end());
                body = std::move(rebuilt);
            }
        }
        Bytes record;
        record.push_back(r.kind);
        const std::size_t size = body.size() + 1;
        record.push_back(static_cast<std::uint8_t>(size & 0xFF));
        record.push_back(static_cast<std::uint8_t>((size >> 8) & 0xFF));
        record.insert(record.end(), body.begin(), body.end());
        std::uint8_t sum = 0;
        for (std::uint8_t b : record) sum = static_cast<std::uint8_t>(sum + b);
        out.insert(out.end(), record.begin(), record.end());
        out.push_back(unchecked ? std::uint8_t{0} : static_cast<std::uint8_t>(0u - sum));
    }
    return out;
}

Bytes message_kept(std::string_view message, const stdfs::path& folder) {
    return to_bytes(text::replace_all(message, folder_text(folder), kMarkedFolder));
}

std::string message_here(ByteView kept, const stdfs::path& folder) {
    return text::replace_all(text::sanitize_utf8(as_text(kept)), kMarkedFolder, folder_text(folder));
}

namespace {

// The names an OMF record holds, with those of `labels` replaced: an external's or a public's symbol, decoration kept (`_name@8`).
// A record of another kind, or one that does not read as its kind says, is taken as it is.
void hash_omf_record(crypto::Hasher& h, std::uint8_t kind, ByteView body, const Labels& labels) {
    constexpr std::uint8_t kExtdef = 0x8C, kPubdef = 0x90, kPubdef32 = 0x91;
    const bool external = kind == kExtdef, is_public = kind == kPubdef || kind == kPubdef32;
    const auto add = [&](ByteView what) {   // (the kind and the length first: two records never read as one)
        const std::string head = std::format("{:x}:{}:", kind, what.size());
        h.update(ByteView(reinterpret_cast<const std::uint8_t*>(head.data()), head.size()));
        h.update(what);
    };
    if (labels.empty() || (!external && !is_public)) {
        add(body);
        return;
    }
    std::vector<std::uint8_t> out;
    std::size_t at = 0;
    const auto copy = [&](std::size_t n) {
        if (at + n > body.size()) return false;
        out.insert(out.end(), body.begin() + static_cast<std::ptrdiff_t>(at), body.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
        return true;
    };
    const auto index = [&] { return at < body.size() && copy((body[at] & 0x80) != 0 ? 2 : 1); };   // (an OMF index: one byte, or two)
    bool reads = true;
    if (is_public) {
        const std::size_t base = at;
        reads = index() && index();
        if (reads && body[base] == 0 && at == base + 2 && body[base + 1] == 0) reads = copy(2);   // (no segment: a frame number)
    }
    while (reads && at < body.size()) {
        const std::size_t length = body[at];
        if (at + 1 + length > body.size()) {
            reads = false;
            break;
        }
        const std::string symbol(reinterpret_cast<const char*>(body.data()) + at + 1, length);
        const std::string plain = plain_symbol(symbol);
        const auto label = labels.find(plain);
        std::string said = symbol;
        if (label != labels.end() && !plain.empty()) said.replace(said.find(plain), plain.size(), "{" + label->second + "}");
        out.insert(out.end(), said.begin(), said.end());
        out.push_back(0);
        at += 1 + length;
        reads = (!is_public || copy(kind == kPubdef32 ? 4 : 2)) && index();
    }
    add(reads ? ByteView(out.data(), out.size()) : body);
}

}  // namespace

std::optional<std::string> object_digest(const stdfs::path& object, const Labels& labels) {
    try {
        return object_digest(ByteView(fs::read_file(object)), labels);
    } catch (const IoError&) {
        return std::nullopt;   // no such file: no digest
    }
}

std::string object_digest(ByteView data, const Labels& labels) {
    crypto::Hasher h(crypto::Hasher::Algorithm::Sha1);
    if (!data.empty() && data[0] == kOmfTheadr) {   // OMF: records; skip the header and comments
        std::size_t p = 0;
        while (p + 3 <= data.size()) {
            const std::uint8_t kind = data[p];
            const std::size_t size = data[p + 1] | (static_cast<std::size_t>(data[p + 2]) << 8);
            if (kind != kOmfTheadr && kind != kOmfComent && kind != kOmfModend && kind != kOmfModend32) {
                const std::size_t end = std::min(data.size(), p + 3 + size - (size > 0 ? 1 : 0));   // (without the record's checksum)
                hash_omf_record(h, kind, ByteView(data.data() + p + 3, end > p + 3 ? end - p - 3 : 0), labels);
            }
            p += 3 + size;
        }
    } else {   // COFF: all but the time it was made
        h.update(ByteView(data.data(), std::min<std::size_t>(4, data.size())));
        if (data.size() > 8) h.update(ByteView(data.data() + 8, data.size() - 8));
    }
    const auto digest = h.finish();
    return crypto::to_hex(ByteView(digest.data(), digest.size()));
}

// ---- running the compilers ------------------------------------------------------------------------------------------

CompileOutcome run_compile(const Compiler& cc, std::span<const std::string> cflags, const stdfs::path& outdir,
                           std::string_view stem, std::string_view text, milliseconds timeout) {
    const std::string source = std::string(stem) + ".c";
    write_source(outdir / source, std::string(kHeaderInclude) + std::string(text) + "\n");
    remove_quietly(outdir / (std::string(stem) + ".obj"));
    remove_quietly(outdir / (std::string(stem) + ".err"));
    std::vector<std::string> args(cflags.begin(), cflags.end());
    args.push_back(source);
    std::error_code ec;
    if (own_front::takes(cc.exe)) {
        const ToolOutcome r = own_front::compile(cc.exe, args, outdir, cc.env);
        if (r.exit_code == 0 && stdfs::is_regular_file(outdir / (std::string(stem) + ".obj"), ec)) return {"", true};
        const Complaint c = complaint_own(text::sanitize_utf8(r.out), source, text);
        return {c.why, c.with_line};
    }
    const process::ProcessResult r = run_tool(cc.exe, args, outdir, cc.env, timeout);
    if (r.exit_code == 0 && !r.timed_out && stdfs::is_regular_file(outdir / (std::string(stem) + ".obj"), ec)) return {"", true};
    std::string log = log_of(r);
    try {
        log += fs::read_text(outdir / (std::string(stem) + ".err"));
    } catch (const IoError&) {
        // no listing file: the log is what was on the console
    }
    if (r.timed_out) return {"the compiler ran past its time limit and was stopped", false};
    const Complaint c = complaint_wcc(log, text);
    return {c.why, c.with_line};
}

std::vector<std::string> run_never_set(const Compiler& cc, std::span<const std::string> cflags, const stdfs::path& outdir,
                                       std::string_view stem, std::string_view text) {
    static const Regex never_set(R"(W200: '(\w+)' has been referenced but never assigned a value)");
    const std::string name = std::string(stem) + "_w.c";
    write_source(outdir / name, std::string(kHeaderInclude) + std::string(text) + "\n");
    if (own_front::takes(cc.exe)) {
        std::vector<std::string> names = own_front::never_set(cc.exe, cflags, name, outdir, cc.env);
        remove_quietly(outdir / name);
        return names;
    }
    std::vector<std::string> args;
    for (const std::string& f : cflags)
        if (!f.starts_with("-w")) args.push_back(f);
    args.push_back("-w2");
    args.push_back("-zs");
    args.push_back(name);
    const process::ProcessResult r = run_tool(cc.exe, args, outdir, cc.env, std::chrono::minutes(10));
    remove_quietly(outdir / name);
    std::set<std::string> found;   // (sorted, once each)
    const std::string log = log_of(r);
    never_set.for_each_match(log, [&](const RegexMatch& m) {
        found.emplace(m.group(1));
        return true;
    });
    return {found.begin(), found.end()};
}

// ---- the builder ----------------------------------------------------------------------------------------------------

struct FunctionBuilder::Impl {
    BuilderOptions options;

    mutable std::mutex headers_mutex;
    std::map<stdfs::path, std::string> headers;   // build folder -> the key of the header in it

    std::mutex tool_mutex;
    std::map<std::string, std::string> tool_inputs;   // by compiler, INCLUDE and option variable

    mutable std::mutex served_mutex;
    std::map<std::string, ServedObject> served_objects;
    std::map<std::string, std::vector<std::string>> served_never_sets;
    int serve_depth = 0;
    ServedCounts counts;


    std::mutex links_mutex;
    std::map<stdfs::path, std::string> link_logs;   // what the linker said last, by folder

    // The folders kept in memory (keep_in_memory). A compile holds its folder's own lock only to look a file up or put one in.
    struct MemoryFolder {
        x86cc::Target target;
        mutable std::mutex mutex;
        std::shared_ptr<const std::string> header;                        // m.h, as write_header gave it
        std::map<std::string, std::shared_ptr<const Bytes>> objects;      // by file name (f0001.obj)

        std::shared_ptr<const Bytes> find(const std::string& name) const {
            std::lock_guard lock(mutex);
            const auto it = objects.find(name);
            return it == objects.end() ? nullptr : it->second;
        }
        void put(const std::string& name, Bytes bytes) {
            auto kept = std::make_shared<const Bytes>(std::move(bytes));
            std::lock_guard lock(mutex);
            objects.insert_or_assign(name, std::move(kept));
        }
        // One run of the compiler on `source`, its text `text`.
        x86cc::Run run(const std::string& source, const std::string& text, const std::vector<std::string>& args, const stdfs::path& folder, const Env& env,
                       std::optional<Bytes>* object) const {
            std::shared_ptr<const std::string> h;
            {
                std::lock_guard lock(mutex);
                h = header;
            }
            MemoryFiles files;
            files.given.emplace_back(source, as_bytes(text));
            if (h) files.given.emplace_back("m.h", as_bytes(*h));
            files.keep_object = object != nullptr;
            x86cc::Run r = x86cc::compile(target, args, folder, env, nullptr, &files);
            if (object != nullptr) *object = std::move(files.object);
            return r;
        }
    };
    mutable std::mutex folders_mutex;
    std::map<stdfs::path, std::shared_ptr<MemoryFolder>> folders;
    std::shared_ptr<MemoryFolder> memory(const stdfs::path& folder) const {
        std::lock_guard lock(folders_mutex);
        if (folders.empty()) return nullptr;
        const auto it = folders.find(folder.lexically_normal());
        return it == folders.end() ? nullptr : it->second;
    }

    mutable std::mutex made_mutex;
    std::map<stdfs::path, MadeObject> made;   // how each object was made last, by its path

    int jobs_for(std::optional<int> jobs) const { return jobs && *jobs > 0 ? *jobs : parallel::workers(options.workers); }

    // Link: <outdir>/m.dll from the lines of m.lnk. Returns the DLL's path, or nullopt and the reason.
    std::pair<std::optional<stdfs::path>, std::string> link(FunctionBuilder& builder, const stdfs::path& wlink, const Env& env, const stdfs::path& outdir,
                                                            const std::vector<std::string>& lines) {
        write_source(outdir / "m.lnk", text::join(lines, "\n") + "\n");
        remove_quietly(outdir / "m.dll");
        remove_quietly(outdir / "m.map");
        const std::vector<std::string> args = {"@m.lnk"};
        const process::ProcessResult r = builder.run_linker(wlink, args, outdir, env, kLinkTimeout);
        const std::string log = log_of(r);
        {
            std::lock_guard lock(links_mutex);
            link_logs[outdir] = log;
        }
        std::error_code ec;
        if (!r.timed_out && stdfs::is_regular_file(outdir / "m.dll", ec)) return {outdir / "m.dll", ""};
        if (r.timed_out) return {std::nullopt, "the linker ran past its time limit and was stopped"};
        for (std::string_view line : text::lines(text::trim(log)))
            if (contains(line, "Error!")) return {std::nullopt, head_of(text::trim(line), kMaxLinkReason)};   // not the warnings around them
        std::string why = tail_of(text::trim(log), kMaxLinkLogTail);
        return {std::nullopt, why.empty() ? "the linker produced nothing" : why};
    }

    std::string last_link_log(const stdfs::path& outdir) {
        std::lock_guard lock(links_mutex);
        const auto it = link_logs.find(outdir);
        return it == link_logs.end() ? std::string() : it->second;
    }

    std::map<std::string, std::string> note_objects(const stdfs::path& outdir, const std::map<std::string, std::string>& stems, const Reasons& dropped,
                                                    const Labels& labels = {}, const std::vector<std::string>& gone = {}) const {
        const std::shared_ptr<MemoryFolder> in_memory = memory(outdir);
        std::map<std::string, std::string> out;
        for (const auto& [name, stem] : stems) {
            const auto kept = in_memory ? in_memory->find(stem + ".obj") : nullptr;
            const auto digest = kept ? std::optional(object_digest(ByteView(*kept), labels)) : object_digest(outdir / (stem + ".obj"), labels);
            out[name] = (dropped.contains(name) ? "stand-in:" : "") + digest.value_or("none");
        }
        for (const std::string& name : gone) out[name] = "the original's";
        return out;
    }
};

FunctionBuilder::FunctionBuilder(BuilderOptions options) : impl_(std::make_unique<Impl>()) { impl_->options = options; }

FunctionBuilder::~FunctionBuilder() = default;

std::string FunctionBuilder::header_digest(std::string_view header_text) { return KeyBuilder().add(header_text).finish(); }

void FunctionBuilder::write_header(const stdfs::path& outdir, std::string_view header_text) {
    fs::make_dirs(outdir);
    write_source(outdir / "m.h", header_text);
    set_header_key(outdir, header_digest(header_text));
    if (const auto in_memory = impl_->memory(outdir)) {
        std::lock_guard lock(in_memory->mutex);
        in_memory->header = std::make_shared<const std::string>(header_text);
    }
}

bool FunctionBuilder::keep_in_memory(const Compiler& cc, const stdfs::path& folder) {
    const auto asked = [](const char* variable) { return !env::get(variable).value_or("").empty(); };
    const std::string name = text::lower(fs::to_text(cc.exe.filename()));
    const bool i86 = name == "wcc" || name == "wcc.exe", i386 = name == "wcc386" || name == "wcc386.exe";
    release_memory(folder);
    if ((!i86 && !i386) || own_front::takes(cc.exe) || !x86cc::available() || !period_link::available() || env::get("CB_WCC").value_or("") == "exe" || env::get("CB_WLINK").value_or("") == "exe" ||
        asked("CB_WCC_CAPTURE") || asked("CB_WLINK_CAPTURE") || env::flag("CB_BUILD_FILES"))
        return false;
    // (a file left by a build that wrote them would be taken for this one's)
    static const Regex written(R"((f\d+(_w)?|data|names|entry|absent\d*)\.(c|obj|err))");
    std::vector<stdfs::path> stale;
    std::error_code ec;
    for (stdfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (written.full_match(fs::to_text(it->path().filename()))) stale.push_back(it->path());
    for (const stdfs::path& p : stale) remove_quietly(p);
    auto kept = std::make_shared<Impl::MemoryFolder>();
    kept->target = i86 ? x86cc::Target::i86 : x86cc::Target::i386;
    std::lock_guard lock(impl_->folders_mutex);
    impl_->folders.insert_or_assign(folder.lexically_normal(), std::move(kept));
    return true;
}

void FunctionBuilder::release_memory(const stdfs::path& folder) {
    std::lock_guard lock(impl_->folders_mutex);
    impl_->folders.erase(folder.lexically_normal());
}

Bytes FunctionBuilder::object(const stdfs::path& object) const {
    if (const auto in_memory = impl_->memory(object.parent_path()))
        if (const auto kept = in_memory->find(fs::to_text(object.filename()))) return *kept;
    return fs::read_file(object);
}

process::ProcessResult FunctionBuilder::run_linker(const stdfs::path& linker, std::span<const std::string> args, const stdfs::path& folder, const Env& env,
                                                   milliseconds timeout) {
    const auto in_memory = impl_->memory(folder);
    if (!in_memory) return run_tool(linker, args, folder, env, timeout);
    std::map<std::string, std::shared_ptr<const Bytes>> objects;   // (held for the run)
    {
        std::lock_guard lock(in_memory->mutex);
        objects = in_memory->objects;
    }
    MemoryFiles files;
    for (const auto& [name, bytes] : objects) files.given.emplace_back(name, ByteView(*bytes));
    const period_link::Run r = period_link::link(std::vector<std::string>(args.begin(), args.end()), folder, env, &files);
    process::ProcessResult out;
    out.exit_code = static_cast<std::uint32_t>(r.exit_code);
    out.out.assign(r.out.begin(), r.out.end());
    out.err.assign(r.err.begin(), r.err.end());
    return out;
}

void FunctionBuilder::write_sources(const stdfs::path& folder) const {
    const stdfs::path where = folder.lexically_normal();
    std::vector<std::pair<stdfs::path, std::string>> sources;
    {
        std::lock_guard lock(impl_->made_mutex);
        for (const auto& [object, made] : impl_->made)
            if (object.parent_path() == where && made.source.ends_with(".c")) sources.emplace_back(where / made.source, made.text);
    }
    for (const auto& [path, text] : sources) write_source(path, text);
}

void FunctionBuilder::set_header_key(const stdfs::path& outdir, std::string key) {
    std::lock_guard lock(impl_->headers_mutex);
    impl_->headers[outdir] = std::move(key);
}

std::optional<std::string> FunctionBuilder::header_key(const stdfs::path& outdir) const {
    std::lock_guard lock(impl_->headers_mutex);
    const auto it = impl_->headers.find(outdir);
    if (it == impl_->headers.end()) return std::nullopt;
    return it->second;
}

std::string FunctionBuilder::tool_inputs(const Compiler& cc, std::string_view options_variable) {
    const std::string variable(options_variable);
    const std::string include = own_front::takes(cc.exe) ? own_front::include_folders(cc.env) : get_or(cc.env, "INCLUDE");
    const std::string options = get_or(cc.env, variable.c_str());
    const std::string memo_key = fs::to_text(cc.exe) + '\x01' + include + '\x01' + options + '\x01' + variable;
    std::lock_guard lock(impl_->tool_mutex);   // (held while it is worked out: the hashing runs once, and not in two threads at a time)
    if (const auto it = impl_->tool_inputs.find(memo_key); it != impl_->tool_inputs.end()) return it->second;
    crypto::Hasher h(crypto::Hasher::Algorithm::Sha256);
    const auto add_file = [&h](const stdfs::path& p) {
        try {
            const fs::MappedFile file(p);
            h.update(file.view());
        } catch (const IoError&) {
            h.update(as_bytes("(unreadable)"));
        }
    };
    // (where process::run gives wcc / wcc386 to a compiler built into this program, what that is made of: an edit to it makes every
    // object again, as a new wcc.exe would)
    if (!own_front::takes(cc.exe)) {
        h.update(as_bytes("exe"));
        add_file(cc.exe);
    }
    h.update(as_bytes(built_in_compiler(cc.exe)));
    for (std::string_view folder_text_part : text::split(include, ';')) {
        if (folder_text_part.empty()) continue;
        const stdfs::path folder = fs::from_text(folder_text_part);
        std::error_code ec;
        if (!stdfs::is_directory(folder, ec)) continue;
        std::vector<stdfs::path> files;
        for (stdfs::recursive_directory_iterator it(folder, stdfs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            std::error_code entry_ec;
            if (it->is_regular_file(entry_ec)) files.push_back(it->path());
        }
        std::sort(files.begin(), files.end());
        for (const stdfs::path& f : files) {   // every file of the INCLUDE folders, by its bytes
            h.update(as_bytes(fs::to_text(stdfs::relative(f, folder, ec))));
            add_file(f);
        }
    }
    h.update(as_bytes(variable));
    h.update(as_bytes(options));
    const auto digest = h.finish();
    std::string key = crypto::to_hex(ByteView(digest.data(), digest.size()));
    impl_->tool_inputs.emplace(memo_key, key);
    return key;
}

CompileOutcome FunctionBuilder::compile_kept(const Compiler& cc, std::span<const std::string> cflags, const stdfs::path& outdir,
                                             std::string_view stem, std::string_view text, const std::optional<std::string>& header) {
    BuildCache* cache = impl_->options.cache;
    std::optional<std::string> key;
    const bool is_own = own_front::takes(cc.exe);
    if (cache && header && !header->empty())
        key = KeyBuilder().add(is_own ? "own-object" : "wcc-object").add(tool_inputs(cc, "WCC")).add(cflags).add(*header).add(stem).add(text).finish();
    const stdfs::path object = outdir / (std::string(stem) + ".obj");
    const std::string object_name = std::string(stem) + ".obj";
    const std::shared_ptr<Impl::MemoryFolder> in_memory = impl_->memory(outdir);
    if (key) {
        if (const auto had = cache->get("objects", *key)) {
            if (!in_memory) write_source(outdir / (std::string(stem) + ".c"), std::string(kHeaderInclude) + std::string(text) + "\n");
            if (had->size() >= 2 && (*had)[0] == 'E' && (*had)[1] == 'R')
                return {message_here(ByteView(had->data() + 2, had->size() - 2), outdir), true};
            if (had->size() >= 2) {
                // (as wcc writes it here, now; the own compiler's names no folder and no time)
                const ByteView kept(had->data() + 2, had->size() - 2);
                if (auto here = is_own ? std::optional(Bytes(kept.begin(), kept.end())) : omf_here(kept, outdir, in_memory != nullptr)) {
                    if (in_memory) in_memory->put(object_name, std::move(*here));
                    else fs::write_file(object, *here);
                    return {"", true};
                }
            }
        }
    }
    CompileOutcome outcome;
    if (in_memory) {
        const std::string source = std::string(stem) + ".c";
        std::vector<std::string> args(cflags.begin(), cflags.end());
        args.push_back(source);
        std::optional<Bytes> made;
        const x86cc::Run r = in_memory->run(source, std::string(kHeaderInclude) + std::string(text) + "\n", args, outdir, cc.env, &made);
        if (r.exit_code == 0 && made) {
            in_memory->put(object_name, std::move(*made));
        } else {
            std::string log = text::sanitize_utf8(r.out) + text::sanitize_utf8(r.err);
            const stdfs::path listing = outdir / (std::string(stem) + ".err");   // (the compiler writes it itself)
            try {
                log += fs::read_text(listing);
            } catch (const IoError&) {
                // no listing file: the log is what was on the console
            }
            const Complaint c = complaint_wcc(log, text);
            outcome = {c.why, c.with_line};
        }
    } else {
        outcome = run_compile(cc, cflags, outdir, stem, text);
    }
    if (outcome.why.empty()) {
        if (key) {
            Bytes value = {'O', 'K'};
            const Bytes made = this->object(object);
            value.insert(value.end(), made.begin(), made.end());
            cache->put("objects", *key, value);
        }
    } else if (key && outcome.keepable) {   // a rejection is kept; a compiler that fell over is not
        Bytes value = {'E', 'R'};
        const Bytes message = message_kept(outcome.why, outdir);
        value.insert(value.end(), message.begin(), message.end());
        cache->put("objects", *key, value);
    }
    return outcome;
}

std::string FunctionBuilder::served_key(std::string_view header_key, std::span<const std::string> cflags, std::string_view text) {
    std::string key(header_key);
    key += '\x1f';
    key += text::join(cflags, "\x1e");
    key += '\x1f';
    key += text;
    return key;
}

void FunctionBuilder::serve(const std::map<std::string, ServedObject>& objects,
                            const std::map<std::string, std::vector<std::string>>& never_sets) {
    std::lock_guard lock(impl_->served_mutex);
    for (const auto& [key, object] : objects) impl_->served_objects[key] = object;
    for (const auto& [key, names] : never_sets) impl_->served_never_sets[key] = names;
    ++impl_->serve_depth;
}

void FunctionBuilder::unserve() {
    std::lock_guard lock(impl_->served_mutex);
    if (--impl_->serve_depth <= 0) {
        impl_->serve_depth = 0;
        impl_->served_objects.clear();
        impl_->served_never_sets.clear();
    }
}

ServedCounts FunctionBuilder::served_counts() const {
    std::lock_guard lock(impl_->served_mutex);
    return impl_->counts;
}

std::string FunctionBuilder::compile(const Compiler& cc, std::span<const std::string> cflags, const stdfs::path& outdir,
                                     std::string_view stem, std::string_view text) {
    const std::optional<std::string> header = header_key(outdir);
    {
        std::lock_guard lock(impl_->served_mutex);
        if (impl_->serve_depth > 0) {
            if (header) {
                const auto it = impl_->served_objects.find(served_key(*header, cflags, text));
                if (it != impl_->served_objects.end() && !cc.period16) {
                    ++impl_->counts.served;
                    if (!it->second.error.empty()) return it->second.error;
                    if (const auto in_memory = impl_->memory(outdir)) {
                        in_memory->put(std::string(stem) + ".obj", it->second.object);
                    } else {
                        write_source(outdir / (std::string(stem) + ".c"), std::string(kHeaderInclude) + std::string(text) + "\n");
                        fs::write_file(outdir / (std::string(stem) + ".obj"), it->second.object);
                    }
                    note_compiled(cc, adjust_flags(cflags, text), outdir, stem, text);
                    return "";
                }
            }
            ++impl_->counts.compiled;
        }
    }
    const std::string spelled = cc.period16 ? decompile::period16::text(text) : std::string(text);
    const std::vector<std::string> flags = adjust_flags(cflags, spelled);
    std::string why = compile_kept(cc, flags, outdir, stem, spelled, header).why;
    if (why.empty()) note_compiled(cc, flags, outdir, stem, spelled);
    return why;
}

void FunctionBuilder::note_compiled(const Compiler& cc, std::span<const std::string> flags, const stdfs::path& outdir, std::string_view stem,
                                    std::string_view text) {
    note_made(outdir / (std::string(stem) + ".obj"), {fs::to_text(cc.exe.stem()), std::vector<std::string>(flags.begin(), flags.end()),
                                                     std::string(stem) + ".c", std::string(kHeaderInclude) + std::string(text) + "\n", outdir, own_front::takes(cc.exe)});
}

void FunctionBuilder::note_made(const stdfs::path& object, MadeObject made) {
    std::lock_guard lock(impl_->made_mutex);
    impl_->made.insert_or_assign(object.lexically_normal(), std::move(made));
}

std::optional<MadeObject> FunctionBuilder::made(const stdfs::path& object) const {
    std::lock_guard lock(impl_->made_mutex);
    const auto it = impl_->made.find(object.lexically_normal());
    return it == impl_->made.end() ? std::nullopt : std::optional<MadeObject>(it->second);
}

std::vector<std::string> FunctionBuilder::never_set_kept(const Compiler& cc, std::span<const std::string> cflags,
                                                         const stdfs::path& outdir, std::string_view stem, std::string_view text,
                                                         const std::optional<std::string>& header) {
    BuildCache* cache = impl_->options.cache;
    std::vector<std::string> flags;
    for (const std::string& f : cflags)
        if (!f.starts_with("-w")) flags.push_back(f);
    flags.push_back("-w2");
    flags.push_back("-zs");
    std::optional<std::string> key;
    if (cache && header && !header->empty())
        key = KeyBuilder().add(own_front::takes(cc.exe) ? "own-never-set" : "wcc-never-set").add(tool_inputs(cc, "WCC")).add(std::span<const std::string>(flags)).add(*header).add(text).finish();
    if (key) {
        if (const auto had = cache->get("never_set", *key)) {   // (the names come out of its warnings: the stem is not in them)
            std::vector<std::string> names;
            for (std::string_view name : text::split(as_text(*had), ','))
                if (!name.empty()) names.emplace_back(name);
            return names;
        }
    }
    std::vector<std::string> found = run_never_set(cc, cflags, outdir, stem, text);
    if (key) cache->put("never_set", *key, to_bytes(text::join(found, ",")));
    return found;
}

std::vector<std::string> FunctionBuilder::never_set(const Compiler& cc, std::span<const std::string> cflags, const stdfs::path& outdir,
                                                    std::string_view stem, std::string_view engine_text) {
    const std::string spelled = cc.period16 ? decompile::period16::text(engine_text) : std::string();
    const std::string_view text = cc.period16 ? std::string_view(spelled) : engine_text;
    const std::optional<std::string> header = header_key(outdir);
    if (header) {
        std::lock_guard lock(impl_->served_mutex);
        if (impl_->serve_depth > 0) {
            const auto it = impl_->served_never_sets.find(served_key(*header, cflags, text));
            if (it != impl_->served_never_sets.end()) return it->second;
        }
    }
    return never_set_kept(cc, cflags, outdir, stem, text, header);
}

// ---- every function -------------------------------------------------------------------------------------------------

Compiled FunctionBuilder::compile_all(const Compiler& cc, std::span<const std::string> cflags, std::string_view header,
                                      const Texts& texts, std::span<const std::string> order, const stdfs::path& outdir,
                                      std::optional<int> jobs, const ExtraFlags& more) {
    const Group group{std::vector<std::string>(cflags.begin(), cflags.end()), std::vector<std::string>(order.begin(), order.end()), outdir};
    return compile_groups(cc, header, texts, std::span<const Group>(&group, 1), jobs, more).front();
}

std::vector<Compiled> FunctionBuilder::compile_groups(const Compiler& cc, std::string_view header, const Texts& texts,
                                                      std::span<const Group> groups, std::optional<int> jobs, const ExtraFlags& more) {
    struct Item {
        const Group* group;
        std::string stem;
        const std::string* name;
    };
    std::vector<Item> work;
    std::vector<std::map<std::string, std::string>> group_stems(groups.size());
    for (std::size_t g = 0; g < groups.size(); ++g) {
        write_header(groups[g].outdir, header);
        for (std::size_t i = 0; i < groups[g].order.size(); ++i) {
            group_stems[g][groups[g].order[i]] = stem_name(i);
            work.push_back({&groups[g], stem_name(i), &groups[g].order[i]});
        }
    }
    // (the largest first: a long function started last would be the one the rest wait for)
    std::vector<std::size_t> run_order(work.size());
    for (std::size_t i = 0; i < run_order.size(); ++i) run_order[i] = i;
    std::stable_sort(run_order.begin(), run_order.end(),
                     [&](std::size_t a, std::size_t b) { return texts.at(*work[a].name).size() > texts.at(*work[b].name).size(); });
    std::vector<std::string> errors(work.size());
    {
        parallel::ThreadPool pool(static_cast<std::size_t>(impl_->jobs_for(jobs)));
        parallel::parallel_for(pool, run_order.size(), [&](std::size_t j) {
            const Item& w = work[run_order[j]];
            const std::vector<std::string> flags = flags_for(w.group->cflags, more, *w.name);
            errors[run_order[j]] = compile(cc, flags, w.group->outdir, w.stem, texts.at(*w.name));
        });
    }
    std::vector<Compiled> out;
    std::size_t k = 0;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        Compiled c;
        c.stems = std::move(group_stems[g]);
        for (std::size_t i = 0; i < groups[g].order.size(); ++i)
            if (!errors[k + i].empty()) c.dropped.insert_or_assign(groups[g].order[i], errors[k + i]);
        k += groups[g].order.size();
        for (const auto& [name, why] : c.dropped) {   // callers of a rejected function still link
            (void)why;
            const std::vector<std::string> flags = flags_for(groups[g].cflags, more, name);
            if (!compile(cc, flags, groups[g].outdir, c.stems.at(name), stand_in(texts.at(name))).empty())
                c.stems.erase(name);   // not even a stand-in: left unresolved
        }
        out.push_back(std::move(c));
    }
    return out;
}

// ---- building a DLL -------------------------------------------------------------------------------------------------

namespace {

// The numbers of a C array, 32 to a line.
std::string chunked(const Bytes& image) {
    std::string out;
    for (std::size_t i = 0; i < image.size(); i += 32) {
        if (i) out += ",\n";
        for (std::size_t j = i; j < std::min(image.size(), i + 32); ++j) {
            if (j > i) out += ",";
            out += std::to_string(image[j]);
        }
    }
    return out;
}

// Forgets a folder's objects when the build that made them returns.
struct ReleaseMemory {
    FunctionBuilder& builder;
    const stdfs::path& folder;
    ~ReleaseMemory() { builder.release_memory(folder); }
};

void require_tool(const stdfs::path& exe, const char* what) {
    if (!toolchain::watcom::can_start(exe)) throw UsageError(std::string(what) + " is not set up (settings.json: openwatcom)");
}

// The names that a link with `option undefsok` left undefined, by the function's object that uses each: {f0003: {_strlen}}.
std::map<std::string, std::set<std::string>> left_undefined(const std::string& log) {
    static const Regex use(R"(file (f\d+)\.obj\([^\r\n]*\): undefined symbol (\S+))");
    std::map<std::string, std::set<std::string>> out;
    use.for_each_match(log, [&](const RegexMatch& m) {
        out[std::string(m.group(1))].emplace(m.group(2));
        return true;
    });
    return out;
}

// Why a function that uses those names is not judged. The decompiler's own mark says it by itself: its name tells a reader nothing.
std::string links_without(const std::set<std::string>& names) {
    if (std::ranges::any_of(names, [](const std::string& name) { return plain_symbol(name) == "halt_baddata"; })) return "the decompiler could not read part of it";
    return "links without " + text::join(std::vector<std::string>(names.begin(), names.end()), ", ");
}

bool contains_name(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

}  // namespace

Built16 FunctionBuilder::build16(const Tools16& tools, const Build16Input& in) {
    require_tool(tools.wcc.exe, "OpenWatcom's 16-bit compiler");
    require_tool(tools.wlink, "OpenWatcom's linker");
    keep_in_memory(tools.wcc, in.outdir);
    const ReleaseMemory released{*this, in.outdir};   // (nothing reads the objects once this has linked them)
    const Compiler& wcc = tools.wcc;
    const stdfs::path& outdir = in.outdir;
    ExtraFlags more;
    for (const auto& [name, seg] : in.code_segment) more[name] = {"-nt=CODE" + std::to_string(seg)};
    Compiled c = compile_all(wcc, cflags16(), in.header, in.texts, in.order, outdir, in.jobs, more);
    std::map<std::string, std::string>& stems = c.stems;
    Reasons dropped = std::move(c.dropped);
    std::vector<std::string> live;
    for (const std::string& n : in.order)
        if (!dropped.contains(n)) live.push_back(n);
    // One initialised byte, so the DLL has a data segment at all: that segment is where the original's data is put when
    // the DLL is run for judging. (Its name is the one a module's header declares when its C uses the segment's value.)
    std::vector<std::string> data = {"unsigned char codebreaker_data_start[] = {1};"};
    for (const auto& [n, image] : in.segments)   // other segments the code reads from
        data.push_back(std::format("uint1 __based(__segname(\"CODEBREAKER_SEGMENT_{0}\")) codebreaker_segment_{0}[] = {{\n{1}\n}};", n, chunked(image)));
    const std::string data_problem = compile(wcc, cflags16(), outdir, "data", text::join(data, "\n"));
    // (with our own front end every routine our code calls is among ours, and the system is said here: wlink.lnk, which has it, is Open Watcom's)
    const bool is_own = own_front::wanted();
    std::vector<std::string> lines = {is_own ? "format windows dll" : "system windows dll", "name m.dll", "option quiet, map, nodefaultlibs, caseexact, undefsok"};
    lines.push_back(is_own ? "option stack=8k, heapsize=1k" : "libpath " + fs::to_text(tools.lib_dir));
    std::vector<std::pair<int, std::string>> images;   // (first in their segments: at offset 0)
    for (const auto& [seg, image] : in.code_image) {
        const std::string stem = std::format("image{:02}", seg);
        const std::string source = std::format("uint1 __based(__segname(\"_CODE\")) codebreaker_code_image_{}[] = {{\n{}\n}};", seg, chunked(image));
        if (compile(wcc, plus(cflags16(), "-nt=CODE" + std::to_string(seg)), outdir, stem, source).empty())
            images.emplace_back(seg, "file " + stem + ".obj");
    }
    if (!images.empty()) lines.push_back("option packcode=0");   // (each its own segment, not packed after another)
    for (const auto& image : images) lines.push_back(image.second);
    for (const std::string& n : in.order)
        if (stems.contains(n)) lines.push_back("file " + stems.at(n) + ".obj");
    for (const auto& [seg, source] : in.code_data) {   // (beside the functions of its segment)
        const std::string stem = std::format("code{:02}", seg);
        if (compile(wcc, plus(cflags16(), "-nt=CODE" + std::to_string(seg)), outdir, stem, source).empty())
            lines.push_back("file " + stem + ".obj");
    }
    lines.push_back("file data.obj");
    if (with_wincompiler()) {
        std::vector<Bytes> objects;
        for (const std::string& n : in.order)
            if (stems.contains(n)) objects.push_back(object(outdir / (stems.at(n) + ".obj")));
        if (const auto wanted = long_routines_missing(objects); !wanted.empty()) {
            // (by our assembler with our own front end: Microsoft's 16-bit C has no word for a function without an entry)
            const bool assembled = own_front::wanted();
            if (assembled) fs::write_file(outdir / "longs.obj", long_routines_object(wanted, true, "longs_TEXT", "CODE"));
            if (assembled || compile(wcc, cflags16(), outdir, "longs", long_routines_source(wanted, true)).empty()) lines.push_back("file longs.obj");
        }
    }
    if (!is_own) lines.push_back("library clibm.lib");
    // The link lines for the routines the interrupt helpers call, when the module's C takes an interrupt (the helpers
    // are in the header): without them a helper's call went to 0:0.
    if (!in.interrupts.empty() && tools.interrupt_routines) {
        write_source(outdir / "interrupts.asm", tools.interrupt_routines(in.interrupts));
        if (own_front::wanted()) {
            const assembly::Assembled made = assembly::assemble_own(tools.interrupt_routines(in.interrupts), "interrupts.asm");
            if (made.object) {
                fs::write_file(outdir / "interrupts.obj", *made.object);
                lines.push_back("file interrupts.obj");
            }
        } else {
            const std::vector<std::string> args = {"-q", "-fo=interrupts.obj", "interrupts.asm"};
            const process::ProcessResult r = run_tool(tools.wasm, args, outdir, wcc.env, kAssemblerTimeout);
            if (r.exit_code == 0) lines.push_back("file interrupts.obj");
        }
    }
    // a C name compiled as __stdcall with an open argument list is the symbol `_name`
    // (one declared __pascal, called in the SDK's order, is NAME: decompile/calls16)
    for (const auto& [name, import] : in.imports) {
        const bool sdk_order = in.pascal_imports.contains(name);
        lines.push_back(std::format("import {}{} {}.{}", sdk_order ? "" : "_", sdk_order ? text::upper(name) : name, import.module,
                                    import.name.empty() ? std::to_string(import.ordinal) : import.name));
    }
    auto [dll, why] = impl_->link(*this, tools.wlink, wcc.env, outdir, lines);
    // A segment holds 64K. Where the rebuilt functions of one of the original's segments come to more (other compiler; or
    // the decompiler took a table for code and wrote pages of it), the largest are replaced by stand-ins until the rest
    // fit: those few are not built, the others are judged.
    std::map<std::string, std::string> by_stem;
    for (const auto& [name, stem] : stems) by_stem[stem] = name;
    static const Regex apart_rx(R"(file (f[0-9]+)[.]obj.*not in the same segment)");
    static const Regex over_rx(R"(size of segment CODE(\d+) exceeds 64k by (\d+) bytes)");
    for (int attempt = 0; attempt < kMaxLinkRepairs; ++attempt) {
        // ... and a function that reaches near for something that is in another segment (the original called it far; the
        // decompiler's text has lost that) cannot be linked at all
        const auto apart = apart_rx.search(why);
        if (!dll && apart) {
            const auto stem = by_stem.find(std::string(apart->group(1)));
            if (stem != by_stem.end() && contains_name(live, stem->second)) {
                const std::string& n = stem->second;
                if (!compile(wcc, flags_for(cflags16(), more, n), outdir, stems.at(n), stand_in(in.texts.at(n))).empty()) break;
                dropped.insert_or_assign(n, "reaches near for something in another segment");
                live.erase(std::remove(live.begin(), live.end(), n), live.end());
                std::tie(dll, why) = impl_->link(*this, tools.wlink, wcc.env, outdir, lines);
                continue;
            }
        }
        const auto over = over_rx.search(why);
        if (dll || !over || in.code_segment.empty()) break;
        const auto seg = text::parse_int<int>(over->group(1));
        const auto excess = text::parse_int<std::int64_t>(over->group(2));
        if (!seg || !excess) break;
        const std::int64_t need = *excess + 512;
        const auto image = std::find_if(images.begin(), images.end(), [&](const auto& im) {
            return im.first == *seg && std::find(lines.begin(), lines.end(), im.second) != lines.end();
        });
        if (image != images.end()) {   // (the original's image goes first)
            lines.erase(std::find(lines.begin(), lines.end(), image->second));
            std::tie(dll, why) = impl_->link(*this, tools.wlink, wcc.env, outdir, lines);
            continue;
        }
        std::vector<std::pair<std::uint64_t, std::string>> sized;
        for (const std::string& n : live) {
            const auto in_segment = in.code_segment.find(n);
            if (in_segment == in.code_segment.end() || in_segment->second != *seg || !stems.contains(n) || dropped.contains(n)) continue;
            sized.emplace_back(object(outdir / (stems.at(n) + ".obj")).size(), n);
        }
        std::sort(sized.begin(), sized.end(), std::greater<>());   // the largest first
        std::int64_t freed = 0;
        for (const auto& [size, n] : sized) {
            if (freed >= need) break;
            if (compile(wcc, flags_for(cflags16(), more, n), outdir, stems.at(n), stand_in(in.texts.at(n))).empty()) {
                freed += static_cast<std::int64_t>(size);
                dropped.insert_or_assign(n, "too large: the functions of its segment do not fit in 64K when rebuilt");
            }
        }
        if (!freed) break;
        std::vector<std::string> kept;
        for (const std::string& n : live)
            if (!dropped.contains(n)) kept.push_back(n);
        live = std::move(kept);
        std::tie(dll, why) = impl_->link(*this, tools.wlink, wcc.env, outdir, lines);
    }
    // A function that uses a name nothing has would run into nothing there: that is no verdict on its C. A stand-in takes its place, and the reason
    // names what is missing.
    if (dll) {
        bool replaced = false;
        for (const auto& [stem, names] : left_undefined(impl_->last_link_log(outdir))) {
            const auto of = by_stem.find(stem);
            if (of == by_stem.end() || !contains_name(live, of->second)) continue;
            const std::string& n = of->second;
            replaced |= compile(wcc, flags_for(cflags16(), more, n), outdir, stem, stand_in(in.texts.at(n))).empty();
            dropped.insert_or_assign(n, links_without(names));
            std::erase(live, n);
        }
        if (replaced) std::tie(dll, why) = impl_->link(*this, tools.wlink, wcc.env, outdir, lines);
    }
    Built16 built;
    Labels labels;
    for (const auto& [name, label] : in.labels) labels[plain_symbol(name)] = label;
    built.objects = impl_->note_objects(outdir, stems, dropped, labels);
    if (!dll) {
        built.dropped = std::move(dropped);
        for (const std::string& n : live) built.dropped.insert_or_assign(n, data_problem.empty() ? "link: " + why : "the module's data does not compile: " + data_problem);
        return built;
    }
    built.dll = dll;
    built.dropped = std::move(dropped);
    std::string map_text;
    try {
        map_text = text::sanitize_utf8(fs::read_text(outdir / "m.map"));
    } catch (const IoError&) {
        // no map: no addresses
    }
    // lines of the map: <segment>:<offset>[+*] <symbol>
    static const Regex symbol_line(R"((?m)^([0-9A-Fa-f]{4}):([0-9A-Fa-f]{4,8})[+*]?\s+(\S+)\s*$)");
    std::map<std::string, std::string> live_set;   // (a name as plain_symbol leaves it, `EXPORTEDSTUB`: the function, `___EXPORTEDSTUB`)
    for (const std::string& n : live) live_set.try_emplace(plain_symbol(n), n);
    symbol_line.for_each_match(map_text, [&](const RegexMatch& m) {
        const std::string name = plain_symbol(m.group(3));
        const auto seg = text::parse_int<std::uint16_t>(m.group(1), 16);
        const auto off = text::parse_int<std::uint32_t>(m.group(2), 16);
        if (const auto n = live_set.find(name); seg && off && n != live_set.end()) built.where.try_emplace(n->second, SegmentOffset{*seg, *off});
        return true;
    });
    return built;
}

namespace {

// An object file in which each name in `undefined` that is a function of the original (`originals` {name: address}, and
// `func_0x<address>`) is a jump to it. Returns its file name, or nullopt.
//
// A function that is called but is not in the build -- the compiler rejected its text, the decompiler gave none, the
// decompiler did not know it was a function -- used to be nothing at all, and every caller that reached it "called into
// nothing" and was counted as behaving differently. The original's code is in memory beside the rebuilt image whenever
// that is run, so the call can simply go there: the caller is then judged with its real callee.
std::optional<std::string> in_the_original(const Tools32& tools, const stdfs::path& outdir,
                                           const std::vector<std::string>& undefined,
                                           const std::map<std::string, std::uint64_t>& originals) {
    const auto is_assembler_symbol = [](std::string_view s) {   // [A-Za-z_@?$][\w@?$]*
        if (s.empty()) return false;
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '@' || c == '?' || c == '$'; };
        return !std::isdigit(static_cast<unsigned char>(s[0])) && std::all_of(s.begin(), s.end(), word);
    };
    std::vector<std::string> lines = {".386", ".model flat", "_TEXT segment dword public use32 'CODE'"};
    int n = 0;
    for (const std::string& symbol : std::set<std::string>(undefined.begin(), undefined.end())) {
        const std::string plain = plain_symbol(symbol);
        std::optional<std::uint64_t> at;
        if (const auto it = originals.find(plain); it != originals.end()) at = it->second;
        if (!at && plain.starts_with("func_0x")) {
            const std::string_view digits = std::string_view(plain).substr(7);
            if (digits.size() >= 6 && digits.size() <= 8) at = text::parse_int<std::uint64_t>(digits, 16);
        }
        if (!at || !is_assembler_symbol(symbol)) continue;
        lines.push_back("public " + symbol);
        lines.push_back(symbol + ":");
        lines.push_back(std::format("        push 0{:08X}h", *at));
        lines.push_back("        ret");
        ++n;
    }
    if (!n) return std::nullopt;
    lines.push_back("_TEXT ends");
    lines.push_back("end");
    write_source(outdir / "original.asm", text::join(lines, "\n") + "\n");
    if (tools.wasm.empty()) return std::nullopt;
    remove_quietly(outdir / "original.obj");
    const std::vector<std::string> args = {"-zq", "-fo=original.obj", "original.asm"};
    (void)run_tool(tools.wasm, args, outdir, tools.wcc.env, kAssemblerTimeout);
    std::error_code ec;
    return stdfs::is_regular_file(outdir / "original.obj", ec) ? std::optional<std::string>("original.obj") : std::nullopt;
}

bool is_decorated(std::string_view symbol, std::string_view name) {   // [_@]name@\d+
    if (symbol.size() < name.size() + 3 || (symbol[0] != '_' && symbol[0] != '@')) return false;
    if (symbol.substr(1, name.size()) != name || symbol[1 + name.size()] != '@') return false;
    const std::string_view digits = symbol.substr(2 + name.size());
    return !digits.empty() && std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; });
}

}  // namespace

Built32 FunctionBuilder::build32(const Tools32& tools, const Build32Input& in) {
    require_tool(tools.wcc.exe, "OpenWatcom's 32-bit compiler");
    require_tool(tools.wlink, "OpenWatcom's linker");
    keep_in_memory(tools.wcc, in.outdir);
    const ReleaseMemory released{*this, in.outdir};   // (nothing reads the objects once this has linked them)
    const stdfs::path& outdir = in.outdir;
    Compiled c = compile_all(tools.wcc, plus(in.cflags, "-e=20"), in.header, in.texts, in.order, outdir, in.jobs);
    std::map<std::string, std::string>& stems = c.stems;
    Reasons dropped = std::move(c.dropped);
    std::vector<std::string> gone;
    if (own_front::wanted()) {
        for (const std::string& n : in.order) {
            if (dropped.contains(n) || !is_compilers_routine32("_" + n)) continue;
            dropped[n] = "a routine that the compiler itself calls (its C would call itself)";
            if (!in.originals.contains(n)) gone.push_back(n);   // (the library's own is linked in)
        }
    }
    std::vector<std::string> live;
    for (const std::string& n : in.order)
        if (!dropped.contains(n)) live.push_back(n);
    for (const auto& [name, why] : dropped) {
        (void)why;
        if (in.originals.contains(name) && stems.contains(name)) gone.push_back(name);
    }
    for (const std::string& n : gone) stems.erase(n);   // no stand-in where the original itself can be called
    Labels labels;   // (a function is its address: the name it was given says nothing of its code)
    for (const auto& [name, va] : in.originals) labels[plain_symbol(name)] = std::format("{:x}", va);
    Built32 built;
    built.objects = impl_->note_objects(outdir, stems, dropped, labels, gone);
    // undefsok: a call to a function that is not there is left unresolved (it then fails its test)
    std::vector<std::string> lines = {"name m.dll", "option quiet", "option undefsok"};
    if (own_front::wanted()) lines.insert(lines.begin(), {"format windows nt dll", "runtime windows=4.0"});
    else lines.insert(lines.begin(), "system nt_dll");   // (from Open Watcom's wlink.lnk: the same, with its libraries)
    lines.insert(lines.end(), tools.link_head.begin(), tools.link_head.end());
    for (const std::string& n : in.order)
        if (stems.contains(n)) lines.push_back("file " + stems.at(n) + ".obj");
    if (!own_front::wanted()) {   // (else the routines our code calls are ours: library_routines32)
        for (const std::string& x : tools.runtime_lines)
            if (!x.empty()) lines.push_back(x);
        lines.push_back("library math387r.lib");   // sin, sqrt ... for a function that uses them
    }
    std::set<std::string> seen;
    std::vector<std::string> exports;
    std::vector<std::string> lacking;   // ( the module's own functions its C calls and the build does not have)
    for (const std::string& n : in.order) {
        if (!stems.contains(n)) continue;
        const Bytes obj = object(outdir / (stems.at(n) + ".obj"));
        if (!in.originals.empty())
            for (const std::string& symbol : formats::omf::externs(obj))
                if (const std::string plain = plain_symbol(symbol); in.originals.contains(plain) && !stems.contains(plain)) lacking.push_back(symbol);
        if (tools.import_lines)
            for (const std::string& line : tools.import_lines(obj)) {
                if (std::ranges::any_of(lacking, [&](const std::string& s) { return line.starts_with("import '" + s + "' "); })) continue;
                if (!line.empty() && seen.insert(line).second) lines.push_back(line);
            }
        if (dropped.contains(n)) continue;
        // the public symbol as the compiler decorated it: _name (cdecl), _name@N (stdcall)
        if (!tools.publics) continue;
        for (const std::string& s : tools.publics(obj)) {
            if (s == "_" + n || s == n || is_decorated(s, n)) {
                exports.push_back("export " + n + "='" + s + "'");
                break;
            }
        }
    }
    const auto with_exports = [&](std::vector<std::string> head) {
        head.insert(head.end(), exports.begin(), exports.end());
        return head;
    };
    if (with_wincompiler()) {
        std::vector<Bytes> made;
        for (const std::string& n : in.order)
            if (stems.contains(n)) made.push_back(object(outdir / (stems.at(n) + ".obj")));
        if (const std::set<std::string> wanted = library_routines32_missing(made, lines); !wanted.empty()) {
            fs::write_file(outdir / "library.obj", library_routines32_object(wanted));
            lines.push_back("file library.obj");
            library_routines32_import_lines(wanted, lines);
        }
    }
    // Those are the original's before a library is asked: GDI32's CreateBrushIndirect calls its own CreatePatternBrush, and OpenWatcom's gdi32.lib has
    // one too, which is an import of GDI32.
    if (!lacking.empty())
        if (const auto there = in_the_original(tools, outdir, lacking, in.originals)) lines.push_back("file " + *there);
    auto [dll, why] = impl_->link(*this, tools.wlink, tools.wcc.env, outdir, with_exports(lines));
    if (dll && !in.originals.empty()) {
        static const Regex undefined_rx(R"(W1028: (\S+) is an undefined reference)");
        std::vector<std::string> missing;
        const std::string log = impl_->last_link_log(outdir);
        undefined_rx.for_each_match(log, [&](const RegexMatch& m) {
            missing.emplace_back(m.group(1));
            return true;
        });
        if (!missing.empty()) {
            std::vector<std::string> more_lines = lines;
            if (!lacking.empty()) std::erase(more_lines, "file original.obj");   // (one file has them all)
            missing.insert(missing.end(), lacking.begin(), lacking.end());
            if (const auto there = in_the_original(tools, outdir, missing, in.originals)) {
                more_lines.push_back("file " + *there);
                std::tie(dll, why) = impl_->link(*this, tools.wlink, tools.wcc.env, outdir, with_exports(more_lines));
                lines = std::move(more_lines);
                lacking = std::move(missing);
            }
        }
    }
    // A function that uses a name nothing has would run into nothing there: that is no verdict on its C. The original's takes its place, as that of a
    // function the compiler refuses, and the reason names what is missing.
    while (dll) {
        const std::map<std::string, std::set<std::string>> undefined = left_undefined(impl_->last_link_log(outdir));
        std::vector<std::string> without;
        for (const std::string& n : live) {
            const auto names = undefined.find(stems.at(n));
            if (names == undefined.end()) continue;
            dropped[n] = links_without(names->second);
            without.push_back(n);
        }
        if (without.empty()) break;
        for (const std::string& n : without) {
            const Bytes obj = object(outdir / (stems.at(n) + ".obj"));
            if (tools.publics) std::ranges::copy(tools.publics(obj), std::back_inserter(lacking));
            std::erase(lines, "file " + stems.at(n) + ".obj");
            std::erase_if(exports, [&](const std::string& e) { return e.starts_with("export " + n + "='"); });
            std::erase(live, n);
            built.objects[n] = in.originals.contains(n) ? "the original's" : "stand-in:" + built.objects[n];
        }
        std::erase(lines, "file original.obj");
        if (const auto there = in_the_original(tools, outdir, lacking, in.originals)) lines.push_back("file " + *there);
        std::tie(dll, why) = impl_->link(*this, tools.wlink, tools.wcc.env, outdir, with_exports(lines));
    }
    built.dropped = std::move(dropped);
    if (!dll) {
        for (const std::string& n : live) built.dropped.insert_or_assign(n, "link: " + why);
        return built;
    }
    built.dll = dll;
    if (tools.exports) {
        const Tools32::PeExports pe = tools.exports(*dll);
        for (const std::string& n : live)
            if (const auto it = pe.rvas.find(n); it != pe.rvas.end()) built.where[n] = pe.image_base + it->second;
    }
    return built;
}

// ---- PowerPC --------------------------------------------------------------------------------------------------------

namespace {

// A cheap fingerprint of a folder: the names, sizes and times of what is in it (cl.exe runs c1/c2 beside it).
std::string folder_fingerprint(const stdfs::path& folder) {
    std::vector<std::string> entries;
    std::error_code ec;
    for (stdfs::recursive_directory_iterator it(folder, stdfs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code entry_ec;
        if (!it->is_regular_file(entry_ec)) continue;
        const auto size = it->file_size(entry_ec);
        const auto written = it->last_write_time(entry_ec);
        entries.push_back(std::format("{}|{}|{}", fs::to_text(stdfs::relative(it->path(), folder, ec)), size,
                                      written.time_since_epoch().count()));
    }
    std::sort(entries.begin(), entries.end());
    return KeyBuilder().add(std::span<const std::string>(entries)).finish();
}

}  // namespace

const std::vector<std::string>& cflags_x64() {
    // (/we4013: a call to a name nothing declares is an error, not an implicit `int` function the linker would leave unresolved)
    static const std::vector<std::string> flags = {"/nologo", "/c", "/TC", "/O2", "/GS-", "/Zl", "/Gy", "/W0", "/we4013", "/FIm.h"};
    return flags;
}

// clang given cl.exe's options, and told what Visual C++ takes for granted: a number is a pointer without a cast (in C), a function
// may return without its value, numbers wrap around, a pointer may be null or of another type than what it points at, a loop that fills memory stays a loop. `-fno-caret-diagnostics`
// and no limit on errors: each function's own, a line each.
const std::vector<std::string>& cflags_x64_clang() {
    static const std::vector<std::string> flags = [] {
        std::vector<std::string> f = {"--driver-mode=cl", "--target=x86_64-pc-windows-msvc"};
        f.insert(f.end(), cflags_x64().begin(), cflags_x64().end());
        for (const char* more : {"-fno-caret-diagnostics", "-ferror-limit=0", "-fno-builtin", "-mno-stack-arg-probe", "-fno-strict-aliasing", "-fwrapv",
                                 "-fno-delete-null-pointer-checks", "-fno-strict-return", "-Wno-int-conversion",
                                 "-Wno-incompatible-function-pointer-types", "-Wno-incompatible-pointer-types", "-Wno-return-type", "-Wno-return-mismatch",
                                 "-Wno-unknown-warning-option"})
            f.emplace_back(more);
        return f;
    }();
    return flags;
}

BuiltPowerPc FunctionBuilder::build_powerpc(const PowerPcTools& tools, std::string_view header, const Texts& texts,
                                            std::span<const std::string> order, std::span<const std::string> externs,
                                            const stdfs::path& outdir, std::uint64_t base, std::optional<int> jobs) {
    return build_msvc({tools.cl, tools.link, tools.lib, cflags_powerpc(), {"/XEX:NO"}, "cl-ppc-object"}, header, texts, order, externs, outdir,
                      base, jobs);
}

BuiltPowerPc FunctionBuilder::build_x64(const X64Tools& tools, std::string_view header, const Texts& texts, std::span<const std::string> order,
                                        const stdfs::path& outdir, std::uint64_t base, std::optional<int> jobs, bool cplusplus) {
    if (tools.clang)
        return build_msvc({tools.cl, tools.link, {}, cflags_x64_clang(), {"/MACHINE:X64"}, "clang-x64-object", cplusplus, true}, header, texts, order, {},
                          outdir, base, jobs);
    return build_msvc({tools.cl, tools.link, {}, cflags_x64(), {"/MACHINE:X64"}, "cl-x64-object", cplusplus}, header, texts, order, {}, outdir,
                      base, jobs);
}

// The functions clang calls without the source saying so, and the mark it leaves in an object that has floating-point code. The header
// of the module is read before them and may give these names a meaning of its own, so each is bound to its name in the object only.
static constexpr std::string_view kClangCalls = R"(int cb_fltused __asm__("_fltused") = 1;
void *cb_memcpy(void *to, const void *from, unsigned long long n) __asm__("memcpy");
void *cb_memcpy(void *to, const void *from, unsigned long long n)
{ char *t = (char *)to; const char *f = (const char *)from; while (n--) *t++ = *f++; return to; }
void *cb_memmove(void *to, const void *from, unsigned long long n) __asm__("memmove");
void *cb_memmove(void *to, const void *from, unsigned long long n)
{ char *t = (char *)to; const char *f = (const char *)from; if (t <= f) while (n--) *t++ = *f++; else while (n--) t[n] = f[n]; return to; }
void *cb_memset(void *to, int value, unsigned long long n) __asm__("memset");
void *cb_memset(void *to, int value, unsigned long long n) { char *t = (char *)to; while (n--) *t++ = (char)value; return to; }
int cb_memcmp(const void *a, const void *b, unsigned long long n) __asm__("memcmp");
int cb_memcmp(const void *a, const void *b, unsigned long long n)
{ const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b; for (; n--; ++x, ++y) if (*x != *y) return *x < *y ? -1 : 1; return 0; }
)";

BuiltPowerPc FunctionBuilder::build_msvc(const MsvcBuild& tools, std::string_view header, const Texts& texts,
                                         std::span<const std::string> order, std::span<const std::string> externs,
                                         const stdfs::path& outdir, std::uint64_t base, std::optional<int> jobs) {
    static const Regex cl_error(R"(\((\d+)\)\s*:\s*(?:fatal )?error ((?:C\d+|clang): [^\r\n]*))");
    BuildCache* cache = impl_->options.cache;
    // cl.exe reads INCLUDE and CL from the environment it is started in
    Compiler ppc{tools.cl, {}};
    for (const char* name : {"INCLUDE", "CL"})
        if (const auto v = env::get(name)) ppc.env[name] = *v;
    // (clang on the PATH is a link into LLVM's own folder: that one says which it is, not /usr/bin)
    std::error_code no_link;
    const stdfs::path real_cl = tools.clang ? stdfs::canonical(tools.cl, no_link) : tools.cl;
    const std::string folder_key = folder_fingerprint((no_link ? tools.cl : real_cl).parent_path());
    const auto said = [&tools](const process::ProcessResult& r) { return tools.clang ? clang_errors_as_cl(log_of(r)) : log_of(r); };
    // (a C++ method -- its name is `Class::member` -- is compiled as C++: the same options with /TP for /TC, a .cpp file)
    std::vector<std::string> cppflags = tools.cflags;
    for (std::string& f : cppflags)
        if (f == "/TC") f = "/TP";
    using Errors = std::vector<std::pair<std::size_t, std::string>>;   // {line, "Cnnnn: what"}, every error the compiler gave
    const auto compile_ppc = [&](std::string_view stem, std::string_view text, bool cpp = false, bool fresh = false, Errors* all = nullptr) -> std::string {
        const std::vector<std::string>& cflags = cpp ? cppflags : tools.cflags;
        // (the key, every input of the object: the compiler by its bytes and its folder, the INCLUDE headers and CL
        // variable it reads, the options, the header, the stem the object and an error name, and the text)
        std::optional<std::string> key;
        if (cache) {
            if (const auto h = header_key(outdir))
                key = KeyBuilder().add(tools.key).add(tool_inputs(ppc, "CL")).add(folder_key).add(cflags).add(*h).add(stem).add(text).finish();
        }
        const stdfs::path object = outdir / (std::string(stem) + ".obj");
        if (key) {
            if (const auto had = cache->get("objects", *key); had && had->size() >= 2) {
                const bool error = (*had)[0] == 'E' && (*had)[1] == 'R';
                if (error && !fresh) return message_here(ByteView(had->data() + 2, had->size() - 2), outdir);
                if (!error) {
                    fs::write_file(object, Bytes(had->begin() + 2, had->end()));
                    return "";
                }
            }
        }
        const std::string source = std::string(stem) + (cpp ? ".cpp" : ".c");
        write_source(outdir / source, std::string(text) + "\n");
        remove_quietly(object);
        std::vector<std::string> args = cflags;
        args.push_back("/Fo" + std::string(stem) + ".obj");
        args.push_back(source);
        const process::ProcessResult r = run_tool(tools.cl, args, outdir, {}, std::chrono::minutes(10));
        std::error_code ec;
        if (r.exit_code == 0 && !r.timed_out && stdfs::is_regular_file(object, ec)) {
            if (key) {
                Bytes value = {'O', 'K'};
                const Bytes made = fs::read_file(object);
                value.insert(value.end(), made.begin(), made.end());
                cache->put("objects", *key, value);
            }
            return "";
        }
        if (r.timed_out) return "the compiler ran past its time limit and was stopped";
        const std::string log = said(r);
        if (all != nullptr)
            cl_error.for_each_match(log, [&](const RegexMatch& e) {
                if (const auto line = text::parse_int<std::size_t>(e.group(1))) all->emplace_back(*line, std::string(e.group(2)));
                return true;
            });
        const auto m = cl_error.search(log);
        std::string why;
        if (m) {
            why = std::string(m->group(2));
        } else {
            why = tail_of(text::trim(log), kMaxReason);
            if (why.empty()) why = "the compiler failed";
        }
        why = head_of(why, kMaxReason);
        if (key && m) {
            Bytes value = {'E', 'R'};
            const Bytes message = message_kept(why, outdir);
            value.insert(value.end(), message.begin(), message.end());
            cache->put("objects", *key, value);
        }
        return why;
    };

    // Many texts to one cl.exe: starting the compiler and reading the header cost more than compiling one function (Sea of
    // Thieves' launcher, 5,577 functions: 26 cl.exe started a second on 12 workers). A batch is up to kClBatch texts of one
    // language (/TC or /TP is for every file of a run); an error is the function's whose file it names. A text the batch
    // left with no object and no error of its own (a fatal error elsewhere, an error in the header, a run stopped) is
    // compiled alone, as every text was before.
    struct Unit {
        std::string stem, text;
        bool cpp = false;
        bool fresh = false;   // a cached rejection is not taken: the compiler is run again, for every error with its line
        std::optional<std::string> key;
        std::string why;
        Errors errors;
        bool done = false;
    };
    const auto compile_units = [&](std::vector<Unit>& units) {
        std::vector<std::size_t> todo[2];
        for (std::size_t i = 0; i < units.size(); ++i) {
            Unit& u = units[i];
            const std::vector<std::string>& cflags = u.cpp ? cppflags : tools.cflags;
            if (cache) {
                if (const auto h = header_key(outdir))
                    u.key = KeyBuilder().add(tools.key).add(tool_inputs(ppc, "CL")).add(folder_key).add(cflags).add(*h).add(u.stem).add(u.text).finish();
            }
            if (u.key) {
                if (const auto had = cache->get("objects", *u.key); had && had->size() >= 2) {
                    const bool error = (*had)[0] == 'E' && (*had)[1] == 'R';
                    if (!(error && u.fresh)) {
                        if (error) u.why = message_here(ByteView(had->data() + 2, had->size() - 2), outdir);
                        else fs::write_file(outdir / (u.stem + ".obj"), Bytes(had->begin() + 2, had->end()));
                        u.done = true;
                        continue;
                    }
                }
            }
            write_source(outdir / (u.stem + (u.cpp ? ".cpp" : ".c")), u.text + "\n");
            remove_quietly(outdir / (u.stem + ".obj"));
            todo[u.cpp ? 1 : 0].push_back(i);
        }
        const std::size_t workers = static_cast<std::size_t>(std::max(1, impl_->jobs_for(jobs)));
        std::vector<std::pair<bool, std::vector<std::size_t>>> batches;
        for (int lang = 0; lang < 2; ++lang) {
            const std::vector<std::size_t>& list = todo[lang];
            if (list.empty()) continue;
            const std::size_t size = std::clamp<std::size_t>((list.size() + workers - 1) / workers, 1, kClBatch);
            for (std::size_t at = 0; at < list.size(); at += size)
                batches.emplace_back(lang == 1, std::vector<std::size_t>(list.begin() + static_cast<std::ptrdiff_t>(at),
                                                                         list.begin() + static_cast<std::ptrdiff_t>(std::min(list.size(), at + size))));
        }
        static const Regex file_error(R"(^([^\r\n(]+)\((\d+)\)\s*:\s*(?:fatal )?error ((?:C\d+|clang): [^\r\n]*))", RegexFlags::Multiline);
        parallel::ThreadPool pool(std::min(workers, std::max<std::size_t>(1, batches.size())));
        parallel::parallel_for(pool, batches.size(), [&](std::size_t b) {
            const auto& [cpp, members] = batches[b];
            std::vector<std::string> args = cpp ? cppflags : tools.cflags;
            for (std::size_t i : members) args.push_back(units[i].stem + (cpp ? ".cpp" : ".c"));
            const process::ProcessResult r = run_tool(tools.cl, args, outdir, {}, std::chrono::minutes(10));
            if (r.timed_out) return;   // (each alone, below)
            std::map<std::string, std::string> first_error;   // file name, lowercase -> its first error
            std::map<std::string, Errors> every_error;        // file name, lowercase -> each error with its line
            const std::string log = said(r);
            file_error.for_each_match(log, [&](const RegexMatch& m) {
                std::string file = text::lower(fs::to_text(stdfs::path(std::string(text::trim(m.group(1)))).filename()));
                if (const auto line = text::parse_int<std::size_t>(m.group(2))) every_error[file].emplace_back(*line, std::string(m.group(3)));
                first_error.try_emplace(std::move(file), std::string(m.group(3)));
                return true;
            });
            std::error_code ec;
            for (std::size_t i : members) {
                Unit& u = units[i];
                const std::string source = u.stem + (cpp ? ".cpp" : ".c");
                const auto e = first_error.find(text::lower(source));
                const bool made = stdfs::is_regular_file(outdir / (u.stem + ".obj"), ec);
                if (e != first_error.end()) {
                    remove_quietly(outdir / (u.stem + ".obj"));
                    u.why = head_of(e->second, kMaxReason);
                    if (const auto all = every_error.find(text::lower(source)); all != every_error.end()) u.errors = all->second;
                    if (u.key) {
                        Bytes value = {'E', 'R'};
                        const Bytes message = message_kept(u.why, outdir);
                        value.insert(value.end(), message.begin(), message.end());
                        cache->put("objects", *u.key, value);
                    }
                    u.done = true;
                } else if (made) {
                    if (u.key) {
                        Bytes value = {'O', 'K'};
                        const Bytes obj = fs::read_file(outdir / (u.stem + ".obj"));
                        value.insert(value.end(), obj.begin(), obj.end());
                        cache->put("objects", *u.key, value);
                    }
                    u.done = true;
                }
            }
        });
        std::vector<std::size_t> alone;
        for (std::size_t i = 0; i < units.size(); ++i)
            if (!units[i].done) alone.push_back(i);
        parallel::ThreadPool single(std::min(workers, std::max<std::size_t>(1, alone.size())));
        parallel::parallel_for(single, alone.size(), [&](std::size_t k) {
            Unit& u = units[alone[k]];
            u.why = compile_ppc(u.stem, u.text, u.cpp, u.fresh, &u.errors);
        });
    };

    fs::make_dirs(outdir);
    write_header(outdir, header);
    std::map<std::string, std::string> stems;
    for (std::size_t i = 0; i < order.size(); ++i) stems[order[i]] = stem_name(i);
    std::vector<Unit> units(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        units[i].stem = stems.at(order[i]);
        units[i].text = texts.at(order[i]);
        units[i].cpp = tools.cplusplus || is_member_name(order[i]);
    }
    compile_units(units);
    if (tools.cplusplus) {
        // a C++ function the compiler rejected: given the casts it asked for, round after round; one it still rejects, its C
        for (int round = 0; round < kCppRepairRounds; ++round) {
            std::vector<Unit> again;
            std::vector<std::size_t> which;
            for (std::size_t i = 0; i < order.size(); ++i) {
                const Unit& u = units[i];
                if (u.why.empty() || !u.cpp || is_member_name(order[i])) continue;
                Unit next;
                next.stem = u.stem;
                next.cpp = true;
                if (u.errors.empty()) {   // (a cached rejection: its lines are not known)
                    next.text = u.text;
                    next.fresh = true;
                } else if (std::optional<std::string> fixed = cpp_repair(u.text, u.errors)) {
                    next.text = std::move(*fixed);
                } else {
                    continue;
                }
                again.push_back(std::move(next));
                which.push_back(i);
            }
            if (again.empty()) break;
            compile_units(again);
            for (std::size_t k = 0; k < again.size(); ++k) units[which[k]] = std::move(again[k]);
        }
        std::vector<Unit> as_c;
        std::vector<std::size_t> which;
        for (std::size_t i = 0; i < order.size(); ++i) {
            if (units[i].why.empty() || !units[i].cpp || is_member_name(order[i])) continue;
            Unit u;
            u.stem = units[i].stem;
            u.text = cpp_as_c(texts.at(order[i]));
            as_c.push_back(std::move(u));
            which.push_back(i);
        }
        compile_units(as_c);
        for (std::size_t k = 0; k < as_c.size(); ++k) units[which[k]] = std::move(as_c[k]);
    }
    Reasons dropped;
    for (std::size_t i = 0; i < order.size(); ++i)
        if (!units[i].why.empty()) dropped.insert_or_assign(order[i], units[i].why);
    std::vector<Unit> stand_ins;
    std::vector<std::string> stand_in_names;
    for (const auto& [name, why] : dropped) {
        (void)why;
        Unit u;
        u.stem = stems.at(name);
        u.cpp = is_member_name(name);
        u.text = u.cpp ? stand_in_member(texts.at(name)) : stand_in(texts.at(name));
        stand_ins.push_back(std::move(u));
        stand_in_names.push_back(name);
    }
    compile_units(stand_ins);
    for (std::size_t i = 0; i < stand_ins.size(); ++i)
        if (!stand_ins[i].why.empty()) stems.erase(stand_in_names[i]);
    // every extern is a function of its own that does nothing; running stops at its address
    const std::set<std::string> extern_names(externs.begin(), externs.end());
    {
        std::vector<std::string> parts;
        int e = 0;
        for (const std::string& n : extern_names) parts.push_back(std::format("#pragma optimize(\"\", off)\nuint8 {}() {{ return {}; }}", n, e++));
        if (!parts.empty()) (void)compile_ppc("externs", text::join(parts, "\n"));
    }
    // (what clang calls by itself. Last of the objects, so a function of the module by one of these names is the one that is linked)
    if (tools.clang) (void)compile_ppc("clang_calls", kClangCalls);
    BuiltPowerPc built;
    built.objects = impl_->note_objects(outdir, stems, dropped);
    std::vector<std::string> objects;
    for (const std::string& n : order)
        if (stems.contains(n)) objects.push_back(stems.at(n) + ".obj");
    if (!extern_names.empty()) objects.push_back("externs.obj");
    if (tools.clang) objects.push_back("clang_calls.obj");
    write_source(outdir / "m.rsp", text::join(objects, "\n") + "\n");
    std::vector<std::string> link_args = {"/nologo", "/DLL", "/NOENTRY", "/NODEFAULTLIB", "/FIXED", "/OPT:NOREF", "/OPT:NOICF", "/FORCE",
                                          "/IGNORE:4006,4088", "/MAP:m.map", std::format("/BASE:0x{:X}", base), "/OUT:m.dll", "@m.rsp"};
    link_args.insert(link_args.begin() + 5, tools.link_flags.begin(), tools.link_flags.end());
    if (!tools.lib.empty()) link_args.push_back(fs::to_text(tools.lib));
    // The map is what says where each function is, and the linker writes it last. One that stopped before that (the Xbox 360's did, beside another
    // CodeBreaker linking the same program: an image, and a map of no bytes) is run again; the second time its answer stands.
    std::error_code ec;
    const auto linked = [&] {
        return stdfs::is_regular_file(outdir / "m.dll", ec) && stdfs::is_regular_file(outdir / "m.map", ec) && stdfs::file_size(outdir / "m.map", ec) > 0;
    };
    process::ProcessResult r;
    for (int attempt = 0; attempt < 2; ++attempt) {
        remove_quietly(outdir / "m.dll");
        remove_quietly(outdir / "m.map");
        r = run_tool(tools.link, link_args, outdir, {}, kLinkTimeout);
        if (r.timed_out || linked()) break;
    }
    std::vector<std::string> live;
    for (const std::string& n : order)
        if (!dropped.contains(n)) live.push_back(n);
    built.dropped = std::move(dropped);
    if (r.timed_out || !linked()) {
        std::string why = r.timed_out ? "the linker ran past its time limit and was stopped" : tail_of(text::trim(log_of(r)), kMaxLinkLogTail);
        if (why.empty()) why = std::format("the linker stopped before it was done (exit {})", r.exit_code);
        for (const std::string& n : live) built.dropped.insert_or_assign(n, "link: " + why);
        return built;
    }
    built.dll = outdir / "m.dll";
    std::string map_text;
    try {
        map_text = text::sanitize_utf8(fs::read_text(outdir / "m.map"));
    } catch (const IoError&) {
        // no map: no addresses
    }
    // lines of the map: ` <seg>:<offset>  <symbol>  <address> ` (the address 8 digits for a 32-bit image, 16 for x64)
    static const Regex map_symbol(R"((?m)^ [0-9A-Fa-f]{4}:[0-9A-Fa-f]{8}\s+(\S+)\s+([0-9A-Fa-f]{8}(?:[0-9A-Fa-f]{8})?) )");
    std::set<std::string> want(order.begin(), order.end());
    want.insert(extern_names.begin(), extern_names.end());
    std::map<std::string, std::string> members;   // a method's decorated-name prefix -> its name
    for (const std::string& n : order)
        if (is_member_name(n)) members.emplace(member_symbol_prefix(n), n);
        else if (tools.cplusplus) members.emplace("?" + n + "@@", n);   // (a function compiled as C++: its decorated name)
    map_symbol.for_each_match(map_text, [&](const RegexMatch& m) {
        const std::string name(m.group(1));
        std::string wanted;
        if (want.contains(name)) {
            wanted = name;
        } else if (!members.empty() && name.starts_with("?")) {
            const std::size_t end = name.find("@@");
            if (const auto it = members.find(name.substr(0, end == std::string::npos ? 0 : end + 2)); it != members.end()) wanted = it->second;
        }
        if (!wanted.empty())
            if (const auto address = text::parse_int<std::uint64_t>(m.group(2), 16)) built.where.try_emplace(wanted, *address);
        return true;
    });
    return built;
}

}  // namespace cb::build::functions
