// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/cpu/x87_math.cpp -- the functions of x87_math.hpp.
#include "emulate/cpu/x87_math.hpp"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace cb::emulate::x87_math {
namespace {

using u16 = std::uint16_t;
using u64 = std::uint64_t;

// A number as the sum of two doubles, the second below the first's last bit.
struct Pair {
    double high = 0, low = 0;
};
Pair sum(double a, double b) {
    const double s = a + b, t = s - a;
    return {s, (a - (s - t)) + (b - t)};
}
Pair quick_sum(double a, double b) {   // (a is the larger)
    const double s = a + b;
    return {s, b - (s - a)};
}
Pair product(double a, double b) {
    const auto split = [](double v) {
        const double c = 134217729.0 * v, h = c - (c - v);
        return Pair{h, v - h};
    };
    const double p = a * b;
    const Pair x = split(a), y = split(b);
    return {p, ((x.high * y.high - p) + x.high * y.low + x.low * y.high) + x.low * y.low};
}
Pair operator+(Pair a, Pair b) {
    const Pair s = sum(a.high, b.high), t = sum(a.low, b.low);
    const Pair u = quick_sum(s.high, s.low + t.high);
    return quick_sum(u.high, u.low + t.low);
}
Pair operator-(Pair a) { return {-a.high, -a.low}; }
Pair operator-(Pair a, Pair b) { return a + -b; }
Pair operator*(Pair a, Pair b) {
    const Pair p = product(a.high, b.high);
    return quick_sum(p.high, p.low + (a.high * b.low + a.low * b.high));
}
Pair operator/(Pair a, Pair b) {
    const double q1 = a.high / b.high;
    Pair r = a - b * Pair{q1, 0};
    const double q2 = r.high / b.high;
    r = r - b * Pair{q2, 0};
    return quick_sum(q1, q2) + Pair{r.high / b.high, 0};
}
Pair root(Pair a) {
    const double r = std::sqrt(a.high);
    const Pair rest = a - product(r, r);
    return quick_sum(r, rest.high / (2 * r));
}

constexpr Pair kLn2{0x1.62e42fefa39efp-1, 0x1.abc9e3b39803fp-56};
constexpr Pair kHalfPi{0x1.921fb54442d18p+0, 0x1.1a62633145c07p-54};
constexpr double kHalfPiRest = -0x1.f1976b7ed8fbcp-110;

// ---- the register's format: a sign, 15 bits of exponent, and 64 bits whose first is the integer part
enum class Kind { Zero, Finite, Infinite, NotANumber };
struct Number {
    Kind kind = Kind::Zero;
    bool negative = false;
    int exponent = 0;    // Finite: the value is mantissa * 2^(exponent - 63), the mantissa's first bit set
    u64 mantissa = 0;
};
Number read(const Extended& e) {
    Number n;
    u16 top = 0;
    std::memcpy(&n.mantissa, e.data(), 8);
    std::memcpy(&top, e.data() + 8, 2);
    n.negative = (top & 0x8000) != 0;
    const int biased = top & 0x7FFF;
    if (biased == 0x7FFF) {
        n.kind = (n.mantissa << 1) == 0 ? Kind::Infinite : Kind::NotANumber;
    } else if (n.mantissa != 0) {
        const int shift = std::countl_zero(n.mantissa);
        n.kind = Kind::Finite;
        n.mantissa <<= shift;
        n.exponent = (biased == 0 ? 1 : biased) - 16383 - shift;
    }
    return n;
}
Extended bytes(bool negative, int biased, u64 mantissa) {
    Extended e{};
    const u16 top = static_cast<u16>((negative ? 0x8000 : 0) | biased);
    std::memcpy(e.data(), &mantissa, 8);
    std::memcpy(e.data() + 8, &top, 2);
    return e;
}
Extended infinite(bool negative) { return bytes(negative, 0x7FFF, u64{1} << 63); }
Extended zero(bool negative) { return bytes(negative, 0, 0); }
Extended undefined() { return bytes(true, 0x7FFF, u64{3} << 62); }
Extended quiet(const Extended& e) {
    Extended q = e;
    q[7] |= 0x40;
    return q;
}
// mantissa * 2^(exponent - 63), the mantissa's first bit set.
Extended finite(bool negative, int exponent, u64 mantissa) {
    const int biased = exponent + 16383;
    if (biased >= 0x7FFF) return infinite(negative);
    if (biased > 0) return bytes(negative, biased, mantissa);
    const int shift = 1 - biased;
    if (shift > 64) return zero(negative);
    const u64 kept = shift == 64 ? 0 : mantissa >> shift, lost = shift == 64 ? mantissa : mantissa << (64 - shift), half = u64{1} << 63;
    const u64 rounded = kept + (lost > half || (lost == half && (kept & 1) != 0) ? 1 : 0);
    return bytes(negative, rounded >> 63 != 0 ? 1 : 0, rounded);
}

// |n| / 2^n.exponent, from 1 to 2: exact.
Pair fraction(const Number& n) {
    const u64 high = n.mantissa & ~u64{0x7FF};
    return {std::ldexp(static_cast<double>(high), -63), std::ldexp(static_cast<double>(n.mantissa & 0x7FF), -63)};
}
// The value itself, for an exponent a double has.
Pair value(const Number& n) {
    if (n.kind != Kind::Finite) return {};
    const Pair f = fraction(n);
    const double sign = n.negative ? -1 : 1;
    return {std::ldexp(sign * f.high, n.exponent), std::ldexp(sign * f.low, n.exponent)};
}
// p * 2^extra, rounded to the nearest.
Extended write(Pair p, int extra = 0) {
    if (p.high == 0) return zero(std::signbit(p.high));
    const bool negative = p.high < 0;
    if (negative) p = -p;
    int e = 0;
    const double f = std::frexp(p.high, &e);   // 0.5 to 1
    const double low = std::ldexp(p.low, 64 - e);
    const double whole = std::floor(low), rest = low - whole;
    const u64 high = static_cast<u64>(std::ldexp(f, 53)) << 11;
    u64 mantissa = high + static_cast<u64>(static_cast<std::int64_t>(whole));
    if (whole < 0 && mantissa >> 63 == 0) {   // (the first double was a power of two, and the sum is just below it)
        --e;
        const double twice = std::ldexp(p.low, 64 - e);
        mantissa = static_cast<u64>(static_cast<std::int64_t>(std::nearbyint(twice)));   // 2^64 less the rest
        if (mantissa == 0) {
            ++e;
            mantissa = u64{1} << 63;
        }
        return finite(negative, e - 1 + extra, mantissa);
    }
    if (rest > 0.5 || (rest == 0.5 && (mantissa & 1) != 0))
        if (++mantissa == 0) {
            mantissa = u64{1} << 63;
            ++e;
        }
    return finite(negative, e - 1 + extra, mantissa);
}

// ln((1 + t) / (1 - t)) / t, over the even powers of t.
Pair log_series(Pair t) {
    const Pair square = t * t;
    Pair total{};
    for (int k = 47; k >= 1; k -= 2) total = total * square + Pair{2, 0} / Pair{static_cast<double>(k), 0};
    return total;
}
// log2 of a positive finite number, as a whole number and the rest.
Pair log2_of(const Number& n) {
    Pair f = fraction(n);
    int whole = n.exponent;
    if (f.high > 1.4142135623730951) {
        f = {f.high / 2, f.low / 2};
        ++whole;
    }
    const Pair t = (f - Pair{1, 0}) / (f + Pair{1, 0});
    return Pair{static_cast<double>(whole), 0} + t * log_series(t) / kLn2;
}

int sign_of(const Number& n) { return n.negative ? -1 : 1; }

// y * l, for a logarithm that is a finite number and any y that is one.
Extended times(const Number& y, Pair l) {
    if (y.kind == Kind::Zero || l.high == 0) return zero(y.negative != (l.high < 0 || std::signbit(l.high)));
    const Pair p = fraction(y) * l;
    return write(y.negative ? -p : p, y.exponent);
}

// The sine and the cosine of an angle within a quarter of pi of zero.
void small_angle(Pair r, Pair& sine, Pair& cosine) {
    const Pair square = r * r;
    Pair s{1, 0}, c{1, 0};
    for (int k = 27; k >= 3; k -= 2) s = Pair{1, 0} - s * square / Pair{static_cast<double>(k * (k - 1)), 0};
    for (int k = 28; k >= 2; k -= 2) c = Pair{1, 0} - c * square / Pair{static_cast<double>(k * (k - 1)), 0};
    sine = s * r;
    cosine = c;
}

}  // namespace

Extended two_to_the_power_less_one(const Extended& x) {
    const Number n = read(x);
    if (n.kind == Kind::NotANumber) return quiet(x);
    if (n.kind != Kind::Finite) return n.kind == Kind::Infinite && n.negative ? bytes(true, 16383, u64{1} << 63) : x;
    if (n.exponent > 0 || (n.exponent == 0 && n.mantissa != u64{1} << 63)) return x;
    if (n.exponent < -70) return times(n, kLn2);   // (nothing of the second term is left)
    const Pair t = value(n) * kLn2;
    Pair total{1, 0};
    for (int k = 30; k >= 2; --k) total = Pair{1, 0} + total * t / Pair{static_cast<double>(k), 0};
    return write(total * t);
}

Extended y_log2(const Extended& x, const Extended& y) {
    const Number a = read(x), b = read(y);
    if (a.kind == Kind::NotANumber) return quiet(x);
    if (b.kind == Kind::NotANumber) return quiet(y);
    if (a.negative && a.kind != Kind::Zero) return undefined();
    if (a.kind == Kind::Zero) return b.kind == Kind::Zero ? undefined() : infinite(!b.negative);
    if (a.kind == Kind::Infinite) return b.kind == Kind::Zero ? undefined() : infinite(b.negative);
    const Pair l = log2_of(a);
    if (b.kind == Kind::Infinite) return l.high == 0 ? undefined() : infinite(b.negative != (l.high < 0));
    return times(b, l);
}

Extended y_log2_of_one_more(const Extended& x, const Extended& y) {
    const Number a = read(x), b = read(y);
    if (a.kind == Kind::NotANumber) return quiet(x);
    if (b.kind == Kind::NotANumber) return quiet(y);
    if (a.kind == Kind::Infinite) return a.negative || b.kind == Kind::Zero ? undefined() : infinite(b.negative);
    if (a.kind == Kind::Zero) return b.kind == Kind::Infinite ? undefined() : zero(a.negative != b.negative);
    if (b.kind == Kind::Infinite) return infinite(a.negative != b.negative);
    if (a.exponent < -70) {   // log2(1 + x) is x / ln 2, and x may be smaller than any double
        const Pair p = fraction(a) * fraction(b) / kLn2;
        return write(sign_of(a) * sign_of(b) < 0 ? -p : p, a.exponent + b.exponent);
    }
    const Pair v = value(a);
    if (a.exponent >= -1) {   // (the processor is defined to about 0.3 only)
        const Pair more = v + Pair{1, 0};
        return more.high < 0 ? undefined() : y_log2(write(more), y);
    }
    const Pair t = v / (v + Pair{2, 0});
    return times(b, t * log_series(t) / kLn2);
}

Extended angle(const Extended& y, const Extended& x) {
    const Number a = read(y), b = read(x);
    if (b.kind == Kind::NotANumber) return quiet(x);
    if (a.kind == Kind::NotANumber) return quiet(y);
    const auto signed_as_y = [&](Pair p) { return write(a.negative ? -p : p); };
    const Pair pi{2 * kHalfPi.high, 2 * kHalfPi.low}, quarter{kHalfPi.high / 2, kHalfPi.low / 2};
    if (a.kind == Kind::Infinite && b.kind == Kind::Infinite) return signed_as_y(b.negative ? pi - quarter : quarter);
    if (a.kind == Kind::Zero || b.kind == Kind::Infinite) return b.negative ? signed_as_y(pi) : zero(a.negative);
    if (a.kind == Kind::Infinite || b.kind == Kind::Zero) return signed_as_y(kHalfPi);
    const int apart = a.exponent - b.exponent;
    if (apart > 70) return signed_as_y(kHalfPi);
    if (apart < -70) {
        if (b.negative) return signed_as_y(pi);
        return write(a.negative ? -(fraction(a) / fraction(b)) : fraction(a) / fraction(b), apart);
    }
    const Pair up = fraction(a), over = fraction(b);
    const Pair p{std::ldexp(up.high, apart), std::ldexp(up.low, apart)};
    const bool steep = p.high > over.high || (p.high == over.high && p.low > over.low);
    Pair t = steep ? over / p : p / over;   // 0 to 1
    for (int k = 0; k < 3; ++k) t = t / (Pair{1, 0} + root(Pair{1, 0} + t * t));   // the angle halved, three times
    const Pair square = t * t;
    Pair total{};
    for (int k = 43; k >= 1; k -= 2) total = Pair{1, 0} / Pair{static_cast<double>(k), 0} - total * square;
    total = total * t;
    total = {8 * total.high, 8 * total.low};
    if (steep) total = kHalfPi - total;
    return signed_as_y(b.negative ? pi - total : total);
}

Extended scale(const Extended& x, const Extended& by) {
    const Number a = read(x), b = read(by);
    if (a.kind == Kind::NotANumber) return quiet(x);
    if (b.kind == Kind::NotANumber) return quiet(by);
    if (b.kind == Kind::Infinite) {
        if (b.negative) return a.kind == Kind::Infinite ? undefined() : zero(a.negative);
        return a.kind == Kind::Zero ? undefined() : infinite(a.negative);
    }
    if (a.kind != Kind::Finite || b.kind == Kind::Zero || b.exponent < 0) return x;
    const int n = b.exponent > 16 ? 0x20000 : static_cast<int>(b.mantissa >> (63 - b.exponent));
    return finite(a.negative, a.exponent + (b.negative ? -n : n), a.mantissa);
}

SineCosine sine_cosine(const Extended& x) {
    const Number n = read(x);
    const Extended one = bytes(false, 16383, u64{1} << 63);
    if (n.kind == Kind::NotANumber) return {true, quiet(x), quiet(x), quiet(x)};
    if (n.kind == Kind::Infinite) return {true, undefined(), undefined(), undefined()};
    if (n.kind == Kind::Zero || n.exponent < -40) return {true, x, one, x};   // (the angle itself, to the register's last bit)
    if (n.exponent >= 63) return {false, x, x, x};
    const Pair v = value(n);
    double quarters = std::nearbyint(v.high / kHalfPi.high);
    const auto less = [&](double count) { return ((v - product(count, kHalfPi.high)) - product(count, kHalfPi.low)) - product(count, kHalfPiRest); };
    Pair r = less(quarters);
    if (const double more = std::nearbyint(r.high / kHalfPi.high); more != 0) {   // (the count itself is longer than a double)
        r = ((r - product(more, kHalfPi.high)) - product(more, kHalfPi.low)) - product(more, kHalfPiRest);
        quarters = std::fmod(quarters, 4) + more;
    }
    Pair s, c;
    small_angle(r, s, c);
    const int turn = static_cast<int>(std::fmod(std::fmod(quarters, 4) + 4, 4));
    if (turn == 1) {
        const Pair old = s;
        s = c, c = -old;
    } else if (turn == 2) {
        s = -s, c = -c;
    } else if (turn == 3) {
        const Pair old = s;
        s = -c, c = old;
    }
    return {true, write(s), write(c), write(s / c)};
}

}  // namespace cb::emulate::x87_math
