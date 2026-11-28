// recompile/xenon_words.cpp -- xenon::binutils_word (xenon.hpp): a word as XenonRecomp's decoder reads it. Its own unit: binutils'
// headers define names of their own that a unity batch would share.
// cb-unity: alone
#include "recompile/xenon.hpp"

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(disable : 4505)   // (the header's overloads this unit does not call)
#endif
#include "recompile/xenonrecomp/XenonUtils/disasm.h"

namespace cb::recompile::xenon {

emit::Word binutils_word(std::uint32_t address, std::uint32_t word) {
    const std::uint32_t memory = (word >> 24) | ((word >> 8) & 0xFF00) | ((word << 8) & 0xFF0000) | (word << 24);   // as the image holds it
    ppc_insn insn;
    ppc::Disassemble(&memory, 4, address, insn);
    emit::Word w;
    w.word = word;
    w.decoded = insn.opcode != nullptr;
    if (w.decoded) {
        w.mnemonic = insn.opcode->name;
        w.ends_flow = insn.opcode->id == PPC_INST_B || insn.opcode->id == PPC_INST_BCTR || insn.opcode->id == PPC_INST_BLR;
    }
    w.operands = insn.op_str;
    return w;
}

}  // namespace cb::recompile::xenon
