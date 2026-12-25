// core/tools.hpp -- where the outside programs CodeBreaker starts are: the one place that knows.
//
// Every lookup has the same order: the environment variable that names it, then the copy in the checkout's toolchains/ folder,
// then the machine's install (Visual Studio through vswhere, MSYS2 in its usual folder), then the PATH. Nothing here holds a
// machine's own path: a Visual Studio is found whatever its version or edition, and a folder that is not there is not returned.
//
//     if (const auto cl = cb::tools::clang()) ...          // CB_CLANG, Visual Studio's LLVM, then clang on the PATH
//     const auto bat = cb::tools::vcvars64();              // CB_VCVARS, then the latest Visual Studio's
//     cb::tools::in_toolchains("ldc/bin/ldc2.exe");        // CB_TOOLCHAINS, then toolchains/ above the current folder or the program
//     cb::tools::find(cb::tools::Program::ldc2);           // a proving compiler, searched in its own order (programs())
//
// Visual Studio, vcvars and MSYS2 exist on Windows only: elsewhere they are nullopt (the PATH lookups work everywhere).
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// The Python the judges run the original module with: CB_PYTHON, else python on Windows, python3 elsewhere when it is on PATH
// (else python).
std::string python_command();

// `<toolchains>/<relative>` when it exists: CB_TOOLCHAINS first, then the toolchains/ folder of every folder above
// the current one, then of every folder above the running program.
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

// ---- the proving compilers ---------------------------------------------------------------------------------------------------------------
//
// Each program the translation lanes build or run their output with is searched in an order of its own (an environment variable,
// the checkout's toolchains/ copy, the PATH, a usual install folder, in whatever order suits it): programs() holds every order,
// find() walks one. In a pattern, a `*` folder stands for each folder there, in name order ("scala/*/bin/scalac.bat").

// One step of a search.
struct Where {
    enum class Kind {
        variable,            // the file an environment variable names (what: the variable)
        toolchains,          // a pattern under the checkout's toolchains/ folders (in_toolchains' roots)
        windows_toolchains,  // the same, on Windows only (the toolchains' copies of Windows programs)
        path_file,           // `what` on the PATH, as named ("kotlinc.bat")
        path_program,        // the program `what` on the PATH (what.exe on Windows)
        fixed,               // an absolute pattern ("C:/FPC/*/bin/*/fpc.exe")
        home,                // a pattern under the user's folder (USERPROFILE on Windows, HOME elsewhere)
        visual_studio_llvm,  // Visual Studio's LLVM program `what`
    };
    Kind kind;
    std::string what;
};

// The first file the steps find, in order; nullopt when none does.
std::optional<std::filesystem::path> find(const std::vector<Where>& order);

enum class Program { go, rustc, rustfmt, ldc2, swiftc, kotlinc, scalac, fpc, vb6, mingw_clang, gfortran, gnatmake, zig };

struct ProgramSpec {
    Program program;
    std::string_view id;       // the name the capability table and the conform suite use ("ldc2", "clang" for mingw_clang)
    std::vector<Where> order;
};

// Every proving program with its search, in Program's order.
const std::vector<ProgramSpec>& programs();

// The spec of a program, or of the one named `id` (nullptr when none is).
const ProgramSpec& spec(Program program);
const ProgramSpec* spec_named(std::string_view id);

// The program, searched in its order.
std::optional<std::filesystem::path> find(Program program);

}  // namespace cb::tools
