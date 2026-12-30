// The assembler as a program: its command line, its files, and what it says.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cb::build::own_masm {

struct Result {
    int exit_code = 0;
    std::string out, err;
};

using Environment = std::function<std::optional<std::string>(const char* name)>;

// `arguments` without the program's name. Two ways of calling it: that of Microsoft's ML (/c /Fo ...), and that of our own builds, which name the
// object with -fo= and want its time and source written into it; their messages are in `err`, and the exit code is the number of errors.
Result assemble(const std::vector<std::string>& arguments, const Environment& environment);

}  // namespace cb::build::own_masm
