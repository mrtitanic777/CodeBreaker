// What a program for Windows NT has for debuggers, as LINK 2.50 leaves it to CVPACK: each module's own CodeView records (NB05).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// The sections as they are in the file.
struct SectionsForDebugger {
    struct One {
        std::uint32_t flags = 0, size = 0;                              // (the size in whole blocks of the file)
    };
    std::vector<One> all;
    std::optional<std::uint16_t> exports;                               // the number of the section with the table of the exports, if the linker made it
    std::vector<std::uint16_t> numbers;                                 // of each loaded segment, from 1 on
};

// How much of the stack the functions without EBP use, sorted by address.
Bytes frame_records(const Program& program);

// `libraries`: their paths, in the order of their numbers.
Bytes code_view(const Program& program, const SectionsForDebugger& sections, const std::vector<std::string>& libraries);

}  // namespace cb::build::linking
