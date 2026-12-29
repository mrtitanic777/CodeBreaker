// toolchain/asm/own_assembler.hpp -- 16-bit assembly in MASM's words, as the builds write it for Open Watcom's wasm, by CodeBreaker's own assembler.
//
//     Assembled made = assemble_own(text, "frame01_00.asm");
//     if (made.object) linked = *made.object;            // an object file (OMF)
//     else log = made.log;                               // "frame01_00.asm(12): Error! ...", as wasm says it
//
// x86asm reads MASM's instructions (`--masm`), but its MASM mode is one for flat 32-bit programs. Here the lines around the instructions -- segments with
// their class and width, `public`, `extrn`, `proc`, far addresses -- are put into its own words, and the object is finished as the linker wants it: a
// far address is one fixup, and the linker is told where the segment has data, not instructions.
//
// What is read: `.286` and the like, `segment`/`ends`, `assume`, `public`, `extrn`, `proc`/`endp`, `label`, `equ`, `org $-n` for a label inside an instruction, `db`, `dw`, `dd`, `end`, labels and
// instructions. Another directive is an error of its line.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::assembly {

struct Assembled {
    std::optional<Bytes> object;
    std::string log;
    // Where the lines of the text that made bytes begin in their segment, in the text's order (lines from 1).
    struct Line {
        std::size_t line = 0;
        std::uint32_t offset = 0;
    };
    std::vector<Line> lines;
};

Assembled assemble_own(std::string_view text, std::string_view file_name);

}  // namespace cb::build::assembly
