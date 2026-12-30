// cl: a command line in, object files or a program out.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/front/command_line.hpp"
#include "build/front/module.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"

namespace cb::build::front {

// What the compiler is given to work with.
struct Host {
    ReadFile read;
    ChangedAt changed;                              // may be missing
    std::function<bool(const std::string& path, const std::vector<std::uint8_t>& bytes)> write;
    std::vector<std::string> standard_folders;      // of INCLUDE
    Generators generators_16, generators_32;        // one that is missing: that code is refused
    std::function<std::unique_ptr<CppParts>(Unit&, const std::string& source)> cpp;    // null: no C++
    std::function<void(const std::string& path)> remove;     // a file the linker left for us only; may be missing
    std::vector<std::string> library_folders;       // of LIB
    // MASM, given its arguments: its exit code and what it said. Nothing: there is none that could be started.
    std::function<std::optional<std::pair<int, std::string>>(const std::vector<std::string>& arguments)> assemble;
    // The linker, given its directives, and files they name that are nowhere else: 0 when it made the program, and what it said. Null: nothing is linked.
    std::function<std::pair<int, std::string>(const std::vector<std::string>& directives, const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& files)> link;
};

struct Compiled {
    int exit_code = 0;          // 2 when a source had errors
    std::string out;            // what cl writes to the screen
};

Compiled compile(const CommandLine& command, const Host& host);

}  // namespace cb::build::front
