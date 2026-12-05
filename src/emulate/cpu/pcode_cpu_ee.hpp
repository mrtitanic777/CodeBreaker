// emulate/cpu/pcode_cpu_ee.hpp -- the PlayStation 2 lane's Emotion Engine on CodeBreaker's one emulator (decompile/engine/pcode_emulator); the registers are emulate/mips_le's Cpu.
//
//     RunResult r = emulate::pcode_cpu::run(bus, entry, options);   // a function called as JAL calls it, run to its return
//
// There is no description of the R5900: languages/mips64le.sla, the closest MIPS, runs the 64-bit integer instructions (see pcode_cpu_mipsle.hpp for which) with the Bus as its
// memory, and the adapter's own semantics (pcode_ops_mipsle.cpp) run the rest: the FPU (no infinities or NaNs), coprocessors 0 and 2, the 128-bit registers and multimedia instructions, the second multiplier
// and the three-operand multiplies, the shift amount register, the unaligned loads and stores, SYSCALL (the kernel calls the Bus stubs) and the faults.
#pragma once

#include "emulate/ee.hpp"
#include "emulate/cpu/pcode_cpu.hpp"

namespace cb::emulate::pcode_cpu {

// The run on the emulator.
emulate::ee::RunResult run(emulate::ee::Bus& bus, std::uint32_t entry, const emulate::ee::RunOptions& options = {});

}  // namespace cb::emulate::pcode_cpu
