// translate/host_cxx.hpp -- this computer's own C++ compiler, which builds a program that was translated to C++ so that it can be run and judged.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cb::translate::host_cxx {

// The host C++ compiler the generated program is built with.
enum class Compiler { Gcc, Clang, Msvc };
struct Cxx {
    Compiler kind = Compiler::Gcc;
    std::filesystem::path exe;   // empty for Msvc: found through Visual Studio's vcvars64.bat
};
// `want`: "gcc", "clang", "msvc", a path to a compiler, or empty (the first the machine has, in that order). nullopt: none.
std::optional<Cxx> find_cxx(const std::string& want);

// Build one C++ source (with the translator's runtime folder on the include path) into `exe`; `log` is the compiler's output.
// false: it did not compile.
bool build_program(const Cxx& cxx, const std::filesystem::path& runtime, const std::filesystem::path& source, const std::filesystem::path& exe, std::string& log);

// Build the sources of one program, written under `root` (which, like `runtime`, is on the include path), into `exe`: one compiler process for
// each source, up to `jobs` at once, then the link. `log` is the compiler's output. false: it did not build.
bool build_sources(const Cxx& cxx, const std::filesystem::path& runtime, const std::filesystem::path& root, const std::vector<std::filesystem::path>& sources,
                   const std::filesystem::path& exe, std::string& log, unsigned jobs = 8);

}  // namespace cb::translate::host_cxx
