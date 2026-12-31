// What cl hands the linker of Windows' 32-bit programs, said in the words of the linker inside the kernel (build/tools.hpp).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/front/command_line.hpp"
#include "build/front/dll_exports.hpp"
#include "build/front/preprocessor.hpp"

namespace cb::build::front {

struct LinkPlan {
    std::vector<std::string> directives;    // one a line
    std::string program;                    // the file that is made
    std::string import_library;             // of a library with exports: made from what the linker lists in `import_list` (link_exports.hpp)
    std::string import_list;
    std::string exports_file;               // the .exp file that is made with it
    DllExports exports;                     // both of them, but for the exports themselves
    bool has_definitions = false;           // both are made even when nothing is exported
    std::string used_exports;               // the .exp file that was among the objects: nothing of the three above is made
    std::string differs;                    // a warning that comes when they were made
    std::string order_file;                 // /ORDER
    std::vector<std::string> said;          // errors: nothing is linked
    std::vector<std::string> warnings;
    bool is_one_segment = false;            // a .com file: nothing in it may name a segment
    bool is_for_windows = false;            // (of 16 bits)
    bool has_stack_size = false;            // it was told how large the stack is (of 16 bits)
    bool is_packed = false;                 // /EXEPACK (exe_packing.hpp)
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

}  // namespace cb::build::front
