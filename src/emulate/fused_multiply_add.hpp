// emulate/fused_multiply_add.hpp -- x * y + z with one rounding, the same on every compiler and C library.
//
// The emulators of the cores with a fused multiply-add (AArch64 and ARM NEON, SH-4) used std::fma, and a C library's fma is not always the correctly rounded one: the MinGW-w64
// runtime on the old msvcrt computes it in two roundings and is a unit in the last place off in some 7 of 100 random cases, so a core and the instruction it emulates disagreed
// under GCC and not under MSVC. fused_multiply_add() is std::fma where the library's is exact, and the PowerPC unit's exact arithmetic (powerpc_fpu.hpp: a 128-bit significand
// rounded once, no host floating point) where it is not: the library is tried once, on a few thousand operand triples, the first time it is used.
#pragma once

namespace cb::emulate {

double fused_multiply_add(double x, double y, double z);
float fused_multiply_add(float x, float y, float z);

}  // namespace cb::emulate
