// source/processors.hpp -- every processor CodeBreaker reads and writes, in one table: the one disassembler and the one assembler.
//
// CodeBreaker has one disassembler and one assembler, not one per platform: a processor is a row here (its name, the names it
// is also known by, how its instructions read and how its source assembles), and `codebreaker disassemble` / `assemble` are
// the same command for every row. A new processor is a new row; nothing else changes.
//
//     const Processor& z80 = processors::find("z80");
//     for (const Line& line : z80.disassemble(rom, 0x0000, 32)) ...       // 32 instructions from $0000
//     Image image = z80.assemble(source, folder);                           // the bytes `source` assembles to
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "toolchain/asm/asm_text.hpp"
#include "core/bytes.hpp"
#include "decompile/engine/sleigh_reader.hh"
#include "toolchain/asm/labels.hpp"
#include "formats/code_scan.hpp"

namespace cb::source::processors {

// One instruction as the disassembler reads it.
struct Line {
    std::uint64_t address = 0;
    Bytes bytes;                  // its bytes, as they are in the file
    std::string text;             // in the syntax the processor's assembler reads back (".db $FF" for a byte that is no instruction)
};

// What source assembles to: the bytes, and the address of the first (0 when the assembler does not say).
struct Image {
    std::uint64_t base = 0;
    Bytes data;
};

struct Processor {
    std::string_view name;                       // "z80", "x86-32", "m68k" ...
    std::vector<std::string_view> aliases;       // the other names it is asked for by ("gbz80", "6502", "i386" ...)
    std::string_view summary;                    // what it is and where it runs
    std::string_view syntax;                     // the assembler syntax both directions use
    // `count` instructions (0: all) of `code`, the first at `base`. Bytes that are no instruction come out as data lines.
    std::function<std::vector<Line>(ByteView code, std::uint64_t base, std::size_t count)> disassemble;
    // The image `source` assembles to; `folder` is where an include or INCBIN is read from. AsmError (or the assembler's own
    // error) for source that does not assemble. Empty for a processor CodeBreaker reads but does not yet assemble.
    std::function<Image(std::string_view source, const std::filesystem::path& folder)> assemble;
    // Its SLEIGH description (decompile/engine/languages/<sla>), the one the decompiler core reads, and the context variables it
    // starts from; empty for a processor that has none yet. `read_described` reads through it.
    std::string_view sla;
    std::vector<std::pair<std::string_view, int>> context;
    // Its language as the decompiler core names it (`arch` of a description: "<processor>:<endian>:<size>:<variant>:<compiler>",
    // from the .ldefs beside the .sla); empty when the decompiler has none for it yet.
    std::string_view language;
    bool big_endian = false;   // how its data directives write a word
    std::vector<std::string_view> halts;   // the mnemonics (lower case) that stop the processor: code does not go on after them
    // A software trap through a vector table (the 68000's TRAP #n: the handler's address is the 4-byte word at 0x80 + 4n): followed
    // as a branch to the handler (formats/code_scan: not a function start). Empty mnemonic: none.
    struct Trap {
        std::string_view mnemonic;
        std::uint32_t table = 0;
        unsigned entry = 4;
    } trap;
};

// The instructions as the processor's SLEIGH description reads them (the decompiler core's own reader, in this program): the
// same arguments as `disassemble`, the text in the description's syntax. UsageError for a processor with no description.
std::vector<Line> read_described(const Processor& processor, ByteView code, std::uint64_t base, std::size_t count);
// The same with context variables of the description set over the processor's own (the 65816's register widths: {{"m16", 1}, {"x16", 0}}).
// The source for it sets them with `.context m16=1 x16=0` (assemble_described).
std::vector<Line> read_described(const Processor& processor, ByteView code, std::uint64_t base, std::size_t count,
                                 const std::vector<std::pair<std::string_view, int>>& context);

// The instructions as the processor's SLEIGH description reads them, with all the description says of each (its length, how control
// leaves it, where it goes): what read_described lists, before it is made text. An instruction of length 0 is bytes that are no
// instruction of the processor's; the read stepped `step` bytes over them. `unit` is the bytes an address counts (2 for a
// word-addressed processor, the CP1610). The readers are kept per description and shared by the threads that read at once.
// UsageError for a processor with no description (but x86: reads_instructions); NotFoundError when its description cannot be read.
struct Described {
    std::vector<decompile::sleigh::Instruction> instructions;
    std::size_t step = 1;
    std::size_t unit = 1;
};
Described read_instructions(const Processor& processor, ByteView code, std::uint64_t base, std::size_t count,
                            const std::vector<std::pair<std::string_view, int>>& context = {});
// Whether read_instructions reads this processor: it has a SLEIGH description, or it is x86 (x86-16/32/64 and masm, read through
// x86's own reader behind the Capstone API: how control leaves an instruction from its groups; `context` is not used).
bool reads_instructions(const Processor& processor);

// The image `source` assembles to through the processor's SLEIGH description: the one assembler (decompile/engine/
// sleigh_assembler) under the one directive layer (build/mips_asm: labels, .org, data). The instructions are in the description's
// syntax, as read_described writes them. UsageError for a processor with no description; AsmError for source that does not assemble.
Image assemble_described(const Processor& processor, std::string_view source, const std::filesystem::path& folder);

// One instruction line, at `pc`, assembled through the description with `symbols` (name -> value) as the labels it may name; nullopt when
// it does not assemble. (A writer checks the text it puts a name in: the name's value, put in the instruction, is the original's bytes.)
std::optional<Bytes> assemble_line(const Processor& processor, std::string_view line, std::uint64_t pc, const decompile::NameLabels& symbols);

// Source for `code` that assembles back to exactly `code` through assemble_described: each instruction as read_described writes it,
// except where its text assembles to other bytes (an encoding the text cannot tell apart: a 68000 immediate's unused byte, an ARM
// constant's other rotation), which stays as its bytes, with the instruction in a comment.
std::string source_described(const Processor& processor, ByteView code, std::uint64_t base);

// The processor's description as the decoder the cartridge formats follow code by (formats/code_scan: size, how control leaves,
// where it goes), for any processor: the one decoder in place of source/isa's one per CPU. UsageError for no description.
formats::Decoder described_decoder(const Processor& processor);
// The instruction encoder of its description (the one assembler under a directive layer: one instruction's text at an address -> its bytes).
const build::Encoder& described_encoder(const Processor& processor);

// The folder of the compiled descriptions (`<sla>` and the emulator's exact builds, `<stem>exact.sla`): CB_LANGUAGES_DIR, else the
// checkout's decompile/engine/languages (decompile/decompiler.cpp finds them the same way).
std::filesystem::path languages();

// Every processor, in a fixed order.
std::span<const Processor> all();
// The processor a name or alias names (case-blind), or nullptr.
const Processor* lookup(std::string_view name);
// The same; UsageError listing the names when there is none.
const Processor& find(std::string_view name);

}  // namespace cb::source::processors
