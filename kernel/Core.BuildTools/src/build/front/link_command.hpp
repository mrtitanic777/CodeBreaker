// What cl hands the linker of Windows' 32-bit programs, said in the words of the linker inside the kernel (build/tools.hpp).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/command_line.hpp"
#include "build/front/preprocessor.hpp"

namespace cb::build::front {

struct LinkPlan {
    std::vector<std::string> directives;    // one a line
    std::string program;                    // the file that is made
    std::string import_library;             // of a library with exports: made from what the linker lists in `import_list`
    std::string import_list;
    std::vector<std::string> said;          // errors: nothing is linked
};

// `objects`: the files of command.link.pieces, in their order. `folders`: where libraries are looked for (LIB).
LinkPlan plan_link(const CommandLine& command, const std::vector<std::string>& objects, const std::vector<std::string>& folders, const ReadFile& read);

// The library a program that uses a DLL is linked with, from the linker's list of its exports (lines ++'_name'.'file.dll'..'name').
// Empty when there is no export.
std::vector<std::uint8_t> import_library(std::string_view list);

}  // namespace cb::build::front
