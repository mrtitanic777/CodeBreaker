// source/x86_dialect.hpp -- the assembler dialect the whole-file x86 writers (source/pe_writer, ne_writer, le_writer and x64_writer) write their source in.
//
//     x86_dialect::Dialect d = *x86_dialect::parse("masm");     // "nasm" (the default) or "masm"
//     x86_dialect::Printed p = x86_dialect::to_masm(nasm_text); // p.text: the same program as MASM source (ml / ml64)
//
// The writers find the program out in rounds against NASM (source/flat_rounds): which instruction the assembler gives back as the original's bytes, and
// which is written as `db`. That source, once the rounds are done, is the program; the dialect is how it is PRINTED. NASM is the default and its output
// is untouched. MASM is the same source said again, by this one printer (the writers keep no second one):
//
//     section X start=S vstart=V align=A   ->  X segment byte public use16|use32 (ml64: align(1)), with `org V` when V is not 0, `X ends` at the next
//                                              section and the end; `S` (the file offset) is said in a comment
//     bits 16|32|64                        ->  `.386p` (and `.model flat` for 32), the segment's use16/use32; 64 is ml64's own (no directive)
//     db dw dd dq, resb resw resd resq     ->  the same, `db N dup (?)` for the reserved space; `times N db V` -> `db N dup (V)`
//     NAME equ $+4 / $-L                   ->  `NAME = $+4` (a number, not text)
//     incbin "file"                        ->  the file's bytes as `db` rows (MASM has no incbin)
//     0x1f                                 ->  01Fh (vxd/masm's masm_operands); >> << & | ^ ~ -> SHR SHL AND OR XOR NOT
//     dword [x], tword, oword, short       ->  dword ptr [x], tbyte ptr, xmmword ptr, short
//     [es:si], [rel x], nosplit, strict    ->  es:[si], [x], (dropped), (dropped)
//     push dword Lx / mov eax, Lx          ->  push offset Lx / mov eax, offset Lx
//     mov_ ebp, esp  (the macros: the register-to-register form with the direction bit set) -> `db` of its bytes, the instruction beside it
//     %macro %assign %define               ->  not written (the macros are what `mov_` was; everything they said is in the `db` rows)
//
// What MASM may not give back as the original's bytes is found out, not assumed: the MASM source is assembled by x86asm's MASM mode (build/x86asm,
// `--masm`; each segment said as its NASM `section` with the `org` as `vstart`, because that mode does not read a segment's mode or address) and every
// instruction compared with what NASM made of the same line (its listing); one that is rejected or differs is written as its bytes (vxd/masm's db_line)
// with the NASM text beside it, and the rounds go on until nothing differs. A listing leaves a reference to a label of another section unsettled
// (the bytes in brackets): those are compared by length only, and an instruction of that kind that does differ cannot be written as bytes, so it is
// left as text and `verified` is false with a note. A 64-bit file (ml64) is not checked at all: that mode has no 64-bit registers.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "core/bytes.hpp"

namespace cb::source::x86_dialect {

enum class Dialect { Nasm, Masm };

// "nasm" or "masm", in any case; nothing for another word.
std::optional<Dialect> parse(std::string_view word);
std::string_view name(Dialect dialect);
// The words a command line takes, for usage texts: "nasm|masm".
std::string_view choices();

// The program as MASM source.
struct Printed {
    std::string text;
    bool verified = false;          // x86asm's MASM mode assembled it and every instruction came out as NASM's did
    std::size_t instructions = 0;   // instruction lines
    std::size_t as_bytes = 0;       // of them written as `db`, because of the check (or `strict`)
    std::string note;               // what the check could not do, or the first thing the assembler said
};

struct PrintOptions {
    // The file an `incbin` names, or nothing when there is none. The default reads the file from the disk.
    std::function<std::optional<Bytes>(const std::string& path)> read;
    bool verify = true;
    std::size_t rounds = 12;
};

// `nasm_source` as written by a whole-file writer (x86asm assembles it, in this process). ToolError when NASM's own assembler rejects it; IoError for an
// `incbin` that cannot be read.
Printed to_masm(std::string_view nasm_source, const PrintOptions& options = {});

// MASM source (what to_masm wrote) assembled flat by x86asm's MASM mode, as the check does: the processor mode of a segment's `use16` / `use32` (ml64's
// `align(1)`) is said to the assembler as `bits`, which its MASM front does not read from the segment. nullopt when the assembler rejects it.
std::optional<Bytes> assemble_masm(std::string_view masm_source, const PrintOptions& options = {});

}  // namespace cb::source::x86_dialect
