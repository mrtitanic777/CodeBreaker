// core/x87_remainder.hpp -- the x87's remainders, FPREM and FPREM1, bit for bit as the processor gives them.
//
// Both emulators use it: Unicorn's own computes in `double` and subtracts a rounded product, so its remainders are wrong (unicorn_api.cpp puts this in its place), and
// the processor's description (emulate/cpu/own_x86.cpp) divides once and rounds.
#pragma once

#include <array>
#include <cstdint>

namespace cb::x87 {

using Extended = std::array<std::uint8_t, 10>;   // a register of the x87, as memory holds it

// The bits of the status word both instructions set or clear: C0, C1, C2 and C3.
inline constexpr std::uint16_t kConditionBits = 0x4700;

struct Remainder {
    Extended value{};            // the new ST0
    std::uint16_t status = 0;    // C2: not done yet, the program asks again; else C0, C3 and C1 are the quotient's bits 2, 1 and 0. Bit 0: an invalid operation, bit 1: a denormal operand
};

Remainder truncated_remainder(const Extended& x, const Extended& y);   // FPREM: x - y * (x / y cut to a whole number)
Remainder nearest_remainder(const Extended& x, const Extended& y);     // FPREM1: x - y * (x / y rounded to the nearest whole number, a half to the even one)

}  // namespace cb::x87
