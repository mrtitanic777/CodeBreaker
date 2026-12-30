// The definition file (.def) of a DLL as LIB 2.50 reads it, and the option /EXPORT, which says the same as a line of its EXPORTS.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "build/front/dll_exports.hpp"

namespace cb::build::front {

struct DllDefinitions {
    DllExports dll;                     // `outside` is empty, and `inside` too unless it was said
    std::vector<std::string> said;      // whole lines
    bool is_wrong = false;              // the last of them is an error
};

// `file`: its name, for the messages.
DllDefinitions read_dll_definitions(std::string_view text, const std::string& file);

// NAME[=SYMBOL][,@NUMBER[,NONAME]][,DATA|CONSTANT|PRIVATE]. `file`: who says so when it is wrong.
void add_export(DllDefinitions& to, const std::string& option, const std::string& file);

}  // namespace cb::build::front
