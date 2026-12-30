// build/tool_run.hpp -- what every compiler, linker and assembler inside this program is asked for and answers.
#pragma once

#include <cstdint>
#include <string>

namespace cb::build {

enum class Processor : std::uint8_t { i86, i386 };   // 16-bit code, 32-bit code

// What one run of a tool gathers, as if it were a program of its own.
struct ToolOutcome {
    int exit_code = 0;
    std::string out;   // what it writes to stdout
    std::string err;   // and to stderr
};

}  // namespace cb::build
