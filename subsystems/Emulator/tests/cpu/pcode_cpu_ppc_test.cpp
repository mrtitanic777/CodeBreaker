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

// dcbz clears the 32-byte block that holds the address; the Xenon's dcbz128 (dcbzl) the 128-byte cache line.
CB_TEST("emulate.pcode_cpu.dcbz_and_the_xenons_dcbz128_clear_their_own_sizes", [] {
    const auto cleared = [](po::Flavor flavor, std::uint32_t word) {
        pw::Machine m;
        m.pc = 0x10000000;
        for (std::uint32_t i = 0; i < 0x200; ++i) m.write(0x20000000 + i, 1, 0xAA);
        m.r[4] = 0x200000A4;
        cb::emulate::pcode_cpu::step(flavor, m, word);
        std::pair<std::uint32_t, std::uint32_t> range{0, 0};   // the first cleared byte and how many
        for (std::uint32_t i = 0; i < 0x200; ++i)
            if (m.read(0x20000000 + i, 1) == 0 && range.second++ == 0) range.first = i;
        return range;
    };
    CB_CHECK(cleared(po::Flavor::Xenon, 0x7C0027EC) == std::pair(0xA0u, 32u));    // dcbz 0,r4
    CB_CHECK(cleared(po::Flavor::Xenon, 0x7C2027EC) == std::pair(0x80u, 128u));   // dcbz128 0,r4
    CB_CHECK(cleared(po::Flavor::AltiVec, 0x7C2027EC) == std::pair(0xA0u, 32u));
});
