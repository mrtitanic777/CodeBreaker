// part.cpp -- what Language.Python brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "translate/judge_py_cpp_command.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"judge-py-cpp", "judge-py-cpp [--cxx gcc|clang|msvc|PATH] [--keep] [--work DIR] [FILE.py ...]", "Python -> C++17 judged by running both: each module's run_* functions (default: the Python corpus) lowered by the Python front end, written by the L2 core's C++17 back end, compiled by the host C++ compiler and run beside CPython; a score table (lowers, writes, compiles, agrees)"},
};

void introduce(Commands& commands, const Surroundings& around) {
    commands.set(translate::judge_py_cpp::command({around.config, {}}));
}

}  // namespace

extern const Part Language_Python;
const Part Language_Python{"Language.Python", kDocs, introduce};

}  // namespace cb::parts
