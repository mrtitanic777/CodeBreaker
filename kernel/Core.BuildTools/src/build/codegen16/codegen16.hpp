// CodeBreaker's own 16-bit code generator: a C function in, the code Microsoft C 8 would have made of it out, as near as it can.
// docs/development/own-compiler.md says how it is made and measured.
#pragma once

#include <cstdint>
#include <string>
#include <optional>
#include <vector>

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// The symbol of the function itself: a jump table is at a place in it.
inline constexpr SymbolId kThisFunction = 0xFFFFFFFF;
// The routines of long_routines.hpp: this and their place in the table.
inline constexpr SymbolId kFirstLongRoutine = 0xFFFFFF00;

struct MachineCode {
    std::vector<std::uint8_t> bytes;
    std::vector<Fixup> fixups;
    struct Line {
        std::uint32_t at;
        int line;
    };
    std::vector<Line> lines;    // where the code of a line of the source begins (Step::line)
    std::uint32_t body = 0, end = 0;    // where the way in ends, and where the (last) way out begins
    // Where each of the function's locals is, for a debugger. One that is in several places, or gone, is nowhere.
    struct Home {
        enum class Kind : std::uint8_t { Nowhere, Frame, Register };
        Kind kind = Kind::Nowhere;
        std::int32_t at = 0;    // from BP; or the register
        friend bool operator==(const Home&, const Home&) = default;
    };
    std::vector<Home> homes;
    // 32 bits, a function without EBP as its frame: what lies on the stack, in bytes, so that a debugger finds who called it. A Home in the frame is then
    // counted from the return address.
    struct NoFrame {
        std::int32_t room = 0, parameters = 0;
        int saved = 0;          // the registers that are kept for the caller
        bool saves_ebp = false;
    };
    std::optional<NoFrame> no_frame;
    // The code of the blocks (Function::blocks), without that of the blocks in them. Only for code that is not optimized.
    struct Block {
        int number;
        std::uint32_t begin, end;
    };
    std::vector<Block> blocks;
};

struct Result {
    bool made = false;
    MachineCode code;
    std::string why;    // not made: what it does not know yet
    std::string fault = {};   // made in another way than it should be, because a check found the generator itself wrong (ungiven.hpp)
};

// The function's code, or why there is none. The function's tree is changed on the way.
Result generate(Function& function);

}  // namespace cb::build::codegen16
