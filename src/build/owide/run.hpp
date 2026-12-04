// build/owide/run.hpp -- what one run of an OpenWatcom tool (wcc, wcc386, wlink) gathers: x86cc::Run and x86link::Run.
#pragma once

#include <string>

namespace cb::build::owide {

struct Run {
    int exit_code = 0;
    std::string out;   // what the program writes to stdout
    std::string err;   // and to stderr
};

}  // namespace cb::build::owide
