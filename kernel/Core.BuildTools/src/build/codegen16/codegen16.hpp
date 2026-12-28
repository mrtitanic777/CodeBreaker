// CodeBreaker's own 16-bit code generator: a C function in, the code Microsoft C 8 would have made of it out, as near as it can.
// docs/development/own-compiler.md says how it is made and measured.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// The symbol of the function itself: a jump table is at a place in it.
inline constexpr SymbolId kThisFunction = 0xFFFFFFFF;
// The routines of long_routines.hpp: this and their place in the table.
inline constexpr SymbolId kFirstLongRoutine = 0xFFFFFF00;

// A place in the code the linker fills in.
struct Fixup {
    enum class Kind : std::uint8_t { Offset, Segment, FarPointer, NearCall };
    std::uint32_t at = 0;
    Kind kind = Kind::Offset;
    SymbolId symbol = 0;
    std::int32_t plus = 0;
};

struct MachineCode {
    std::vector<std::uint8_t> bytes;
    std::vector<Fixup> fixups;
};

struct Result {
    bool made = false;
    MachineCode code;
    std::string why;    // not made: what it does not know yet
};

// The function's code, or why there is none. The function's tree is changed on the way.
Result generate(Function& function);

}  // namespace cb::build::codegen16
