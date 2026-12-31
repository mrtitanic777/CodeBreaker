// cb-unity: alone
// core/x87_remainder.hpp: a long division, a bit at a time as the processor does it. Nothing of it is rounded: a remainder always fits.
#include "core/x87_remainder.hpp"

#include <bit>
#include <cstring>

namespace cb::x87 {

namespace {

constexpr std::uint64_t kFirstBit = std::uint64_t{1} << 63, kQuietBit = std::uint64_t{1} << 62;
constexpr int kNoNumber = 0x7FFF;   // the exponent of infinity and of what is no number
constexpr std::uint16_t kInvalid = 1, kDenormal = 2, kC0 = 0x100, kC1 = 0x200, kC2 = 0x400, kC3 = 0x4000;

struct Number {
    bool negative = false;
    int exponent = 0;             // as the register has it; for a number too small for that, lower than the register can say
    std::uint64_t mantissa = 0;   // its first bit set, or 0
    bool denormal = false;

    bool infinite() const { return exponent == kNoNumber && mantissa == kFirstBit; }
    bool none() const { return exponent == kNoNumber && mantissa != kFirstBit; }
};

Number read(const Extended& e) {
    Number n;
    std::uint16_t top = 0;
    std::memcpy(&n.mantissa, e.data(), 8);
    std::memcpy(&top, e.data() + 8, 2);
    n.negative = (top & 0x8000) != 0;
    n.exponent = top & kNoNumber;
    if (n.exponent == 0 && n.mantissa != 0) {
        n.denormal = true;
        const int shift = std::countl_zero(n.mantissa);
        n.mantissa <<= shift;
        n.exponent = 1 - shift;
    }
    return n;
}

// Neither zero, small nor infinite, yet its first bit is not set: no processor since the 387 takes it.
bool unsupported(const Number& n) { return n.exponent > 0 && (n.mantissa & kFirstBit) == 0; }

Extended written(bool negative, int exponent, std::uint64_t mantissa) {
    if (mantissa != 0 && exponent <= 0) {
        mantissa >>= 1 - exponent;
        exponent = 0;
    }
    Extended e{};
    const auto top = static_cast<std::uint16_t>((negative ? 0x8000 : 0) | (mantissa == 0 ? 0 : exponent));
    std::memcpy(e.data(), &mantissa, 8);
    std::memcpy(e.data() + 8, &top, 2);
    return e;
}

// What is no number comes back quiet; of two, the one with the larger mantissa.
Remainder without_a_number(const Extended& x, const Extended& y, const Number& a, const Number& b) {
    const bool takes_y = !a.none() || (b.none() && (b.mantissa > a.mantissa || (b.mantissa == a.mantissa && a.negative && !b.negative)));
    Remainder r{takes_y ? y : x, 0};
    if ((a.none() && (a.mantissa & kQuietBit) == 0) || (b.none() && (b.mantissa & kQuietBit) == 0)) r.status = kInvalid;
    r.value[7] |= 0x40;
    return r;
}

Remainder remainder(const Extended& x, const Extended& y, bool to_nearest) {
    const Number a = read(x), b = read(y);
    const Remainder invalid{{0, 0, 0, 0, 0, 0, 0, 0xC0, 0xFF, 0xFF}, kInvalid};
    if (unsupported(a) || unsupported(b)) return invalid;
    if (a.none() || b.none()) return without_a_number(x, y, a, b);
    if (a.infinite() || b.mantissa == 0) return invalid;
    const std::uint16_t denormal = a.denormal || b.denormal ? kDenormal : 0;
    const int apart = a.exponent - b.exponent;
    if (a.mantissa == 0 || b.infinite() || apart < (to_nearest ? -1 : 0)) return {written(a.negative, a.exponent, a.mantissa), denormal};

    // As much of the quotient as one instruction gives: all of it below 64 bits, else its first 32 to 63 and one.
    const bool done = apart < 64;
    const int steps = done ? apart + 1 : 33 + apart % 32;
    std::uint64_t rest = a.mantissa, quotient = 0;
    const int exponent = apart < 0 ? a.exponent : b.exponent + apart + 1 - steps;   // (of the rest: its units are the last places of this)
    bool carry = false;
    for (int i = 0; i < steps; ++i) {
        if (i > 0) {
            carry = (rest & kFirstBit) != 0;
            rest <<= 1;
        }
        quotient <<= 1;
        if (carry || rest >= b.mantissa) {
            rest -= b.mantissa;
            quotient |= 1;
        }
    }
    bool negative = a.negative;
    if (to_nearest && done) {   // which is nearer, this multiple of y or the next?
        const bool next = apart < 0 ? rest > b.mantissa : rest > b.mantissa - rest || (rest == b.mantissa - rest && (quotient & 1) != 0);
        if (next) {   // (x below y: y has twice the units of x's last place)
            rest = apart < 0 ? b.mantissa - (rest - b.mantissa) : b.mantissa - rest;
            ++quotient;
            negative = !negative;
        }
    }
    Remainder r;
    r.status = denormal;
    if (done) r.status = static_cast<std::uint16_t>(r.status | ((quotient & 4) != 0 ? kC0 : 0) | ((quotient & 2) != 0 ? kC3 : 0) | ((quotient & 1) != 0 ? kC1 : 0));
    else r.status |= kC2;
    if (rest == 0) {
        r.value = written(a.negative, 0, 0);
    } else {
        const int shift = std::countl_zero(rest);
        r.value = written(negative, exponent - shift, rest << shift);
    }
    return r;
}

}  // namespace

Remainder truncated_remainder(const Extended& x, const Extended& y) { return remainder(x, y, false); }
Remainder nearest_remainder(const Extended& x, const Extended& y) { return remainder(x, y, true); }

}  // namespace cb::x87
