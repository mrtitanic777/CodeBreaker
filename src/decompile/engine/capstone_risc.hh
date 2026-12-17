// decompile/engine/capstone_risc.hh -- PowerPC, ARM, Thumb and AArch64 read by the SLEIGH reader and printed as Capstone 5.0.7 prints
// them: its mnemonics (and aliases), operand text, instruction ids, groups and operands. The x86 printer is capstone_x86.hh.
//
//     const sl::Detail d = reader.detail(bytes, 4, address, address);    // reader on sla_name(isa), started in context(isa)
//     const Printed p = print(Isa::Ppc32, d, bytes, address);             // "stwu r1, -0x60(r1)", PPC_INS_STWU
//     fill_detail(Isa::Ppc32, d, p, bytes, address, &insn_detail);        // cs_ppc operands, groups
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "decompile/engine/sleigh_reader.hh"

struct cs_detail;

namespace cb::decompile::sleigh::capstone_risc {

enum class Isa { Ppc32, Ppc64, Arm, Thumb, A64 };

// The description that reads `isa` (a file of languages/) and the context it starts in.
const char* sla_name(Isa isa);
std::vector<std::pair<std::string, int>> context(Isa isa);

struct Printed {
    std::string mnemonic;
    std::string op_str;
    unsigned id = 0;   // Capstone's instruction number (PPC_INS_*, ARM_INS_*, ARM64_INS_*); 0 when Capstone has no such name
    bool ok = true;    // false: Capstone reads no instruction there (the description reads one it does not)
};

Printed print(Isa isa, const Detail& d, const std::uint8_t* bytes, std::uint64_t address);
void fill_detail(Isa isa, const Detail& d, const Printed& p, const std::uint8_t* bytes, std::uint64_t address, cs_detail* out);

// Capstone's names for its numbers, per architecture.
const char* instruction_name(Isa isa, unsigned id);
const char* register_name(Isa isa, unsigned id);
const char* group_name(Isa isa, unsigned id);

}  // namespace cb::decompile::sleigh::capstone_risc
