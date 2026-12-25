// translate/judge_cs_cpp_command.hpp -- `codebreaker judge-cs-cpp`: C# -> C++17 judged by running both.
//
//     codebreaker judge-cs-cpp [--cxx gcc|clang|msvc|PATH] [--keep] [--work DIR] [--l2] [FILE.cs | DIR ...]
//
// Each program (a file, or a folder of files that make one program; the default is the repo's C# corpus, tools/tests/translate/corpus/csharp,
// one program per file) goes through the whole path and is scored at each step:
//
//     lowers     the Roslyn front end lowered all of it to IR (no Unsupported node)
//     writes     the C++17 back end (backends/csharp_cpp17) wrote it (nothing declined)
//     compiles   the host C++ compiler (g++, clang++ or cl) built the C++ with the runtime, config/translate/runtime/cpp17/csrt.hpp
//     agrees     the C# program (csc and the installed runtime) and the C++ printed the same output and exited with the same code
//
// The result is a table, one row per program (the results in docs/design/translator.md, "C# to C++17"), and the exit code is 0 when every program
// agrees. --keep leaves the working folder (the Roslyn dumps, the C++, both runs' output); --l2 writes each program's IR beside it.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/cli.hpp"
#include "translate/dotnet/package.hpp"
#include "translate/host_cxx.hpp"
#include "translate/translation_score.hpp"

namespace cb::translate::judge_cs_cpp {

using host_cxx::Cxx;
using translation_score::Environment;
using translation_score::Observer;
using translation_score::Score;

// Judge one program (its files) in `work` (made new).
Score judge_program(const dotnet::Sdk& sdk, const Environment& environment, const Cxx& cxx, const std::string& name,
                    const std::vector<std::filesystem::path>& files, const std::filesystem::path& work, bool write_l2 = false);

cli::Command command(const Environment& environment);
int main(const std::vector<std::string>& args, const Environment& environment);

}  // namespace cb::translate::judge_cs_cpp
