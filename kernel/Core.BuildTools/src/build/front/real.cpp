#include "build/front/real.hpp"

#include <bit>
#include <cmath>
#include <limits>
#include <utility>

#include "build/front/target.hpp"

namespace cb::build::front {
namespace {

constexpr std::uint64_t kTop = std::uint64_t{1} << 63;
constexpr int kBias = 16383, kLeast = 1 - kBias;    // of the 8087's numbers of 10 bytes

struct Wide {
    std::uint64_t high = 0, low = 0;
};

Wide multiplied(std::uint64_t a, std::uint64_t b) {
    const std::uint64_t a0 = a & 0xFFFFFFFF, a1 = a >> 32, b0 = b & 0xFFFFFFFF, b1 = b >> 32;
    const std::uint64_t low = a0 * b0, x = a1 * b0 + (low >> 32), y = a0 * b1 + (x & 0xFFFFFFFF);
    return {a1 * b1 + (x >> 32) + (y >> 32), y << 32 | (low & 0xFFFFFFFF)};
}

// Shifted to the right; its lowest bit is set when anything was lost.
Wide shifted(Wide v, unsigned by) {
    if (by == 0) return v;
    if (by >= 128) return {0, (v.high | v.low) != 0 ? std::uint64_t{1} : 0};
    Wide out;
    std::uint64_t lost = 0;
    if (by >= 64) {
        const unsigned rest = by - 64;
        out.low = v.high >> rest;
        lost = v.low | (rest != 0 ? v.high << (64 - rest) : 0);
    } else {
        out.high = v.high >> by;
        out.low = v.low >> by | v.high << (64 - by);
        lost = v.low << (64 - by);
    }
    if (lost != 0) out.low |= 1;
    return out;
}

}  // namespace

Real Real::special(Kind kind, bool is_negative) {
    Real r;
    r.kind_ = kind;
    r.is_negative_ = is_negative;
    return r;
}

// high:low / 2^127 * 2^exponent with so many digits, the even one of two as near.
Real Real::rounded(bool is_negative, int exponent, std::uint64_t high, std::uint64_t low, int digits) {
    if (high == 0 && low == 0) return special(Kind::Zero, is_negative);
    if (high == 0) {
        high = std::exchange(low, 0);
        exponent -= 64;
    }
    if (const int by = std::countl_zero(high); by != 0) {
        high = high << by | low >> (64 - by);
        low <<= by;
        exponent -= by;
    }
    const std::uint64_t unit = std::uint64_t{1} << (64 - digits);   // (0 for no digits at all: never asked)
    const std::uint64_t below = high & (unit - 1), half = unit >> 1;
    const bool is_half = digits == 64 ? low == kTop : below == half && low == 0;
    const bool is_more = digits == 64 ? low > kTop : below > half || (below == half && low != 0);
    high -= below;
    if (is_more || (is_half && (high & unit) != 0)) {
        high += unit;
        if (high == 0) {
            high = kTop;
            ++exponent;
        }
    }
    if (exponent > kBias) return special(Kind::Infinite, is_negative);
    if (exponent < kLeast - 64) return special(Kind::Zero, is_negative);
    Real r = special(Kind::Finite, is_negative);
    r.exponent_ = exponent;
    r.mantissa_ = high;
    return r;
}

Real::Real(double value) : Real(codegen16::extended_of(value)) {}

Real::Real(const codegen16::Extended& bytes) {
    std::uint64_t mantissa = 0;
    for (std::size_t i = 8; i-- > 0;) mantissa = mantissa << 8 | bytes[i];
    const int exponent = (bytes[9] & 0x7F) << 8 | bytes[8];
    const bool is_negative = (bytes[9] & 0x80) != 0;
    if (exponent == 0x7FFF) *this = special(mantissa == kTop ? Kind::Infinite : Kind::NoNumber, is_negative);
    else *this = rounded(is_negative, exponent == 0 ? kLeast : exponent - kBias, mantissa, 0, 64);
}

Real Real::of_whole(std::uint64_t magnitude, bool is_negative) { return rounded(is_negative && magnitude != 0, 63, magnitude, 0, 64); }

std::strong_ordering Real::by_size(const Real& a, const Real& b) {
    const auto rank = [](const Real& r) { return r.kind_ == Kind::Zero ? 0 : r.kind_ == Kind::Finite ? 1 : 2; };
    if (const auto order = rank(a) <=> rank(b); order != 0) return order;
    if (a.kind_ != Kind::Finite) return std::strong_ordering::equal;
    if (const auto order = a.exponent_ <=> b.exponent_; order != 0) return order;
    return a.mantissa_ <=> b.mantissa_;
}

std::partial_ordering operator<=>(const Real& a, const Real& b) {
    if (a.kind_ == Real::Kind::NoNumber || b.kind_ == Real::Kind::NoNumber) return std::partial_ordering::unordered;
    if (a.is_zero() && b.is_zero()) return std::partial_ordering::equivalent;
    const bool a_below = a.is_negative_ && !a.is_zero(), b_below = b.is_negative_ && !b.is_zero();
    if (a_below != b_below) return a_below ? std::partial_ordering::less : std::partial_ordering::greater;
    return a_below ? Real::by_size(b, a) : Real::by_size(a, b);
}

Real Real::sum(const Real& a, const Real& b, Digits digits) {
    if (a.kind_ == Kind::NoNumber || b.kind_ == Kind::NoNumber) return special(Kind::NoNumber, false);
    if (a.is_infinite() || b.is_infinite()) {
        if (a.is_infinite() && b.is_infinite() && a.is_negative_ != b.is_negative_) return special(Kind::NoNumber, false);
        return a.is_infinite() ? a : b;
    }
    if (a.is_zero() && b.is_zero()) return special(Kind::Zero, a.is_negative_ && b.is_negative_);
    if (a.is_zero() || b.is_zero()) {
        const Real& r = a.is_zero() ? b : a;
        return rounded(r.is_negative_, r.exponent_, r.mantissa_, 0, static_cast<int>(digits));
    }
    const bool a_is_larger = by_size(a, b) >= 0;
    const Real &large = a_is_larger ? a : b, &small = a_is_larger ? b : a;
    // (one bit to the right, so that the sum has room)
    const Wide x = shifted({large.mantissa_, 0}, 1), y = shifted({small.mantissa_, 0}, 1 + static_cast<unsigned>(large.exponent_ - small.exponent_));
    Wide out;
    if (a.is_negative_ == b.is_negative_) {
        out.low = x.low + y.low;
        out.high = x.high + y.high + (out.low < x.low ? 1 : 0);
    } else {
        out.low = x.low - y.low;
        out.high = x.high - y.high - (x.low < y.low ? 1 : 0);
        if (out.high == 0 && out.low == 0) return special(Kind::Zero, false);
    }
    return rounded(large.is_negative_, large.exponent_ + 1, out.high, out.low, static_cast<int>(digits));
}

Real Real::product(const Real& a, const Real& b, Digits digits) {
    const bool is_negative = a.is_negative_ != b.is_negative_;
    if (a.kind_ == Kind::NoNumber || b.kind_ == Kind::NoNumber || (a.is_infinite() && b.is_zero()) || (a.is_zero() && b.is_infinite())) return special(Kind::NoNumber, false);
    if (a.is_infinite() || b.is_infinite()) return special(Kind::Infinite, is_negative);
    if (a.is_zero() || b.is_zero()) return special(Kind::Zero, is_negative);
    const Wide out = multiplied(a.mantissa_, b.mantissa_);
    return rounded(is_negative, a.exponent_ + b.exponent_ + 1, out.high, out.low, static_cast<int>(digits));
}

Real Real::quotient(const Real& a, const Real& b, Digits digits) {
    const bool is_negative = a.is_negative_ != b.is_negative_;
    if (a.kind_ == Kind::NoNumber || b.kind_ == Kind::NoNumber || (a.is_infinite() && b.is_infinite()) || (a.is_zero() && b.is_zero())) return special(Kind::NoNumber, false);
    if (a.is_infinite() || b.is_zero()) return special(Kind::Infinite, is_negative);
    if (a.is_zero() || b.is_infinite()) return special(Kind::Zero, is_negative);
    // By hand, a digit at a time: the first 64, then one more and whether anything is left.
    std::uint64_t rest = a.mantissa_, high = 0;
    bool carry = false;             // the rest's 65th bit
    const auto next = [&] {
        const bool fits = carry || rest >= b.mantissa_;
        if (fits) rest -= b.mantissa_;
        carry = (rest & kTop) != 0;
        rest <<= 1;
        return fits;
    };
    int exponent = a.exponent_ - b.exponent_;
    if (rest < b.mantissa_) {
        --exponent;
        carry = true;
        rest <<= 1;
    }
    for (int i = 0; i < 64; ++i) high = high << 1 | (next() ? 1 : 0);
    std::uint64_t low = next() ? kTop : 0;
    if (rest != 0 || carry) low |= 1;
    return rounded(is_negative, exponent, high, low, static_cast<int>(digits));
}

// With the digits of a type whose numbers have fewer below an exponent.
double Real::limited(int digits, int least_exponent) const {
    const double sign = is_negative_ ? -1.0 : 1.0;
    if (kind_ == Kind::Zero) return std::copysign(0.0, sign);
    if (kind_ == Kind::Infinite) return std::copysign(std::numeric_limits<double>::infinity(), sign);
    if (kind_ == Kind::NoNumber) return std::numeric_limits<double>::quiet_NaN();
    if (exponent_ < least_exponent) digits -= least_exponent - exponent_;
    if (digits <= 0) {              // (at most the smallest one, or half of it)
        const bool is_more = digits == 0 && mantissa_ > kTop;
        return std::copysign(is_more ? std::ldexp(1.0, exponent_ + 1) : 0.0, sign);
    }
    const Real r = rounded(is_negative_, exponent_, mantissa_, 0, digits);
    return std::copysign(std::ldexp(static_cast<double>(r.mantissa_ >> 11), r.exponent_ - 52), sign);
}

double Real::to_double() const { return limited(53, -1022); }

float Real::to_float() const {
    const double v = limited(24, -126);
    if (std::isfinite(v) && std::fabs(v) > static_cast<double>(std::numeric_limits<float>::max())) return std::copysign(std::numeric_limits<float>::infinity(), static_cast<float>(is_negative_ ? -1 : 1));
    return static_cast<float>(v);
}

codegen16::Extended Real::to_extended() const {
    if (kind_ != Kind::Finite) return codegen16::extended_of(limited(53, -1022));
    std::uint64_t mantissa = mantissa_;
    int exponent = exponent_ + kBias;
    if (exponent < 1) {             // (so small that it has fewer digits)
        const Wide v = shifted({mantissa, 0}, static_cast<unsigned>(1 - exponent));
        mantissa = v.high + (v.low > kTop || (v.low == kTop && (v.high & 1) != 0) ? 1 : 0);
        exponent = (mantissa & kTop) != 0 ? 1 : 0;
    }
    codegen16::Extended out{};
    for (std::size_t i = 0; i < 8; ++i) out[i] = static_cast<std::uint8_t>(mantissa >> (8 * i));
    out[8] = static_cast<std::uint8_t>(exponent);
    out[9] = static_cast<std::uint8_t>(exponent >> 8 | (is_negative_ ? 0x80 : 0));
    return out;
}

std::optional<std::uint64_t> Real::to_whole() const {
    if (kind_ == Kind::Zero) return 0;
    if (kind_ != Kind::Finite || exponent_ > 63) return std::nullopt;
    const std::uint64_t size = exponent_ < 0 ? 0 : mantissa_ >> (63 - exponent_);
    if (is_negative_ && size > kTop) return std::nullopt;
    return is_negative_ ? 0 - size : size;
}

Real::Digits digits_of(const Target& target) { return target.is_16() ? Real::Digits::All : Real::Digits::OfDouble; }

Real real_of(std::uint64_t value, bool is_unsigned) {
    const bool is_negative = !is_unsigned && (value & kTop) != 0;
    return Real::of_whole(is_negative ? 0 - value : value, is_negative);
}

}  // namespace cb::build::front
