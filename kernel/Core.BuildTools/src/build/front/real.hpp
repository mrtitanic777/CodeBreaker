// A floating number the compiler works with: as many digits as the 8087 has, and any exponent it has. Constants are not rounded to their type
// before they are written somewhere, as Microsoft's compilers have it: 0.1f * 3 is worked out with all digits of 0.1f.
#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string_view>

#include "build/codegen16/extended.hpp"

namespace cb::build::front {

class Real {
public:
    // How many binary digits an operation keeps: Microsoft's compilers for 16 bits work with all of the coprocessor's, those for 32 with a double's.
    enum class Digits : std::uint8_t { OfDouble = 53, All = 64 };

    constexpr Real() = default;
    explicit Real(double value);
    explicit Real(const codegen16::Extended& bytes);
    static Real of_whole(std::uint64_t magnitude, bool is_negative);
    // "12.5e-3", rounded to the nearest number of 64 digits.
    static Real read(std::string_view decimal) { return Real(codegen16::extended_of(decimal)); }

    bool is_zero() const { return kind_ == Kind::Zero; }
    bool is_negative() const { return is_negative_; }
    bool is_infinite() const { return kind_ == Kind::Infinite; }

    friend Real operator-(Real v) {
        v.is_negative_ = !v.is_negative_;
        return v;
    }
    static Real sum(const Real& a, const Real& b, Digits digits);
    static Real product(const Real& a, const Real& b, Digits digits);
    static Real quotient(const Real& a, const Real& b, Digits digits);
    friend std::partial_ordering operator<=>(const Real& a, const Real& b);
    friend bool operator==(const Real& a, const Real& b) { return (a <=> b) == std::partial_ordering::equivalent; }

    // The same bits: 0 and -0 are two.
    bool is_same_as(const Real& o) const { return kind_ == o.kind_ && is_negative_ == o.is_negative_ && exponent_ == o.exponent_ && mantissa_ == o.mantissa_; }

    // Rounded to the nearest one the type has; what is too large is infinite.
    double to_double() const;
    float to_float() const;
    codegen16::Extended to_extended() const;
    // Without what stands behind the point, as 64 bits; nullopt when it is too large for them.
    std::optional<std::uint64_t> to_whole() const;

private:
    enum class Kind : std::uint8_t { Zero, Finite, Infinite, NoNumber };

    static Real special(Kind kind, bool is_negative);
    static Real rounded(bool is_negative, int exponent, std::uint64_t high, std::uint64_t low, int digits);
    double limited(int digits, int least_exponent) const;
    // Which of the two is larger, their signs aside.
    static std::strong_ordering by_size(const Real& a, const Real& b);

    Kind kind_ = Kind::Zero;
    bool is_negative_ = false;
    int exponent_ = 0;              // the number is mantissa / 2^63 * 2^exponent
    std::uint64_t mantissa_ = 0;    // its highest bit is set
};

struct Target;
Real::Digits digits_of(const Target& target);
// A whole number, extended to 64 bits as its type is.
Real real_of(std::uint64_t value, bool is_unsigned);

}  // namespace cb::build::front
