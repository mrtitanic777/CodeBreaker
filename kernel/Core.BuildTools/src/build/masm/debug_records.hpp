// What a debugger reads of an assembled file (CodeView 4): its names with their places, and their types.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "build/masm/program.hpp"

namespace cb::build::own_masm {

// Instructions that belong together, for the line numbers of COFF: a procedure, or what stands outside of procedures.
struct CodeRange {
    const Symbol* symbol = nullptr;
    std::shared_ptr<Symbol> made;           // of one without a procedure: its name is made up (`$$$00001`)
    const std::string* file = nullptr;
    std::uint32_t line = 0;                 // of PROC, or of the first instruction
};

struct DebugRecords {
    // An address to be filled in: the offset, and behind it the segment.
    struct Place {
        std::uint32_t at = 0;
        const Symbol* symbol = nullptr;
    };
    std::vector<std::uint8_t> symbols, types;
    std::vector<Place> places;              // in `symbols`
};

}  // namespace cb::build::own_masm
