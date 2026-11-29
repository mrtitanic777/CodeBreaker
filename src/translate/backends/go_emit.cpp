// translate/backends/go_emit.cpp -- the Go emitter's forms and toolchain (see go_emit.hpp).

#include "translate/backends/go_emit.hpp"

#include <charconv>
#include <format>
#include <set>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"

namespace cb::translate::backends::go_emit {

namespace stdfs = std::filesystem;

std::string wrap(const std::string& text, int prec, int min_prec) { return prec >= min_prec ? text : "(" + text + ")"; }

// ---- names -----------------------------------------------------------------------------------------------------------------

namespace {

const std::set<std::string_view>& go_keywords() {
    static const std::set<std::string_view> list = {"break", "default", "func", "interface", "select", "case", "defer", "go", "map", "struct", "chan", "else", "goto",
                                                    "package", "switch", "const", "fallthrough", "if", "range", "type", "continue", "for", "import", "return", "var"};
    return list;
}

}  // namespace

std::string field_ident(std::string_view name) {
    std::string out;
    for (const char c : name) out.push_back(c == '$' ? '_' : c);
    if (go_keywords().contains(out) || out == "self" || out == "_") out.push_back('_');
    return out;
}

std::string ident(std::string_view name) {
    static const std::set<std::string_view> reserved = {"any", "bool", "byte", "cap", "clear", "close", "complex", "copy", "delete", "error", "false", "float32", "float64", "imag",
                                                        "int", "int8", "int16", "int32", "int64", "iota", "len", "make", "max", "min", "new", "nil", "panic", "print", "println",
                                                        "real", "recover", "rune", "string", "true", "uint", "uint8", "uint16", "uint32", "uint64", "uintptr", "append",
                                                        "jrt", "crt", "fmt", "os", "math", "this", "self", "main", "init", "flow", "retv", "ex", "ok", "_"};
    std::string out = field_ident(name);
    if (reserved.contains(out)) out.push_back('_');
    return out;
}

std::string capital(std::string_view name) {
    std::string out = field_ident(name);
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

std::string type_name(std::string_view name) {
    std::string out;
    for (const char c : name) out.push_back((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80 ? c : '_');
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) out.insert(out.begin(), 'T');
    return out;
}

// ---- literals --------------------------------------------------------------------------------------------------------------

std::string go_string(std::string_view s) {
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
                if (cp < 0x20 || cp == 0x7F) out += std::format("\\x{:02x}", cp);
                else out.append(s.substr(i - len, len));
        }
    }
    out += '"';
    return out;
}

std::string go_bytes(std::string_view s) {
    // the front end keeps a C string's bytes one to a character (latin-1, as UTF-8): read each character back as a byte
    std::string out = "\"";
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
    char buf[64];
    const auto res = single ? std::to_chars(buf, buf + sizeof buf, static_cast<float>(value)) : std::to_chars(buf, buf + sizeof buf, value);
    std::string s(buf, res.ptr);
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos) s += ".0";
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

std::string indent_of(std::size_t depth) { return std::string(depth, '\t'); }

// ---- the toolchain ---------------------------------------------------------------------------------------------------------

std::optional<stdfs::path> find_go() {
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
#ifdef _WIN32
    constexpr char kSeparator = ';';
    const char* exe = "go.exe";
#else
    constexpr char kSeparator = ':';
    const char* exe = "go";
#endif
    if (const auto env = fs::get_env("CB_GO"); env && is_file(fs::from_text(*env))) return fs::from_text(*env);
    if (const auto path_var = fs::get_env("PATH")) {
        for (const std::string_view dir : text::split(*path_var, kSeparator)) {
            if (!dir.empty() && is_file(fs::from_text(dir) / exe)) return fs::from_text(dir) / exe;
        }
    }
    for (const char* home : {"C:/Program Files/Go/bin", "/usr/local/go/bin", "/usr/lib/go/bin"}) {
        if (is_file(fs::from_text(home) / exe)) return fs::from_text(home) / exe;
    }
    return std::nullopt;
}

namespace {

// The first error line of the compiler's log (Go's are `file:line:col: message`).
std::string first_error(const std::string& log) {
    for (const std::string_view line : text::lines(log)) {
        if (line.find(".go:") != std::string_view::npos) return std::string(line);
    }
    return log.substr(0, 300);
}

}  // namespace

Built build(const Package& package, const stdfs::path& out, const BuildOptions& options) {
    const stdfs::path exe = out / "program.exe";
    fs::make_dirs(out / package.runtime_package);
    fs::write_text(out / "program.go", package.text);
    fs::write_text(out / "go.mod", "module " + package.module + "\n\ngo 1.21\n");
    for (const stdfs::directory_entry& e : stdfs::directory_iterator(package.runtime_dir)) {
        if (e.path().extension() == ".go") fs::write_text(out / package.runtime_package / e.path().filename(), fs::read_text(e.path()));
    }
    const auto keep = fs::get_env("CB_GO_KEEP");
    if (keep) {
        fs::make_dirs(fs::from_text(*keep));
        fs::write_text(fs::from_text(*keep) / "program.go", package.text);
    }
    const std::optional<stdfs::path> go = options.compiler ? options.compiler : find_go();
    if (!go) return {std::nullopt, "does not compile: there is no go"};
    const auto run_go = [&](std::vector<std::string> args, process::ProcessResult& ran) -> std::string {
        process::ProcessSpec spec;
        spec.argv.push_back(fs::to_text(*go));
        for (std::string& a : args) spec.argv.push_back(std::move(a));
        spec.cwd = out;
        spec.env["GOFLAGS"] = "-mod=mod";
        spec.env["GOPROXY"] = "off";
        spec.env["GOTOOLCHAIN"] = "local";
        spec.env["CGO_ENABLED"] = "0";
        spec.err = process::Capture::Merge;
        spec.timeout = std::chrono::duration_cast<std::chrono::milliseconds>(options.timeout);
        try {
            ran = process::run(spec);
        } catch (const ToolError& e) {   // no compiler to run
            return std::string("does not compile: ") + e.what();
        }
        if (ran.timed_out) return "does not compile: go did not finish";
        return {};
    };
    process::ProcessResult formatted;   // (a tidy source file for whoever reads it; a failure here is no matter)
    (void)run_go({"fmt", "./..."}, formatted);
    process::ProcessResult built;
    if (const std::string err = run_go({"build", "-o", fs::to_text(exe), "."}, built); !err.empty()) return {std::nullopt, err};
    if (built.exit_code != 0) {
        const std::string log = text::sanitize_utf8(as_text(built.out));
        if (keep) fs::write_text(fs::from_text(*keep) / "go.log", log);
        return {std::nullopt, "does not compile: " + first_error(log).substr(0, 400)};
    }
    return {exe, ""};
}

}  // namespace cb::translate::backends::go_emit
