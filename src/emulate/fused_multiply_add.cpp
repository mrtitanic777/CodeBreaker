// emulate/fused_multiply_add.cpp -- see fused_multiply_add.hpp.
#include "emulate/fused_multiply_add.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

#include "emulate/powerpc_fpu.hpp"

namespace cb::emulate {
namespace {

namespace fpu = powerpc::fpu;

// Round to nearest even, no exceptions enabled (a zeroed FPSCR): fpu::execute(Madd) is a * c + b exactly, rounded once to double, or to single when `single`.
template <typename T>
T exact(T x, T y, T z) {
    // A NaN, or an infinite factor: the product is a NaN or an infinity, and the host's own multiplication and addition give the fused result.
    if (std::isnan(x) || std::isnan(y) || std::isnan(z) || std::isinf(x) || std::isinf(y)) return x * y + z;
    // Finite factors and an infinite addend: the product is finite however large (the host's x * y could overflow to the opposite infinity), so the addend is the result.
    if (std::isinf(z)) return z;
    // A zero factor: the product is an exact zero.
    if (x == T(0) || y == T(0)) return x * y + z;
    std::uint32_t fpscr = 0;
    const auto bits = [](T v) { return std::bit_cast<std::uint64_t>(static_cast<double>(v)); };
    const std::uint64_t r = fpu::execute(fpscr, fpu::Op::Madd, sizeof(T) == sizeof(float), bits(x), bits(z), bits(y)).bits;
    return static_cast<T>(std::bit_cast<double>(r));
}

struct Probe {
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    std::uint64_t next() {   // (splitmix64)
        std::uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    // A double of random significand and sign, with the exponent `exponent` (unbiased).
    double value(int exponent) {
        const std::uint64_t r = next();
        return std::bit_cast<double>((r & 0x800FFFFFFFFFFFFFull) | (static_cast<std::uint64_t>(exponent + 1023) << 52));
    }
};

// Does the library's fma give the exact one's result on operands whose sum lands near the product (the cases where a second rounding shows), and on the edges (a product that
// overflows beside an infinite addend, an infinity times a zero)?
template <typename T>
bool library_is_exact() {
    using Bits = std::conditional_t<sizeof(T) == 8, std::uint64_t, std::uint32_t>;
    const auto same = [](T a, T b) { return (std::isnan(a) && std::isnan(b)) || std::bit_cast<Bits>(a) == std::bit_cast<Bits>(b); };
    constexpr T big = std::numeric_limits<T>::max(), inf = std::numeric_limits<T>::infinity();
    const T edges[][3] = {{big, big, -inf}, {big, big, big}, {-big, big, inf}, {inf, T(0), T(1)}, {T(0), T(1), -T(0)}, {T(1), T(1), std::numeric_limits<T>::quiet_NaN()}, {big, T(2), -big}};
    for (const auto& e : edges)
        if (!same(std::fma(e[0], e[1], e[2]), exact(e[0], e[1], e[2]))) return false;
    Probe p;
    for (unsigned n = 0; n < 4096; ++n) {
        const int ex = static_cast<int>(p.next() % 41) - 20, ey = static_cast<int>(p.next() % 41) - 20;
        const int ez = ex + ey + static_cast<int>(p.next() % 9) - 4;
        const T x = static_cast<T>(p.value(ex)), y = static_cast<T>(p.value(ey)), z = static_cast<T>(p.value(ez));
        if (!same(std::fma(x, y, z), exact(x, y, z))) return false;
    }
    return true;
}

}  // namespace

double fused_multiply_add(double x, double y, double z) {
    static const bool library = library_is_exact<double>();
    return library ? std::fma(x, y, z) : exact(x, y, z);
}

float fused_multiply_add(float x, float y, float z) {
    static const bool library = library_is_exact<float>();
    return library ? std::fmaf(x, y, z) : exact(x, y, z);
}

}  // namespace cb::emulate
