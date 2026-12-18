// emulate/cpu/pcode_cpu_ppc.hpp -- the PowerPC adapter's entry for a chosen description: a function's run, and instructions run on a Machine as it stands (the PowerPC lanes call
// pcode_cpu::run of pcode_cpu.hpp, which is the AltiVec one).
#pragma once

#include <cstdint>
#include <span>

#include "emulate/powerpc.hpp"
#include "emulate/cpu/pcode_ops_ppc.hpp"

namespace cb::emulate::pcode_cpu {

// The run on the emulator, on ppc_64_isa_altivec_be.sla (the Cell, and Gekko with `options.paired_singles`) or ppc_64_xenon_be.sla (VMX128, the Xbox 360's Xenon).
emulate::powerpc::RunResult run(pcode_ops_ppc::Flavor flavor, std::span<const emulate::powerpc::Region> regions, std::uint32_t entry, std::span<const std::uint64_t> args,
                                const emulate::powerpc::RunOptions& options);

// One instruction on a Machine's whole state: `word` runs at m.pc as if it stood in memory there (memory is not changed), on the registers the Machine holds (the general and
// floating registers, the condition register, XER's carry and overflow, LR, CTR, FPSCR, the vector registers and status, the reservation, Gekko's second halves and GQRs) and its memory;
// the Machine has the result when it returns. A stop (an instruction the processor does not run, a trap, a system call, a memory limit) throws powerpc::Fault, the Machine as the
// instruction left it.
void step(pcode_ops_ppc::Flavor flavor, emulate::powerpc::Machine& m, std::uint32_t word);

// `count` instructions on a Machine as it stands, fetched from its memory at m.pc (a run to the return address ends the count early); the number that ran. A stop throws as step() does.
std::uint64_t run_steps(pcode_ops_ppc::Flavor flavor, emulate::powerpc::Machine& m, std::uint64_t count);

// The emulator of a flavor with its registers and the context its bound operations use, for the tests that run an instruction apart from a run.
struct PpcProbe {
    decompile::sleigh::Emulator& emu;
    const pcode_ops_ppc::Regs& regs;
    pcode_ops_ppc::VectorContext& vector;
    const pcode_ops::Binding& binding;
};
PpcProbe ppc_probe(pcode_ops_ppc::Flavor flavor);

}  // namespace cb::emulate::pcode_cpu
