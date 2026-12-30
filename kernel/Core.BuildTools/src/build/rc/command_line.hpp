// The command line of Microsoft's RC: that of 1.52c for 16 bits and that of 2.0 for 32.
#pragma once

#include <string>
#include <vector>

#include "build/rc/bind.hpp"
#include "build/rc/options.hpp"

namespace cb::build::rc {

struct CommandLine {
    Options options;
    std::string script;                     // NAME.rc, or in 16 bits a NAME.res that is only to be bound
    std::string res;                        // what is made
    std::string program;                    // 16 bits: what the resources go into; empty with -r
    std::vector<std::string> definitions;
    std::vector<std::string> folders;       // of -i
    bool ignores_include = false;           // -x: the variable INCLUDE does not count
    bool is_verbose = false;
    bool is_bound_only = false;             // the .res is there already
    Binding binding;
    std::string warning;
    // When nothing is to be compiled: what to say, and the exit code.
    std::string said;
    int exit_code = 0;
};

CommandLine parse_command_line(const std::vector<std::string>& arguments, bool is_32);

}  // namespace cb::build::rc
