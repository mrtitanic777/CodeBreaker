// part.cpp -- what Language.CSharp brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "translate/judge_cs_cpp_command.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"judge-cs-cpp", "judge-cs-cpp [--cxx gcc|clang|msvc|PATH] [--keep] [--work DIR] [--l2] [FILE.cs|DIR ...]", "C# -> C++17 judged by running both: each program (default: the C# corpus) lowered by the Roslyn front end, written by the C++17 back end, compiled by the host C++ compiler and run beside the C# program; a score table (lowers, writes, compiles, agrees)"},
};

void introduce(Commands& commands, const Surroundings& around) {
    commands.set(translate::judge_cs_cpp::command({around.config, {}}));
}

}  // namespace

extern const Part Language_CSharp;
const Part Language_CSharp{"Language.CSharp", kDocs, introduce};

}  // namespace cb::parts
