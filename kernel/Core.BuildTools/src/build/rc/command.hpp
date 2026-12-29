// One run of the resource compiler, called as makefiles call Microsoft's RC.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "build/rc/preprocess.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

struct Host {
    ReadFile read;                                                      // by the name as it was given
    std::function<bool(const std::string& name, ByteView bytes)> write;
    std::vector<std::string> folders;                                   // of the variable INCLUDE
};

struct Ran {
    int exit_code = 0;
    std::string out;
};

Ran run_command(const std::vector<std::string>& arguments, bool is_32, const Host& host);

}  // namespace cb::build::rc
