// build/run_result.hpp -- what one run of a compiler, a linker or an assembler inside this process gives.
#pragma once

#include <string>

namespace cb::build::tools {

struct Run {
    int exit_code = 0;
    std::string out;   // what the program writes to stdout
    std::string err;   // and to stderr
};

}  // namespace cb::build::tools
