// The registers by their names, as Core.Assembler numbers them.
#pragma once

#include <string_view>

#include "toolchain/x86asm/registers.hpp"
#include "toolchain/x86asm/tokhash.hpp"
#include "toolchain/x86asm/types.hpp"

namespace cb::build::own_masm {

// 0: it is none. (`small` in small letters; st is st(0).)
inline int register_named(std::string_view small) {
    if (small == "st") return x86asm::R_ST0;
    if (small.size() < 2 || small.size() > 5) return 0;
    x86asm::TokenVal found;
    if (x86asm::token_hash(small, found) != static_cast<int>(x86asm::TokenType::REG)) return 0;
    const int reg = static_cast<int>(found.integer);
    // Only those a processor of 32 bits has: what came later (r8, k2, spl, ymm0, bnd1, dr20) and st3 are names like others.
    if (small == "spl" || small == "bpl" || small == "sil" || small == "dil") return 0;
    const bool has_digit = small.back() >= '0' && small.back() <= '9';
    if (!has_digit) return small.front() == 'r' ? 0 : reg;
    const std::string_view family = small.substr(0, small.size() - 1);
    return family == "cr" || family == "dr" || family == "tr" || family == "mm" || family == "xmm" ? reg : 0;
}

inline bool is_instruction_name(std::string_view small) {
    x86asm::TokenVal found;
    return x86asm::token_hash(small, found) == static_cast<int>(x86asm::TokenType::INSN);
}

inline x86asm::OpFlags kind_of_register(int reg) { return x86asm::kRegFlags[static_cast<std::size_t>(reg)]; }
inline bool is_segment_register(int reg) { return reg != 0 && (kind_of_register(reg) & x86asm::REG_CLASS_MASK) == x86asm::opf::REG_CLASS_SREG; }
inline bool is_general_register(int reg) { return reg != 0 && (kind_of_register(reg) & x86asm::REG_CLASS_MASK) == x86asm::opf::REG_CLASS_GPR; }
inline bool is_wide_register(int reg) { return is_general_register(reg) && (kind_of_register(reg) & x86asm::SIZE_MASK) == x86asm::opf::BITS32; }
inline unsigned size_of_register(int reg) {
    switch (kind_of_register(reg) & x86asm::SIZE_MASK) {
    case x86asm::opf::BITS8: return 1;
    case x86asm::opf::BITS16: return 2;
    case x86asm::opf::BITS32: return 4;
    case x86asm::opf::BITS64: return 8;
    case x86asm::opf::BITS80: return 10;
    default: return is_segment_register(reg) ? 2 : 0;
    }
}

}  // namespace cb::build::own_masm
