// core/tools.hpp -- where the outside programs CodeBreaker starts are: the one place that knows.
//
// Every lookup has the same order: the environment variable that names it, then the copy in the checkout's toolchains/ folder,
// then the machine's install (Visual Studio through vswhere, MSYS2 in its usual folder), then the PATH. Nothing here holds a
// machine's own path: a Visual Studio is found whatever its version or edition, and a folder that is not there is not returned.
//
//     if (const auto cl = cb::tools::clang()) ...          // CB_CLANG, Visual Studio's LLVM, then clang on the PATH
//     const auto bat = cb::tools::vcvars64();              // CB_VCVARS, then the latest Visual Studio's
//     cb::tools::in_toolchains("ldc/bin/ldc2.exe");        // CB_TOOLCHAINS, then toolchains/ above the current folder
//
// Visual Studio, vcvars and MSYS2 exist on Windows only: elsewhere they are nullopt (the PATH lookups work everywhere).
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cb::tools {

// The file name of a program on this machine: `stem` with .exe on Windows, `stem` alone elsewhere (exe_name("javac")).
inline std::string exe_name(std::string_view stem) {
#ifdef _WIN32
    return std::string(stem) + ".exe";
#else
    return std::string(stem);
#endif
}

// A program of `name` on the PATH (name.exe on Windows).
std::optional<std::filesystem::path> on_path(std::string_view name);

// `<toolchains>/<relative>` when it exists: CB_TOOLCHAINS first, then the toolchains/ folder of every folder above the current one.
std::optional<std::filesystem::path> in_toolchains(std::string_view relative);

// A Windows program of the checkout's toolchains (`relative` names its .exe): those copies are Windows builds, so elsewhere there is none.
std::optional<std::filesystem::path> windows_toolchain_program(std::string_view relative);

// The installation folder of the latest Visual Studio with the C++ x64 tools: CB_VISUAL_STUDIO, else what vswhere says (asked
// once), else the first of versions 18 and 2022 (Community, Professional, Enterprise, BuildTools) that is there.
std::optional<std::filesystem::path> visual_studio();

// Visual Studio's vcvars64.bat: CB_VCVARS, else the one of visual_studio().
std::optional<std::filesystem::path> vcvars64();

// A program of Visual Studio's LLVM (`name` without .exe: "clang", "clang++", "clang-cl", "lld-link").
std::optional<std::filesystem::path> visual_studio_llvm(std::string_view name);

// clang (or clang++ with `name`): CB_CLANG for "clang" (CB_CLANGXX for "clang++"), then Visual Studio's LLVM, then the PATH.
std::optional<std::filesystem::path> clang(std::string_view name = "clang");

// The MSYS2 root: CB_MSYS2, then toolchains/msys2, then C:/msys64.
std::optional<std::filesystem::path> msys2();

}  // namespace cb::tools
