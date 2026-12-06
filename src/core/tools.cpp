// core/tools.cpp -- see tools.hpp.
#include "core/tools.hpp"

#include <chrono>
#include <exception>
#include <mutex>
#include <string>
#include <system_error>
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

}  // namespace cb::tools
