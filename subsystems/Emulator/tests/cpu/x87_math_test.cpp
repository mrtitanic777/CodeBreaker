// cb-unity: alone (file-local names that other files in a batch also use)
// The x87's logarithms, powers and angles (emulate/cpu/x87_math.hpp): the bits a processor gave for a few, and the values its manual lists for zeros, infinities and what is no number;
// then a power as the C runtime computes one, run on CodeBreaker's own 32-bit machine.
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "core/testing.hpp"
#include "emulate/cpu/own_x86.hpp"
#include "emulate/cpu/x87_math.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/x86.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

using namespace cb;
using namespace cb::emulate::x87_math;

namespace {

Extended number(std::uint16_t top, std::uint64_t mantissa) {
    Extended e{};
    std::memcpy(e.data(), &mantissa, 8);
    std::memcpy(e.data() + 8, &top, 2);
    return e;
}

const Extended kZero = number(0, 0), kMinusZero = number(0x8000, 0), kOne = number(0x3FFF, 0x8000000000000000), kHalf = number(0x3FFE, 0x8000000000000000), kTwo = number(0x4000, 0x8000000000000000),
               kMinusTwo = number(0xC000, 0x8000000000000000), kInfinity = number(0x7FFF, 0x8000000000000000), kMinusInfinity = number(0xFFFF, 0x8000000000000000), kUndefined = number(0xFFFF, 0xC000000000000000);

}  // namespace

CB_TEST("emulate.x87_math.the_bits_a_processor_gives", [] {
    CB_CHECK(y_log2(number(0x4002, 0xA000000000000000), kOne) == number(0x4000, 0xD49A784BCD1B8AFE));                                    // log2(10)
    CB_CHECK(y_log2(number(0x3FFE, 0xC000000000000000), number(0xC000, 0xC000000000000000)) == number(0x3FFF, 0x9F5FD8A9063E3491));      // -3 log2(0.75)
    CB_CHECK(two_to_the_power_less_one(kHalf) == number(0x3FFD, 0xD413CCCFE7799211));
    CB_CHECK(two_to_the_power_less_one(number(0xBFFD, 0x8000000000000000)) == number(0xBFFC, 0xA2EC0CD4A58A542F));                       // 2^-0.25 - 1
    CB_CHECK(y_log2_of_one_more(number(0x3FFC, 0x8000000000000000), kTwo) == number(0x3FFD, 0xAE00D1CFDEB43CFD));                       // 2 log2(1.125)
    CB_CHECK(angle(number(0x4000, 0xC000000000000000), kMinusTwo) == number(0x4000, 0x8A29C2FD1D7B8BF5));                               // the angle of (-2, 3)
    CB_CHECK(angle(kOne, kOne) == number(0x3FFE, 0xC90FDAA22168C235));
    const SineCosine half = sine_cosine(kHalf), two = sine_cosine(kTwo);
    CB_CHECK(half.in_range && half.sine == number(0x3FFD, 0xF57743A2582F7F44) && half.tangent == number(0x3FFE, 0x8BDA7ADF9A3A5219));
    CB_CHECK(two.cosine == number(0xBFFD, 0xD51132BA9B902522));
});

CB_TEST("emulate.x87_math.zeros_infinities_and_what_is_no_number", [] {
    CB_CHECK(y_log2(kZero, kOne) == kMinusInfinity && y_log2(kZero, kZero) == kUndefined && y_log2(kMinusTwo, kOne) == kUndefined);
    CB_CHECK(y_log2(kInfinity, kMinusTwo) == kMinusInfinity && y_log2(kOne, kInfinity) == kUndefined && y_log2(kOne, kTwo) == kZero);
    CB_CHECK(two_to_the_power_less_one(kMinusInfinity) == number(0xBFFF, 0x8000000000000000) && two_to_the_power_less_one(kMinusZero) == kMinusZero);
    CB_CHECK(angle(kZero, kOne) == kZero && angle(kMinusZero, kOne) == kMinusZero && angle(kZero, kMinusTwo) == number(0x4000, 0xC90FDAA22168C235));
    CB_CHECK(angle(kInfinity, kInfinity) == number(0x3FFE, 0xC90FDAA22168C235) && angle(kOne, kZero) == number(0x3FFF, 0xC90FDAA22168C235));
    CB_CHECK(scale(kOne, number(0x4000, 0xE000000000000000)) == number(0x4002, 0x8000000000000000));   // 3.5: its whole part, 3
    CB_CHECK(scale(kZero, kInfinity) == kUndefined && scale(kOne, kInfinity) == kInfinity && scale(kOne, kMinusInfinity) == kZero);
    CB_CHECK(!sine_cosine(number(0x403E, 0x8000000000000000)).in_range && sine_cosine(kInfinity).sine == kUndefined && sine_cosine(kZero).cosine == kOne);
});

// 3^2.5 the way the C runtime does it: FYL2X, the whole part taken off, F2XM1, FSCALE; and the stack as deep after it as before.
CB_TEST("emulate.x87_math.a_power_runs_on_the_own_machine", [] {
    const auto& uc = emulate::own_x86::table();
    uc_engine* engine = nullptr;
    CB_CHECK(uc.uc_open(UC_ARCH_X86, UC_MODE_32, &engine) == UC_ERR_OK);
    const double in[2] = {2.5, 3.0};
    const std::vector<std::uint8_t> code{0xDB, 0xE3, 0xDD, 0x05, 0x00, 0x20, 0x00, 0x00, 0xDD, 0x05, 0x08, 0x20, 0x00, 0x00,   // fninit / fld y / fld x
                                         0xD9, 0xF1, 0xD9, 0xC0, 0xD9, 0xFC, 0xDC, 0xE9, 0xD9, 0xC9,                           // fyl2x / fld st0 / frndint / fsub st1, st0 / fxch
                                         0xD9, 0xF0, 0xD9, 0xE8, 0xDE, 0xC1, 0xD9, 0xFD, 0xDD, 0xD9,                           // f2xm1 / fld1 / faddp / fscale / fstp st1
                                         0xDD, 0x1D, 0x10, 0x20, 0x00, 0x00, 0xDD, 0x3D, 0x18, 0x20, 0x00, 0x00};              // fstp result / fnstsw
    CB_CHECK(uc.uc_mem_map(engine, 0x1000, 0x2000, UC_PROT_ALL) == UC_ERR_OK);
    uc.uc_mem_write(engine, 0x1000, code.data(), code.size());
    uc.uc_mem_write(engine, 0x2000, in, sizeof in);
    CB_CHECK_EQ(static_cast<int>(uc.uc_emu_start(engine, 0x1000, 0x1000 + code.size(), 0, 0)), static_cast<int>(UC_ERR_OK));
    double out = 0;
    std::uint16_t status = 0xFFFF;
    uc.uc_mem_read(engine, 0x2010, &out, 8);
    uc.uc_mem_read(engine, 0x2018, &status, 2);
    CB_CHECK(std::fabs(out - 15.588457268119896) < 1e-14);
    CB_CHECK_EQ((status >> 11) & 7, 0);   // the top of the stack
    uc.uc_close(engine);
});
