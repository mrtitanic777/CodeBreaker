#include "build/codegen16/extended.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

namespace cb::build::codegen16 {
namespace {

// A whole number of any length, its lowest 32 bits first.
class Whole {
public:
    explicit Whole(std::uint32_t v) {
        if (v) parts_.push_back(v);
    }
    bool is_zero() const { return parts_.empty(); }
    int bits() const { return is_zero() ? 0 : static_cast<int>(parts_.size()) * 32 - std::countl_zero(parts_.back()); }
    void times_plus(std::uint32_t by, std::uint32_t plus) {
        std::uint64_t carry = plus;
        for (std::uint32_t& p : parts_) {
            carry += static_cast<std::uint64_t>(p) * by;
            p = static_cast<std::uint32_t>(carry);
            carry >>= 32;
        }
        if (carry) parts_.push_back(static_cast<std::uint32_t>(carry));
    }
    void shift_left(int by) {
        for (; by >= 31; by -= 31) times_plus(1u << 31, 0);
        times_plus(1u << by, 0);
    }
    bool at_least(const Whole& o) const {
        if (parts_.size() != o.parts_.size()) return parts_.size() > o.parts_.size();
        return !std::lexicographical_compare(parts_.rbegin(), parts_.rend(), o.parts_.rbegin(), o.parts_.rend());
    }
    void take_off(const Whole& o) {   // (which is no larger)
        std::int64_t borrow = 0;
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            std::int64_t d = static_cast<std::int64_t>(parts_[i]) - (i < o.parts_.size() ? o.parts_[i] : 0) + borrow;
            borrow = d < 0 ? -1 : 0;
            parts_[i] = static_cast<std::uint32_t>(d);
        }
        while (!parts_.empty() && parts_.back() == 0) parts_.pop_back();
    }

private:
    std::vector<std::uint32_t> parts_;
};

constexpr int kBias = 16383;

Extended put_together(bool negative, int exponent, std::uint64_t mantissa) {
    Extended out{};
    for (std::size_t i = 0; i < 8; ++i) out[i] = static_cast<std::uint8_t>(mantissa >> (8 * i));
    out[8] = static_cast<std::uint8_t>(exponent);
    out[9] = static_cast<std::uint8_t>((exponent >> 8) | (negative ? 0x80 : 0));
    return out;
}

// top / bottom, both more than 0.
Extended divided(bool negative, Whole top, Whole bottom) {
    int exponent = top.bits() - bottom.bits();   // (the quotient is from 2^(exponent-1) up to 2^(exponent+1))
    if (exponent > 0) bottom.shift_left(exponent);
    else top.shift_left(-exponent);
    if (!top.at_least(bottom)) {
        top.shift_left(1);
        --exponent;
    }
    int digits = 64;
    if (exponent < 1 - kBias) digits -= 1 - kBias - exponent;   // (so small that it has fewer)
    std::uint64_t mantissa = 0;
    for (int i = 0; i < digits; ++i) {
        mantissa <<= 1;
        if (top.at_least(bottom)) {
            top.take_off(bottom);
            mantissa |= 1;
        }
        top.shift_left(1);
    }
    if (digits < 0) return put_together(negative, 0, 0);
    // (what is left is twice the rest, or for a number with no digits at all the number itself)
    const bool half_or_more = top.at_least(bottom), more = half_or_more && !bottom.at_least(top);
    if (more || (half_or_more && (mantissa & 1))) {
        if (++mantissa == 0) {
            mantissa = 1ull << 63;
            ++exponent;
        }
    }
    if (exponent > kBias) return put_together(negative, 0x7FFF, 1ull << 63);
    return put_together(negative, digits < 64 ? static_cast<int>(mantissa >> 63) : exponent + kBias, mantissa);
}

}  // namespace

Extended extended_of(std::string_view decimal) {
    std::size_t i = 0;
    const bool negative = !decimal.empty() && decimal[0] == '-';
    if (!decimal.empty() && (decimal[0] == '-' || decimal[0] == '+')) ++i;
    Whole digits(0);
    int tens = 0;
    bool after_point = false;
    for (; i < decimal.size(); ++i) {
        const char c = decimal[i];
        if (c == '.') after_point = true;
        else if (c >= '0' && c <= '9') {
            if (digits.is_zero()) digits = Whole(static_cast<std::uint32_t>(c - '0'));
            else digits.times_plus(10, static_cast<std::uint32_t>(c - '0'));
            tens -= after_point ? 1 : 0;
        } else break;
    }
    if (i < decimal.size() && (decimal[i] == 'e' || decimal[i] == 'E')) {
        ++i;
        const bool down = i < decimal.size() && decimal[i] == '-';
        if (i < decimal.size() && (decimal[i] == '-' || decimal[i] == '+')) ++i;
        int e = 0;
        for (; i < decimal.size() && decimal[i] >= '0' && decimal[i] <= '9'; ++i) e = std::min(e * 10 + (decimal[i] - '0'), 20000);
        tens += down ? -e : e;
    }
    if (digits.is_zero()) return put_together(negative, 0, 0);
    Whole bottom(1);
    for (int n = tens; n < 0; ++n) bottom.times_plus(10, 0);
    for (int n = tens; n > 0; --n) digits.times_plus(10, 0);
    return divided(negative, std::move(digits), std::move(bottom));
}

Extended extended_of(double value) {
    const bool negative = std::signbit(value);
    if (value == 0.0) return put_together(negative, 0, 0);
    if (std::isinf(value)) return put_together(negative, 0x7FFF, 1ull << 63);
    if (std::isnan(value)) return put_together(negative, 0x7FFF, 3ull << 62);
    int exponent = 0;
    const double fraction = std::frexp(std::fabs(value), &exponent);   // from 0.5 up to 1
    return put_together(negative, exponent - 1 + kBias, static_cast<std::uint64_t>(std::ldexp(fraction, 64)));
}

}  // namespace cb::build::codegen16
