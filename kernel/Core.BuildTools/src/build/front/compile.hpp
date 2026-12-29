// cl: a command line in, object files out.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "build/front/command_line.hpp"
#include "build/front/module.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"

namespace cb::build::front {

// What the compiler is given to work with.
struct Host {
    ReadFile read;
    std::function<bool(const std::string& path, const std::vector<std::uint8_t>& bytes)> write;
    std::vector<std::string> standard_folders;      // of INCLUDE
    Generators generators_16, generators_32;        // one that is missing: that code is refused
    std::function<std::unique_ptr<CppParts>(Unit&, const std::string& source)> cpp;    // null: no C++
};

struct Compiled {
    int exit_code = 0;          // 2 when a source had errors
    std::string out;            // what cl writes to the screen
};

Compiled compile(const CommandLine& command, const Host& host);

}  // namespace cb::build::front
