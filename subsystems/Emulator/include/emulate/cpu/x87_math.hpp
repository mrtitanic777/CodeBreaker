// emulate/cpu/x87_math.hpp -- the x87's transcendental instructions (F2XM1, FYL2X, FYL2XP1, FPTAN, FPATAN, FSIN, FCOS, FSINCOS) and FSCALE for own_x86.cpp: the processor's
// description names these operations and does not say what they compute.
//
// In pairs of doubles (about 100 bits) rounded to the register's 64, with CodeBreaker's own series and not the C library's functions, so every build gives the same bits.
#pragma once

#include <array>
#include <cstdint>

namespace cb::emulate::x87_math {

using Extended = std::array<std::uint8_t, 10>;   // a register of the x87, as memory holds it

Extended two_to_the_power_less_one(const Extended& x);                      // F2XM1: 2^x - 1, for -1 to 1 (outside it x itself, which the processor leaves open)
Extended y_log2(const Extended& x, const Extended& y);                      // FYL2X: y * log2(x)
Extended y_log2_of_one_more(const Extended& x, const Extended& y);          // FYL2XP1: y * log2(x + 1)
Extended angle(const Extended& y, const Extended& x);                       // FPATAN: the angle of the point (x, y)
Extended scale(const Extended& x, const Extended& by);                      // FSCALE: x * 2^(by without its fraction)
struct SineCosine {
    bool in_range = true;   // false: the angle is 2^63 or more, and the instruction does nothing but say so in C2
    Extended sine{}, cosine{}, tangent{};
};
SineCosine sine_cosine(const Extended& x);

}  // namespace cb::emulate::x87_math
