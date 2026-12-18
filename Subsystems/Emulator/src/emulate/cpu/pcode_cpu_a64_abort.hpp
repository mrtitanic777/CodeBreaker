// emulate/cpu/pcode_cpu_a64_abort.hpp -- what a data access that nothing answers leaves of an AArch64 memory instruction (the Switch lane, pcode_cpu_a64.hpp).
//
// The emulator runs the description, which makes every access at once; when Memory refuses one, the instruction is made again from the registers as they were, one access at a time in
// the order the architecture gives, so that the data abort is the one the lane reports (its address, read or write, a store to read-only memory, a structure access), and what came
// before it stays: the elements of a pair or a structure that were stored, the registers a single structure load had written, and nothing else (no write-back, no result of a
// multi-register load). An instruction whose every access Memory answers is made whole, as it would have been.
#pragma once

#include <optional>
#include <string>

#include "decompile/a64.hpp"
#include "emulate/a64.hpp"

namespace cb::emulate::pcode_cpu::a64abort {

// Whether `op` is an instruction run here: the loads and stores of every form (integer, floating point and vector registers, pairs, literals, exclusives, compare and swap, the
// structure loads and stores) and DC ZVA.
bool handles(decompile::a64::Op op);

// The instruction `insn` at cpu.regs.pc, on cpu's registers and memory (and its exclusive monitor), access by access. nullopt: it completed and the pc is past it; else the stop's
// reason ("data abort: read at 0x...") and the pc stays.
std::optional<std::string> run(emulate::a64::Cpu& cpu, const decompile::a64::Insn& insn);

}  // namespace cb::emulate::pcode_cpu::a64abort
