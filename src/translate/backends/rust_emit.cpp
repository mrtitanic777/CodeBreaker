// translate/backends/rust_emit.cpp -- the Rust emitter's forms and toolchain (see rust_emit.hpp).

#include "translate/backends/rust_emit.hpp"

#include <charconv>
#include <cmath>
#include <format>
#include <set>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"

namespace cb::translate::backends::rust_emit {

namespace stdfs = std::filesystem;

// ---- names -----------------------------------------------------------------------------------------------------------------

bool is_keyword(std::string_view word) {
    static const std::set<std::string_view> list = {
        "as", "break", "const", "continue", "crate", "else", "enum", "extern", "false", "fn", "for", "if", "impl", "in", "let", "loop", "match", "mod", "move",
        "mut", "pub", "ref", "return", "self", "Self", "static", "struct", "super", "trait", "true", "type", "unsafe", "use", "where", "while", "async", "await",
        "dyn", "abstract", "become", "box", "do", "final", "macro", "override", "priv", "typeof", "unsized", "virtual", "yield", "try", "gen", "union"};
    return list.contains(word);
}

std::string member_ident(std::string_view name) {
    std::string out;
    for (const char c : name) out.push_back(c == '$' ? '_' : c);
    if (is_keyword(out)) out.push_back('_');
    return out;
}

std::string label(std::string_view source_name) {
    std::string out = "l_";
    for (const char c : source_name) out.push_back((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ? c : '_');
    return out;
}

// ---- literals --------------------------------------------------------------------------------------------------------------

std::string rs_string(std::string_view s) {
    std::string out = "\"";
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC2 ? 2 : 0;
        if (len == 0 || i + len > s.size()) throw Decline("a string that is not valid text");
        std::uint32_t cp = len == 1 ? c : c & (0xFFu >> (len + 1));
        for (std::size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) throw Decline("a string that is not valid text");
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) throw Decline("a string with a lone surrogate");
        i += len;
        switch (cp) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (cp < 0x20 || cp == 0x7F) out += std::format("\\u{{{:x}}}", cp);
                else out.append(s.substr(i - len, len));
        }
    }
    out += '"';
    return out;
}

std::string rs_bytes(std::string_view s) {
    // the front end keeps a C string's bytes one to a character (latin-1, as UTF-8): read each character back as a byte
    std::string out = "b\"";
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp = c;
        std::size_t len = 1;
        if (c >= 0xC2 && c < 0xE0 && i + 1 < s.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            len = 2;
        } else if (c >= 0x80) {
            throw Decline("a string literal that is not bytes");
        }
        i += len;
        switch (cp) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (cp < 0x20 || cp >= 0x7F) out += std::format("\\x{:02x}", cp);
                else out.push_back(static_cast<char>(cp));
        }
    }
    out += '"';
    return out;
}

std::string float_text(double value, bool single) {
    if (std::isnan(value) || std::isinf(value)) {
        const std::string t = std::isnan(value) ? "NAN" : value > 0 ? "INFINITY" : "NEG_INFINITY";
        return std::string(single ? "f32::" : "f64::") + t;
    }
    char buf[64];
    const auto res = single ? std::to_chars(buf, buf + sizeof buf, static_cast<float>(value)) : std::to_chars(buf, buf + sizeof buf, value);
    std::string s(buf, res.ptr);
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos) s += ".0";
    if (single) s += "f32";
    return s;
}

// ---- layout ----------------------------------------------------------------------------------------------------------------

std::string join(const std::vector<std::string>& parts, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out += sep;
        out += parts[i];
    }
    return out;
}

std::string indent_of(std::size_t depth) { return std::string(depth * 4, ' '); }

// ---- the toolchain ---------------------------------------------------------------------------------------------------------

namespace {

bool re_is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec);
}

std::optional<stdfs::path> re_find(const char* env_name, const char* stem) {
#ifdef _WIN32
    constexpr char kSeparator = ';';
    const std::string exe = std::string(stem) + ".exe";
    const char* home_var = "USERPROFILE";
#else
    constexpr char kSeparator = ':';
    const std::string exe = stem;
    const char* home_var = "HOME";
#endif
    if (env_name != nullptr) {
        if (const auto env = fs::get_env(env_name); env && re_is_file(fs::from_text(*env))) return fs::from_text(*env);
    }
    if (const auto path_var = fs::get_env("PATH")) {
        for (const std::string_view dir : text::split(*path_var, kSeparator)) {
            if (!dir.empty() && re_is_file(fs::from_text(dir) / exe)) return fs::from_text(dir) / exe;
        }
    }
    if (const auto home = fs::get_env(home_var)) {
        const stdfs::path cargo = fs::from_text(*home) / ".cargo" / "bin" / exe;
        if (re_is_file(cargo)) return cargo;
    }
    return std::nullopt;
}

}  // namespace

std::optional<stdfs::path> find_rustc() { return re_find("CB_RUSTC", "rustc"); }
std::optional<stdfs::path> find_rustfmt() { return re_find(nullptr, "rustfmt"); }

Built build(const Package& package, const stdfs::path& out, const BuildOptions& options) {
    const stdfs::path src = out / "program.rs";
    const stdfs::path exe = out / "program.exe";
    fs::make_dirs(out / "runtime");
    fs::write_text(src, package.text);
    if (!package.runtime_file.empty()) fs::write_text(out / "runtime" / package.runtime_file, fs::read_text(package.runtime_dir / package.runtime_file));
    const auto keep = fs::get_env("CB_RUST_KEEP");
    if (keep) {
        fs::make_dirs(fs::from_text(*keep));
        fs::write_text(fs::from_text(*keep) / "program.rs", package.text);
    }
    const std::optional<stdfs::path> rustc = options.compiler ? options.compiler : find_rustc();
    if (!rustc) return {std::nullopt, "does not compile: there is no rustc"};
    if (options.format) {   // (a tidy source file for whoever reads it; a failure here is no matter)
        if (const auto rustfmt = find_rustfmt()) {
            process::ProcessSpec spec;
            spec.argv = {fs::to_text(*rustfmt), "--edition", "2021", fs::to_text(src)};
            spec.err = process::Capture::Merge;
            spec.timeout = std::chrono::seconds(60);
            try {
                (void)process::run(spec);
            } catch (const ToolError&) {
            }
        }
    }
    process::ProcessSpec spec;
    spec.argv.push_back(fs::to_text(*rustc));
    for (const char* flag : {"--edition", "2021", "-O", "-C", "debuginfo=0", "-A", "warnings"}) {
        if (options.deny_warnings && std::string_view(flag) == "-A") {
            spec.argv.emplace_back("-D");
            continue;
        }
        spec.argv.emplace_back(flag);
    }
    for (const std::string& arg : {fs::to_text(src), std::string("-o"), fs::to_text(exe)}) spec.argv.push_back(arg);
    spec.err = process::Capture::Merge;
    spec.timeout = options.timeout;
    process::ProcessResult ran;
    try {
        ran = process::run(spec);
    } catch (const ToolError& e) {   // no compiler to run
        return {std::nullopt, std::string("does not compile: ") + e.what()};
    }
    if (ran.timed_out) return {std::nullopt, "does not compile: rustc did not finish"};
    if (ran.exit_code != 0) {
        const std::string log = text::sanitize_utf8(as_text(ran.out));
        if (keep) fs::write_text(fs::from_text(*keep) / "rustc.log", log);
        std::string first = log.substr(0, 300);
        for (const std::string_view line : text::lines(log)) {
            if (line.starts_with("error")) {
                first = std::string(line);
                break;
            }
        }
        return {std::nullopt, "does not compile: " + first.substr(0, 400)};
    }
    return {exe, ""};
}

}  // namespace cb::translate::backends::rust_emit
