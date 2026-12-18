// emulate/cpu/pcode_cpu_ppc_test.cpp -- the PowerPC adapter's entry that steps a Machine: one instruction on a Machine's whole state.
#include "emulate/cpu/pcode_cpu_ppc.hpp"

#include "core/testing.hpp"

namespace pw = cb::emulate::powerpc;
namespace po = cb::emulate::pcode_ops_ppc;

CB_TEST("emulate.pcode_cpu.ppc_step_runs_an_instruction_on_a_machine", [] {
    pw::Machine m;
    m.pc = 0x10000000;
    m.r[3] = 5;
    m.r[4] = 7;
    cb::emulate::pcode_cpu::step(po::Flavor::AltiVec, m, 0x7C632214);   // add r3,r3,r4
    CB_CHECK_EQ(m.r[3], 12u);
    CB_CHECK_EQ(m.pc, 0x10000004u);
});
