// decompile/engine/capstone_x86.hh -- CB's x86 reader (sleigh::Reader on x86.sla / x86-64.sla) answering in Capstone's terms: an
// instruction's text as Capstone 5 prints it in Intel syntax ("mov eax, dword ptr [ebp - 4]"), and Capstone's numbers for x86
// instructions and registers. What lets the callers of Capstone's C API (core/capstone_api.hpp) be served by CB's own disassembler.
//
//     const sleigh::Detail d = reader.detail(code, size, base, address);
//     const capstone_x86::Text t = capstone_x86::text(d, code + (address - base), 32);   // t.mnemonic "mov", t.op_str "eax, 1"
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "decompile/engine/sleigh_reader.hh"

struct cs_detail;   // Capstone's (capstone.h)

namespace cb::decompile::sleigh::capstone_x86 {

struct Text {
    unsigned id = 0;          // Capstone's x86_insn (X86_INS_MOV ...); 0 when Capstone has no such instruction
    std::string mnemonic;     // with its prefixes, as Capstone puts them: "rep movsd", "lock cmpxchg"
    std::string op_str;       // "dword ptr es:[edi], dword ptr [esi]"
};

// `bits`: 16, 32 or 64. `bytes`: the instruction's own bytes (d.instruction.length of them).
Text text(const Detail& d, const std::uint8_t* bytes, unsigned bits);

// Capstone's detail of the instruction `t` was printed from: x86's prefixes, opcode, ModRM and SIB, the operands (parsed from t.op_str,
// their access from the reader's p-code), the registers read and written besides the operands, and the groups (jump, call, ret ...).
void fill_detail(const Detail& d, const Text& t, const std::uint8_t* bytes, unsigned bits, cs_detail* out);

// Every register the instruction reads and writes, operands included (Capstone's cs_regs_access), from a filled detail.
void registers_accessed(const cs_detail& detail, std::uint16_t* read, std::uint8_t* read_count, std::uint16_t* written,
                        std::uint8_t* written_count);

// Capstone's numbers and names. 0 / nullptr for a name or a number it does not have.
unsigned instruction_id(std::string_view name);
const char* instruction_name(unsigned id);
unsigned register_id(std::string_view name);   // lower case, as Capstone names them ("eax", "st(0)", "xmm1")
const char* register_name(unsigned id);
unsigned register_size(unsigned id, bool mode64);

}  // namespace cb::decompile::sleigh::capstone_x86
