// translate/backends/toolfind.hpp -- where the project's own copies of the proving toolchains live (toolchains/<relative>).
#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

#include "core/fs.hpp"

namespace cb::translate::backends::toolfind {

// `<toolchains>/<relative>` when it exists: CB_TOOLCHAINS first, then every folder above the current directory.
inline std::optional<std::filesystem::path> in_toolchains(std::string_view relative) {
    namespace stdfs = std::filesystem;
    std::error_code ec;
    if (const auto env = fs::get_env("CB_TOOLCHAINS")) {
        const stdfs::path p = fs::from_text(*env) / std::string(relative);
        if (stdfs::exists(p, ec)) return p;
    }
    for (stdfs::path dir = stdfs::current_path(ec); !dir.empty(); dir = dir.parent_path()) {
        const stdfs::path p = dir / "toolchains" / std::string(relative);
        if (stdfs::exists(p, ec)) return p;
        if (dir == dir.parent_path()) break;
    }
    return std::nullopt;
}

// A Windows program of the project's toolchains (`relative` names its .exe): those copies are Windows builds, so elsewhere there is none.
inline std::optional<std::filesystem::path> windows_toolchain_program(std::string_view relative) {
#ifdef _WIN32
    return in_toolchains(relative);
#else
    (void)relative;
    return std::nullopt;
#endif
}

// A program of `name` on PATH (name.exe on Windows).
inline std::optional<std::filesystem::path> on_path(std::string_view name) { return fs::which(fs::program_file(name)); }

// Visual Studio's vcvars64.bat (CB_VCVARS, else the 2026 Community install): the linkers of swiftc and ldc2 are run where it has set the environment.
inline std::filesystem::path vcvars() {
    if (const auto vc = fs::get_env("CB_VCVARS")) return fs::from_text(*vc);
    return "C:/Program Files/Microsoft Visual Studio/18/Community/VC/Auxiliary/Build/vcvars64.bat";
}

}  // namespace cb::translate::backends::toolfind
