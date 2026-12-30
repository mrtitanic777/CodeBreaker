// build/c_library.hpp -- WinCompiler's own C library (config/clib), for a program that brings none: its headers, as they are built into this program.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cb::build::c_library {

struct File {
    std::string name;             // as #include has it: "stdio.h", "sys/stat.h"
    std::string_view text;
};
const std::vector<File>& headers();

}  // namespace cb::build::c_library
