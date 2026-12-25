// toolchain/x86asm/request.hpp -- one run of the assembler: what it is given and what it made (see x86asm.hpp in Toolchain, which
// the rest of CodeBreaker calls, and driver.hpp here, the engine inside the kernel).
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::x86asm {

struct Request {
    std::vector<std::string> args;                       // NASM's arguments (not the program's name)
    std::string cwd;                                     // the folder a relative name is in (a name only: nothing is read from it)
    std::map<std::string, Bytes> files;                  // full path, '/'-separated -> contents (a name the run asks for is
                                                         // made full against `cwd` and looked up here, case-blind on Windows)
    // Files the run asks for that are not in `files` (an %include, a -I folder): nullopt when there is none.
    std::function<std::optional<Bytes>(const std::string& name)> read;
};

// What a run did: NASM's exit status, every file it wrote (by the name it was given), and what it wrote to stdout and to
// stderr (in NASM's words).
struct RunResult {
    int exit = 0;
    std::map<std::string, Bytes> files;
    std::string out;
    std::string err;
};

}  // namespace cb::build::x86asm
