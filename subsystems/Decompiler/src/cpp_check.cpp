#include "decompile/cpp_check.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <set>

#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"

namespace cb::decompile::cpp_check {

namespace stdfs = std::filesystem;

namespace {

bool is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec);
}

// Visual Studio's environment batch for the target (CB_VCVARS names the 64-bit one; the 32-bit one is its sibling).
std::optional<stdfs::path> vcvars(bool x86) {
    stdfs::path p;
    if (const auto bat = tools::vcvars64()) p = *bat;
    else return std::nullopt;
    if (!is_file(p)) return std::nullopt;
    if (x86) p.replace_filename("vcvars32.bat");
    if (is_file(p)) return p;
    return std::nullopt;
}

std::optional<stdfs::path> clang() { return tools::visual_studio_llvm("clang++"); }

// The line a compiler message names: `file(123): error ...` (Visual C++, with `(123,5)` too) or `file:123:5: error:` (clang).
std::optional<std::size_t> error_line(std::string_view line, bool msvc) {
    if (msvc) {
        const std::size_t at = line.find("): error ");
        const std::size_t at2 = line.find("): fatal error ");
        // (an error inside a template is named where the template is; the place that asked for it is on the note that follows: `): note: see reference to ... being compiled`)
        const std::size_t at3 = line.find("): note: see reference to ");
        const std::size_t end = at != std::string_view::npos ? at : at2 != std::string_view::npos ? at2 : at3;
        if (end == std::string_view::npos) return std::nullopt;
        const std::size_t open = line.rfind('(', end);
        if (open == std::string_view::npos) return std::nullopt;
        std::string_view n = line.substr(open + 1, end - open - 1);
        n = n.substr(0, n.find(','));
        return text::parse_int<std::size_t>(n, 10);
    }
    const std::size_t at = line.find(": error:");
    if (at == std::string_view::npos) return std::nullopt;
    std::string_view head = line.substr(0, at);   // file:line:col
    const std::size_t c2 = head.rfind(':');
    if (c2 == std::string_view::npos) return std::nullopt;
    head = head.substr(0, c2);
    const std::size_t c1 = head.rfind(':');
    if (c1 == std::string_view::npos) return std::nullopt;
    return text::parse_int<std::size_t>(head.substr(c1 + 1), 10);
}

// The newest toolset folder name under <Visual Studio>/VC/Tools/MSVC ("14.44.35207"), or "".
std::string newest_toolset(const stdfs::path& vcvars_bat) {
    std::error_code ec;
    const stdfs::path root = vcvars_bat.parent_path().parent_path().parent_path() / "Tools" / "MSVC";   // <VS>/VC/Auxiliary/Build/vcvars64.bat
    std::string newest;
    for (stdfs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = fs::to_text(it->path().filename());
        if (name > newest) newest = name;
    }
    return newest;
}

}  // namespace

std::string compiler_identity(bool x86) {
    if (const auto vc = vcvars(x86)) return "msvc|" + fs::to_text(*vc) + "|" + newest_toolset(*vc);
    if (const auto cl = clang(); cl && !x86) {
        std::error_code ec;
        const auto size = stdfs::file_size(*cl, ec);
        const auto time = cb::fs::last_write_time(*cl, ec).time_since_epoch().count();
        return "clang|" + fs::to_text(*cl) + "|" + std::to_string(ec ? 0 : size) + "|" + std::to_string(ec ? 0 : static_cast<long long>(time));
    }
    return "none";
}

bool says_unread(std::string_view log) {
    for (const std::string_view l : text::lines(log)) {
        const bool stops = l.find("fatal error C") != std::string_view::npos || l.find("error D8") != std::string_view::npos;
        if (stops && l.find("C1003") == std::string_view::npos && !error_line(l, true)) return true;
    }
    return false;
}

namespace {

// One reading, `at_once` units side by side.
Verdict read_parts(std::string_view text, std::size_t header_lines, const std::vector<Part>& parts, bool x86, const stdfs::path& work, bool c_language, int at_once, base::cache::Cache* kept);

// What Visual Studio's batch file sets up, as far as reading a program needs it: the compiler and the folders of its headers.
struct Msvc {
    stdfs::path cl;
    std::string include;
};

bool holds(const Msvc& m) {
    std::error_code ec;
    if (m.include.empty() || !is_file(m.cl)) return false;
    for (const std::string_view folder : text::split(m.include, ';'))
        if (!folder.empty() && !stdfs::is_directory(fs::from_text(folder), ec)) return false;
    return true;
}

// The batch file starts some eighty programs and takes seconds, for a check that takes one: it is asked once, and its answer kept in the cache
// or `work` under the Visual Studio, its newest toolset and the batch file's time. nullopt: it gave no compiler.
std::optional<Msvc> msvc(const stdfs::path& bat, const stdfs::path& work, base::cache::Cache* cache) {
    static std::mutex lock;
    static std::map<std::string, Msvc> known;
    std::error_code ec;
    const std::string id = fs::to_text(bat) + "|" + newest_toolset(bat) + "|" + std::to_string(fs::last_write_time(bat, ec).time_since_epoch().count());
    const std::lock_guard hold(lock);
    if (const auto it = known.find(id); it != known.end()) return it->second;
    const stdfs::path kept = work / (fs::to_text(bat.stem()) + ".txt");
    const std::optional<std::string> saved = cache != nullptr ? cache->value<std::string>(kVisualStudio, base::cache::key({id})) : is_file(kept) ? std::optional(fs::read_text(kept)) : std::nullopt;
    if (saved) {   // (three lines: what it was asked of, the compiler, its header folders)
        const std::vector<std::string_view> l = text::lines(*saved);
        if (l.size() >= 3 && l[0] == id)
            if (Msvc m{fs::from_text(l[1]), std::string(l[2])}; holds(m)) return known[id] = std::move(m);
    }
    const stdfs::path ask = work / (fs::to_text(bat.stem()) + "-ask.cmd");
    fs::write_text(ask, std::format("@echo off\r\ncall \"{}\" >nul\r\nwhere cl\r\necho INCLUDE=%INCLUDE%\r\n", fs::to_text(bat)));
    process::ProcessSpec spec;
    spec.argv = {"cmd", "/c", fs::to_text(ask)};
    spec.err = process::Capture::Discard;
    spec.cwd = work;
    spec.timeout = std::chrono::minutes(5);
    const process::ProcessResult r = process::run(spec);
    const std::string said(reinterpret_cast<const char*>(r.out.data()), r.out.size());
    Msvc m;
    for (const std::string_view l : text::lines(said)) {
        const std::string_view line = text::trim(l);
        if (line.starts_with("INCLUDE=")) m.include = std::string(line.substr(8));
        else if (m.cl.empty() && text::lower(std::string(line)).ends_with("cl.exe")) m.cl = fs::from_text(line);
    }
    if (!holds(m)) return std::nullopt;
    const std::string answer = id + "\n" + fs::to_text(m.cl) + "\n" + m.include + "\n";
    if (cache != nullptr) cache->keep(kVisualStudio, base::cache::key({id}), answer);
    else fs::write_text(kept, answer);
    return known[id] = std::move(m);
}

}  // namespace

Verdict check(std::string_view text, bool x86, const stdfs::path& work, bool c_language, base::cache::Cache* kept) { return check_parts(text, 0, {}, x86, work, c_language, kept); }

Verdict check_parts(std::string_view text, std::size_t header_lines, const std::vector<Part>& parts, bool x86, const stdfs::path& work, bool c_language, base::cache::Cache* kept) {
    const int at_once = parallel::little_memory() ? 1 : 8;
    Verdict v = read_parts(text, header_lines, parts, x86, work, c_language, at_once, kept);
    if (v.unread) v = read_parts(text, header_lines, parts, x86, work, c_language, 1, kept);   // (once more, a unit at a time: the least memory it can be done in)
    return v;
}

namespace {

Verdict read_parts(std::string_view text, std::size_t header_lines, const std::vector<Part>& parts, bool x86, const stdfs::path& work, bool c_language, int at_once, base::cache::Cache* kept) {
    Verdict v;
    fs::make_dirs(work);
    // where each line of the text starts
    std::vector<std::size_t> starts{0};
    for (std::size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) starts.push_back(at + 1);
    const auto lines = [&](std::size_t first, std::size_t last) {   // lines first..last, 1-based, inclusive
        if (first > last || first > starts.size()) return std::string_view();
        const std::size_t b = starts[first - 1];
        const std::size_t e = last < starts.size() ? starts[last] : text.size();
        return text.substr(b, e - b);
    };
    std::vector<stdfs::path> sources;
    if (parts.empty()) {
        sources.push_back(work / (c_language ? "check.c" : "check.cpp"));
        fs::write_text(sources.back(), std::string(text));
    } else {
        for (std::size_t k = 0; k < parts.size(); ++k) {
            sources.push_back(work / ("part" + std::to_string(k) + (c_language ? ".c" : ".cpp")));
            fs::write_text(sources.back(), std::string(lines(1, header_lines)) + std::string(lines(parts[k].first, parts[k].last)));
        }
    }
    // a line of source k is line n of the whole text: the header's own, or the part's, where it stood
    const auto whole_line = [&](std::size_t k, std::size_t n) -> std::size_t {
        if (parts.empty() || n <= header_lines) return n;
        return parts[k].first + (n - header_lines) - 1;
    };
    process::ProcessSpec spec;
    spec.err = process::Capture::Merge;
    spec.cwd = work;
    spec.timeout = std::chrono::minutes(30);
    bool visual = false;
    if (const auto vc = vcvars(x86)) {
        std::string list;
        for (const stdfs::path& s : sources) list += "\"" + fs::to_text(s) + "\"" + "\r\n";
        fs::write_text(work / (c_language ? "checkc.rsp" : "check.rsp"), list);
        const stdfs::path bat = work / (c_language ? "checkc.cmd" : "check.cmd");
        const std::string flags = c_language ? "/TC /std:c11" : "/std:c++17 /EHsc";
        const std::string listed = "@" + fs::to_text(work / (c_language ? "checkc.rsp" : "check.rsp"));
        fs::write_text(bat, std::format("@echo off""\r\n" "call \"{}\" >nul" "\r\n" "cl /nologo {} /utf-8 /w /bigobj /MP{} /Zs @\"{}\"" "\r\n", fs::to_text(*vc), flags, at_once, fs::to_text(work / (c_language ? "checkc.rsp" : "check.rsp"))));
        if (const std::optional<Msvc> direct = msvc(*vc, work, kept)) {
            spec.argv = {fs::to_text(direct->cl), "/nologo"};
            for (const std::string_view f : text::split(flags, ' ')) spec.argv.emplace_back(f);
            for (const std::string& f : {std::string("/utf-8"), std::string("/w"), std::string("/bigobj"), "/MP" + std::to_string(at_once), std::string("/Zs"), listed}) spec.argv.push_back(f);
            spec.env["INCLUDE"] = direct->include;
        } else {   // (as the batch file would have it, whatever it says)
            spec.argv = {"cmd", "/c", fs::to_text(bat)};
        }
        v.compiler = "Visual C++";
        visual = true;
    } else if (const auto cl = clang(); cl && !x86) {
        // (one process for a unit at a time)
        spec.argv = {fs::to_text(*cl), c_language ? "-xc" : "-std=c++17", c_language ? "-std=c11" : "-fno-rtti", "-fsyntax-only", "-w", "-ferror-limit=0", "-fms-extensions"};
        for (const stdfs::path& s : sources) spec.argv.push_back(fs::to_text(s));
        v.compiler = "clang++";
    } else {
        return v;
    }
    const process::ProcessResult r = process::run(spec);
    v.ran = true;
    v.log = std::string(reinterpret_cast<const char*>(r.out.data()), r.out.size());
    std::set<std::size_t> found;
    for (const std::string_view l : text::lines(v.log)) {
        if (const auto n = error_line(l, visual)) {
            // (the unit it names: `part3.cpp(12)`, the last name before the line)
            std::size_t k = 0;
            if (!parts.empty()) {
                const std::size_t dot = l.find(c_language ? ".c(" : ".cpp(");
                const std::size_t at = dot == std::string_view::npos ? dot : l.rfind("part", dot);
                if (at != std::string_view::npos) k = text::parse_int<std::size_t>(l.substr(at + 4, dot - at - 4), 10).value_or(0);
            }
            const std::size_t at_line = whole_line(std::min(k, parts.empty() ? std::size_t{0} : parts.size() - 1), *n);
            found.insert(at_line);
            if (v.messages.size() < 20000) {
                const std::size_t e = l.find("error ");
                v.messages.emplace_back(at_line, std::string(e == std::string_view::npos ? l : l.substr(e)));
            }
        }
        if (l.find("C1003") != std::string_view::npos || l.find("error count exceeds") != std::string_view::npos) v.complete = false;
    }
    v.error_lines.assign(found.begin(), found.end());
    // a nonzero exit with no line to name (the compiler did not run, or a linker-like failure): not known to be clean
    if (r.exit_code != 0 && v.error_lines.empty()) v.complete = false, v.unread = true;
    if (visual && says_unread(v.log)) v.unread = true;   // (one unit of several: the others' errors do not speak for it)
    return v;
}

}  // namespace

}  // namespace cb::decompile::cpp_check
