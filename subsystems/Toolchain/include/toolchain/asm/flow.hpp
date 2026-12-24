// toolchain/asm/flow.hpp -- how control leaves an instruction: the one list the console processors' instruction modules share
// (z80, sm83, m68k, sh2, arm, mips, ppc).
#pragma once

#include <cstdint>

namespace cb::decompile {

// (the examples are the Z80's)
enum class Flow : std::uint8_t {
    None,                // falls through
    Jump,                // JP nn, JR e
    Branch,              // JP cc,nn, JR cc,e, DJNZ e
    Call,                // CALL nn, RST n
    ConditionalCall,     // CALL cc,nn
    Return,              // RET, RETI, RETN
    ConditionalReturn,   // RET cc
    Indirect,            // JP (HL), JP (IX), JP (IY)
    Halt,
};

}  // namespace cb::decompile
