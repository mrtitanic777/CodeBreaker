// translate/backends/rust_emit.cpp -- the Rust emitter's forms and toolchain (see rust_emit.hpp).

#include "translate/backends/rust_emit.hpp"

#include <charconv>
#include <cmath>
#include <format>
#include <set>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "translate/backends/l2_kit.hpp"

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
    return l2_kit::utf8_quoted(s, [](std::uint32_t cp) { return std::format("\\u{{{:x}}}", cp); });
}

std::string rs_bytes(std::string_view s) { return l2_kit::byte_quoted(s, "b"); }

std::string float_text(double value, bool single) {
    if (std::isnan(value) || std::isinf(value)) {
        const std::string t = std::isnan(value) ? "NAN" : value > 0 ? "INFINITY" : "NEG_INFINITY";
        return std::string(single ? "f32::" : "f64::") + t;
    }
    return l2_kit::shortest_float(value, single) + (single ? "f32" : "");
}

// ---- layout ----------------------------------------------------------------------------------------------------------------

std::string join(const std::vector<std::string>& parts, std::string_view sep) { return text::join(parts, sep); }

std::string indent_of(std::size_t depth) { return std::string(depth * 4, ' '); }

// ---- the toolchain ---------------------------------------------------------------------------------------------------------

namespace {

bool re_is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec);
}

std::optional<stdfs::path> re_find(const char* env_name, const char* stem) {
#ifdef _WIN32
    const std::string exe = std::string(stem) + ".exe";
    const char* home_var = "USERPROFILE";
#else
    const std::string exe = stem;
    const char* home_var = "HOME";
#endif
    if (env_name != nullptr) {
        if (const auto env = env::get(env_name); env && re_is_file(fs::from_text(*env))) return fs::from_text(*env);
    }
    if (const auto found = tools::on_path(stem)) return found;
    if (const auto home = env::get(home_var)) {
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
    const auto keep = env::get("CB_RUST_KEEP");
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
