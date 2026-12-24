// core/tools.cpp -- see tools.hpp.
#include "core/tools.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"

namespace cb::tools {

namespace stdfs = std::filesystem;

namespace {

bool is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec);
}

#ifdef _WIN32   // (only the Windows lookups ask)
bool is_dir(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_directory(p, ec);
}
#endif

// A path from an environment variable, when it is set and not empty.
std::optional<stdfs::path> env_path(const char* name) {
    const std::optional<std::string> v = env::get(name);
    if (!v || v->empty()) return std::nullopt;
    return fs::from_text(*v);
}

#ifdef _WIN32
// The Program Files folders (64-bit, then 32-bit), as the environment names them.
std::vector<stdfs::path> program_files() {
    std::vector<stdfs::path> out;
    for (const char* name : {"ProgramFiles", "ProgramFiles(x86)"})
        if (const auto p = env_path(name)) out.push_back(*p);
    if (out.empty()) out = {"C:/Program Files", "C:/Program Files (x86)"};
    return out;
}

// What vswhere says is the latest Visual Studio with the C++ x64 tools.
std::optional<stdfs::path> ask_vswhere() {
    for (const stdfs::path& pf : program_files()) {
        const stdfs::path vswhere = pf / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
        if (!is_file(vswhere)) continue;
        try {
            const process::ProcessResult r =
                process::run({.argv = {fs::to_text(vswhere), "-latest", "-prerelease", "-products", "*", "-requires",
                                       "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath", "-utf8"},
                              .timeout = std::chrono::seconds(20)});
            std::string out(reinterpret_cast<const char*>(r.out.data()), r.out.size());
            out = out.substr(0, out.find_first_of("\r\n"));
            while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
            if (r.ok() && !out.empty() && is_dir(fs::from_text(out))) return fs::from_text(out);
        } catch (const std::exception&) {
        }
    }
    return std::nullopt;
}

// The usual install folders, newest first, for a machine where vswhere is not there.
std::optional<stdfs::path> probe_visual_studio() {
    for (const stdfs::path& pf : program_files())
        for (const char* version : {"18", "2022"})
            for (const char* edition : {"Community", "Professional", "Enterprise", "BuildTools"}) {
                const stdfs::path root = pf / "Microsoft Visual Studio" / version / edition;
                if (is_file(root / "VC" / "Auxiliary" / "Build" / "vcvars64.bat")) return root;
            }
    return std::nullopt;
}
#endif

}  // namespace

std::optional<stdfs::path> on_path(std::string_view name) { return fs::which(fs::program_file(name)); }

std::string python_command() {
    if (const auto env = env::get("CB_PYTHON"); env && !env->empty()) return *env;
#ifndef _WIN32
    if (fs::which("python3")) return "python3";
#endif
    return "python";
}

std::optional<stdfs::path> in_toolchains(std::string_view relative) {
    std::error_code ec;
    if (const auto root = env_path("CB_TOOLCHAINS")) {
        const stdfs::path p = *root / std::string(relative);
        if (stdfs::exists(p, ec)) return p;
    }
    for (stdfs::path dir = stdfs::current_path(ec); !dir.empty(); dir = dir.parent_path()) {
        const stdfs::path p = dir / "toolchains" / std::string(relative);
        if (stdfs::exists(p, ec)) return p;
        if (dir == dir.parent_path()) break;
    }
    return std::nullopt;
}

std::optional<stdfs::path> windows_toolchain_program(std::string_view relative) {
#ifdef _WIN32
    return in_toolchains(relative);
#else
    (void)relative;
    return std::nullopt;
#endif
}

std::optional<stdfs::path> visual_studio() {
    if (const auto set = env_path("CB_VISUAL_STUDIO")) return set;
#ifdef _WIN32
    static std::once_flag once;
    static std::optional<stdfs::path> found;
    std::call_once(once, [] {
        found = ask_vswhere();
        if (!found) found = probe_visual_studio();
    });
    return found;
#else
    return std::nullopt;
#endif
}

std::optional<stdfs::path> vcvars64() {
    if (const auto set = env_path("CB_VCVARS")) return set;
    const auto vs = visual_studio();
    if (!vs) return std::nullopt;
    const stdfs::path bat = *vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
    if (!is_file(bat)) return std::nullopt;
    return bat;
}

std::optional<stdfs::path> visual_studio_llvm(std::string_view name) {
    const auto vs = visual_studio();
    if (!vs) return std::nullopt;
    const stdfs::path exe = *vs / "VC" / "Tools" / "Llvm" / "x64" / "bin" / (std::string(name) + ".exe");
    if (!is_file(exe)) return std::nullopt;
    return exe;
}

std::optional<stdfs::path> clang(std::string_view name) {
    if (name == "clang") {
        if (const auto set = env_path("CB_CLANG")) return set;
    } else if (name == "clang++") {
        if (const auto set = env_path("CB_CLANGXX")) return set;
    }
    if (const auto vs = visual_studio_llvm(name)) return vs;
    return on_path(name);
}

std::optional<stdfs::path> msys2() {
    if (const auto set = env_path("CB_MSYS2")) return set;
#ifdef _WIN32
    if (const auto own = in_toolchains("msys2"); own && is_dir(*own)) return own;
    if (is_dir("C:/msys64")) return stdfs::path("C:/msys64");
#endif
    return std::nullopt;
}

// ---- the proving compilers -------------------------------------------------------------------------------------------------------------

namespace {

// Every file `pattern` names under `root` (a `*` segment is each folder there, in name order).
void glob(const stdfs::path& root, const std::vector<std::string>& segments, std::size_t at, std::vector<stdfs::path>& out) {
    if (at == segments.size()) {
        if (is_file(root)) out.push_back(root);
        return;
    }
    if (segments[at] != "*") {
        glob(root / segments[at], segments, at + 1, out);
        return;
    }
    std::vector<stdfs::path> dirs;
    std::error_code ec;
    for (stdfs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (it->is_directory(ec2)) dirs.push_back(it->path());
    }
    std::sort(dirs.begin(), dirs.end());
    for (const stdfs::path& d : dirs) glob(d, segments, at + 1, out);
}

std::optional<stdfs::path> first_match(const stdfs::path& root, std::string_view pattern) {
    std::vector<std::string> segments;
    for (std::size_t start = 0; start <= pattern.size();) {
        const std::size_t slash = std::min(pattern.find('/', start), pattern.size());
        if (slash > start) segments.emplace_back(pattern.substr(start, slash - start));
        start = slash + 1;
    }
    std::vector<stdfs::path> found;
    glob(root, segments, 0, found);
    if (found.empty()) return std::nullopt;
    return found.front();
}

// The toolchains/ folders in_toolchains looks in, in its order.
std::vector<stdfs::path> toolchain_roots() {
    std::vector<stdfs::path> out;
    if (const auto root = env_path("CB_TOOLCHAINS")) out.push_back(*root);
    std::error_code ec;
    for (stdfs::path dir = stdfs::current_path(ec); !ec && !dir.empty(); dir = dir.parent_path()) {
        out.push_back(dir / "toolchains");
        if (dir == dir.parent_path()) break;
    }
    return out;
}

std::optional<stdfs::path> in_toolchain_roots(std::string_view pattern) {
    for (const stdfs::path& root : toolchain_roots())
        if (auto p = first_match(root, pattern)) return p;
    return std::nullopt;
}

std::optional<stdfs::path> step(const Where& w) {
    switch (w.kind) {
    case Where::Kind::variable:
        if (const auto p = env_path(w.what.c_str()); p && is_file(*p)) return p;
        return std::nullopt;
    case Where::Kind::toolchains: return in_toolchain_roots(w.what);
    case Where::Kind::windows_toolchains:
#ifdef _WIN32
        return in_toolchain_roots(w.what);
#else
        return std::nullopt;
#endif
    case Where::Kind::path_file: return fs::which(w.what);
    case Where::Kind::path_program: return on_path(w.what);
    case Where::Kind::fixed: {
        const std::size_t slash = w.what.find('/');
        if (slash == std::string::npos) return std::nullopt;
        return first_match(fs::from_text(w.what.substr(0, slash + 1)), std::string_view(w.what).substr(slash + 1));
    }
    case Where::Kind::home: {
#ifdef _WIN32
        const auto home = env_path("USERPROFILE");
#else
        const auto home = env_path("HOME");
#endif
        if (!home) return std::nullopt;
        return first_match(*home, w.what);
    }
    case Where::Kind::visual_studio_llvm: return visual_studio_llvm(w.what);
    }
    return std::nullopt;
}

Where variable(std::string v) { return {Where::Kind::variable, std::move(v)}; }
Where toolchains(std::string p) { return {Where::Kind::toolchains, std::move(p)}; }
Where windows_toolchains(std::string p) { return {Where::Kind::windows_toolchains, std::move(p)}; }
Where path_file(std::string n) { return {Where::Kind::path_file, std::move(n)}; }
Where path_program(std::string n) { return {Where::Kind::path_program, std::move(n)}; }
Where fixed(std::string p) { return {Where::Kind::fixed, std::move(p)}; }
Where home(std::string p) { return {Where::Kind::home, std::move(p)}; }
Where vs_llvm(std::string n) { return {Where::Kind::visual_studio_llvm, std::move(n)}; }

}  // namespace

std::optional<stdfs::path> find(const std::vector<Where>& order) {
    for (const Where& w : order)
        if (auto p = step(w)) return p;
    return std::nullopt;
}

const std::vector<ProgramSpec>& programs() {
    static const std::vector<ProgramSpec> table = {
        {Program::go, "go",
         {variable("CB_GO"), path_program("go"), fixed("C:/Program Files/Go/bin/" + exe_name("go")), fixed("/usr/local/go/bin/go"),
          fixed("/usr/lib/go/bin/go")}},
        {Program::rustc, "rustc", {variable("CB_RUSTC"), path_program("rustc"), home(".cargo/bin/" + exe_name("rustc"))}},
        {Program::rustfmt, "rustfmt", {path_program("rustfmt"), home(".cargo/bin/" + exe_name("rustfmt"))}},
        {Program::ldc2, "ldc2", {variable("CB_LDC2"), windows_toolchains("ldc/bin/ldc2.exe"), path_program("ldc2")}},
        {Program::swiftc, "swiftc",
         {variable("CB_SWIFTC"), windows_toolchains("swift/LocalApp/Programs/Swift/Toolchains/*/usr/bin/swiftc.exe"), path_program("swiftc")}},
        // (the .bat first: the bare name is a shell script there)
        {Program::kotlinc, "kotlinc",
         {variable("CB_KOTLINC"), path_file("kotlinc.bat"), path_file("kotlinc.exe"), path_file("kotlinc"),
          toolchains("kotlin/kotlinc/bin/kotlinc.bat")}},
        {Program::scalac, "scalac",
         {variable("CB_SCALAC"), path_file("scalac.bat"), path_file("scalac.exe"), path_file("scalac"), toolchains("scala/*/bin/scalac.bat")}},
        {Program::fpc, "fpc",
         {variable("CB_FPC"), path_program("fpc"), toolchains("fpc/bin/*/fpc.exe"), fixed("C:/FPC/*/bin/*/fpc.exe"),
          fixed("C:/lazarus/fpc/*/bin/*/fpc.exe")}},
        {Program::vb6, "vb6",
         {variable("CB_VB6"), fixed("C:/Program Files (x86)/Microsoft Visual Studio/VB98/VB6.EXE"),
          fixed("C:/Program Files/Microsoft Visual Studio/VB98/VB6.EXE")}},
        // (MSYS2's clang first after the variable: the Objective-C runtime it links is MSYS2's)
        {Program::mingw_clang, "clang",
         {variable("CB_CLANG"), windows_toolchains("msys2/mingw64/bin/clang.exe"), path_program("clang"), vs_llvm("clang")}},
        {Program::gfortran, "gfortran", {variable("CB_GFORTRAN"), windows_toolchains("msys2/mingw64/bin/gfortran.exe"), path_program("gfortran")}},
        {Program::gnatmake, "gnatmake", {variable("CB_GNATMAKE"), windows_toolchains("msys2/mingw64/bin/gnatmake.exe"), path_program("gnatmake")}},
        {Program::zig, "zig", {variable("CB_ZIG"), windows_toolchains("zig/zig.exe"), path_program("zig")}},
    };
    return table;
}

const ProgramSpec& spec(Program program) { return programs()[static_cast<std::size_t>(program)]; }

const ProgramSpec* spec_named(std::string_view id) {
    for (const ProgramSpec& s : programs())
        if (s.id == id) return &s;
    return nullptr;
}

std::optional<stdfs::path> find(Program program) { return find(spec(program).order); }

}  // namespace cb::tools
