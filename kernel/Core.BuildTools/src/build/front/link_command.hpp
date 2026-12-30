// What cl hands the linker of Windows' 32-bit programs, said in the words of the linker inside the kernel (build/tools.hpp).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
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
    std::vector<std::string> warnings;
    bool is_one_segment = false;            // a .com file: nothing in it may name a segment
    bool has_debug_information = false;     // the linker puts it in; it is to be packed (code_view_packing.hpp)
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> files;       // more objects the directives name: in memory
};

// `objects`: the files of command.link.pieces, in their order. `folders`: where libraries are looked for (LIB).
LinkPlan plan_link(const CommandLine& command, const std::vector<std::string>& objects, const std::vector<std::string>& folders, const ReadFile& read);

// ... of 16 bits (link_command16.cpp): for DOS or for Windows, as the switches, the definition file and the libraries say.
LinkPlan plan_link16(const CommandLine& command, const std::vector<std::string>& objects, const std::vector<std::string>& folders, const ReadFile& read);

// The words of a definition file, line by line: "..." and '...' are one, `=` hangs on what stands beside it, and ; begins a comment.
std::vector<std::vector<std::string>> lines_of_definitions(std::string_view text);

// A definition file's DESCRIPTION: what stands between the first ' and the last, or all of the line up to a comment, " with it.
std::string description_of(std::string_view definitions);

// The library a program that uses a DLL is linked with, from the linker's list of its exports (lines ++'_name'.'file.dll'..'name').
// Empty when there is no export.
std::vector<std::uint8_t> import_library(std::string_view list, int version);

}  // namespace cb::build::front
