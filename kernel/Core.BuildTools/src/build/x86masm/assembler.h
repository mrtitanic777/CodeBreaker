// build/x86masm/assembler.h -- one run of Open Watcom's assembler (wasm), as the program with the same arguments in the same folder.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cb_wasm {

struct Result {
    int exit_code = 0;
    std::string out;   // what the program writes to its standard output, and to its error output
    std::string err;
};

// Relative names are the run's folder's (build/tool_folder.hpp: the caller's scope). `variable` gives an environment variable.
Result assemble(const std::vector<std::string>& arguments, const std::function<std::optional<std::string>(const char*)>& variable);

}  // namespace cb_wasm
