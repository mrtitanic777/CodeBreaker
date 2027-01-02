// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/cpu/x87_arithmetic.cpp -- the functions of x87_arithmetic.hpp.
#include "emulate/cpu/x87_arithmetic.hpp"

#include <bit>
#include <cstring>

namespace cb::emulate::x87_arithmetic {
namespace {

using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

constexpr u64 kTop = u64{1} << 63, kQuietBit = u64{1} << 62;
constexpr int kBias = 16383, kLeast = -16382, kMost = 16383;   // the exponents of a register

// ---- 128 bits
struct Wide {
    u64 high = 0, low = 0;
    bool operator==(const Wide&) const = default;
};
bool less(Wide a, Wide b) { return a.high != b.high ? a.high < b.high : a.low < b.low; }
Wide plus(Wide a, Wide b) {
    const u64 low = a.low + b.low;
    return {a.high + b.high + (low < a.low ? 1 : 0), low};
}
Wide minus(Wide a, Wide b) { return {a.high - b.high - (a.low < b.low ? 1 : 0), a.low - b.low}; }
Wide left(Wide a, int n) {
    if (n == 0) return a;
    return n >= 64 ? Wide{a.low << (n - 64), 0} : Wide{(a.high << n) | (a.low >> (64 - n)), a.low << n};
}
// The bits that fall out leave a 1 in the last place, so that rounding still knows of them.
Wide right_kept(Wide a, int n) {
    if (n == 0) return a;
    if (n >= 128) return {0, (a.high | a.low) != 0 ? u64{1} : 0};
    if (n >= 64) {
        const u64 lost = a.low | (n == 64 ? 0 : a.high << (128 - n));
        return {0, (a.high >> (n - 64)) | (lost != 0 ? 1 : 0)};
    }
    return {a.high >> n, (a.high << (64 - n)) | (a.low >> n) | ((a.low << (64 - n)) != 0 ? 1 : 0)};
}
Wide product(u64 a, u64 b) {
    const u64 a1 = a >> 32, a0 = a & 0xFFFFFFFF, b1 = b >> 32, b0 = b & 0xFFFFFFFF;
    const u64 low = a0 * b0, one = a1 * b0 + (low >> 32), other = a0 * b1 + (one & 0xFFFFFFFF);
    return {a1 * b1 + (one >> 32) + (other >> 32), (other << 32) | (low & 0xFFFFFFFF)};
}
// n / d, where n.high < d: the quotient has 64 bits.
u64 quotient(Wide n, u64 d, u64& rest) {
    u64 q = 0, r = n.high;
    for (int i = 63; i >= 0; --i) {
        const bool over = (r & kTop) != 0;
        r = (r << 1) | ((n.low >> i) & 1);
        q <<= 1;
        if (over || r >= d) {
            r -= d;
            q |= 1;
        }
    }
    rest = r;
    return q;
}

// ---- a number taken apart: bits * 2^(exponent - 63), the highest bit set
enum class Kind : std::uint8_t { Zero, Finite, Infinite, Quiet, Signalling, Unsupported };
struct Number {
    Kind kind = Kind::Zero;
    bool is_negative = false, is_denormal = false;
    int exponent = 0;
    u64 bits = 0;
    bool is_none() const { return kind >= Kind::Quiet; }
};
Number read(const Extended& x) {
    Number n;
    std::memcpy(&n.bits, x.data(), 8);
    const int field = (x[8] | x[9] << 8) & 0x7FFF;
    n.is_negative = (x[9] & 0x80) != 0;
    if (field == 0x7FFF) {
        n.kind = (n.bits & kTop) == 0 ? Kind::Unsupported : (n.bits << 1) == 0 ? Kind::Infinite : (n.bits & kQuietBit) != 0 ? Kind::Quiet : Kind::Signalling;
    } else if (field != 0) {
        n.kind = (n.bits & kTop) == 0 ? Kind::Unsupported : Kind::Finite;
        n.exponent = field - kBias;
    } else if (n.bits != 0) {
        n.kind = Kind::Finite;
        n.is_denormal = true;
        const int empty = std::countl_zero(n.bits);
        n.exponent = kLeast - empty;
        n.bits <<= empty;
    }
    return n;
}
Extended write(bool is_negative, int field, u64 bits) {
    Extended x{};
    std::memcpy(x.data(), &bits, 8);
    x[8] = static_cast<std::uint8_t>(field);
    x[9] = static_cast<std::uint8_t>((field >> 8) | (is_negative ? 0x80 : 0));
    return x;
}
Extended infinite(bool is_negative) { return write(is_negative, 0x7FFF, kTop); }
Extended zero(bool is_negative) { return write(is_negative, 0, 0); }
u16 denormals(const Number& a, const Number& b = {}) { return a.is_denormal || b.is_denormal ? kDenormal : 0; }

// ---- rounding
enum class Rounding : std::uint8_t { Nearest, Down, Up, Cut };
Rounding rounding_of(u16 control) { return static_cast<Rounding>((control >> 10) & 3); }
int digits_of(u16 control) {
    const int field = (control >> 8) & 3;
    return field == 0 ? 24 : field == 2 ? 53 : 64;
}
// Whether the number whose bits behind the last kept one are `rest`, its highest bit worth a half, goes up.
bool goes_up(Wide rest, bool is_odd, bool is_negative, Rounding how) {
    if (rest == Wide{}) return false;
    switch (how) {
    case Rounding::Nearest: return less(Wide{kTop, 0}, rest) || (rest == Wide{kTop, 0} && is_odd);
    case Rounding::Down: return is_negative;
    case Rounding::Up: return !is_negative;
    default: return false;
    }
}

struct Format {
    int digits, least, most;
};
struct Rounded {
    bool is_infinite = false, is_below = false;   // is_below: less than the format's least normal number
    int exponent = 0;
    u64 bits = 0;                                 // (the highest bit is set unless is_below)
    u16 status = 0;
};
Rounded rounded(bool is_negative, int exponent, Wide bits, const Format& f, Rounding how) {
    Rounded r;
    const auto cut = [&](Wide w, bool& up, bool& carries) {   // to f.digits bits from the top
        const int dropped = 64 - f.digits;
        const u64 last = u64{1} << dropped, kept = w.high & ~(last - 1);
        const Wide rest = dropped == 0 ? Wide{w.low, 0} : Wide{(w.high << (64 - dropped)) | (w.low >> dropped), w.low << (64 - dropped)};
        up = goes_up(rest, (kept & last) != 0, is_negative, how);
        r.status = static_cast<u16>((rest == Wide{} ? 0 : kInexact) | (up ? kC1 : 0));
        const u64 made = up ? kept + last : kept;
        carries = up && made == 0;
        return made;
    };
    bool up = false, carries = false;
    u64 made = cut(bits, up, carries);
    r.exponent = exponent + (carries ? 1 : 0);
    r.bits = carries ? kTop : made;
    if (r.exponent < f.least) {   // (rounded with an exponent as small as it likes, it is still too small)
        made = cut(right_kept(bits, f.least - exponent), up, carries);
        r.is_below = (made & kTop) == 0;
        r.exponent = f.least;
        r.bits = made;
        if ((r.status & kInexact) != 0) r.status |= kUnderflow;
    } else if (r.exponent > f.most) {
        const bool to_infinity = how == Rounding::Nearest || (how == Rounding::Up && !is_negative) || (how == Rounding::Down && is_negative);
        r.is_infinite = to_infinity;
        r.exponent = f.most;
        r.bits = ~u64{0} << (64 - f.digits);
        r.status = static_cast<u16>(kOverflow | kInexact | (to_infinity ? kC1 : 0));
    } else if (exponent < f.least) {   // (it was too small, and rounding made it the least normal number)
        made = cut(right_kept(bits, f.least - exponent), up, carries);
    }
    return r;
}
Result finished(bool is_negative, int exponent, Wide bits, u16 control, u16 raised) {
    if (bits == Wide{}) return {zero(is_negative), raised};
    const int empty = bits.high != 0 ? std::countl_zero(bits.high) : 64 + std::countl_zero(bits.low);
    const Rounded r = rounded(is_negative, exponent - empty, left(bits, empty), {digits_of(control), kLeast, kMost}, rounding_of(control));
    const u16 status = static_cast<u16>(raised | r.status);
    if (r.is_infinite) return {infinite(is_negative), status};
    return {write(is_negative, r.is_below ? 0 : r.exponent + kBias, r.bits), status};
}

// ---- what is no number
Extended quieted(const Number& n) { return write(n.is_negative, 0x7FFF, n.bits | kQuietBit); }
Result none_of(const Number& a, const Number& b) {
    if (a.kind == Kind::Unsupported || b.kind == Kind::Unsupported) return {kNoNumber, kInvalid};
    const u16 status = a.kind == Kind::Signalling || b.kind == Kind::Signalling ? kInvalid : 0;
    if (!b.is_none()) return {quieted(a), status};
    if (!a.is_none()) return {quieted(b), status};
    if (a.kind != b.kind) return {quieted(a.kind == Kind::Quiet ? a : b), status};
    if (a.bits != b.bits) return {quieted(a.bits > b.bits ? a : b), status};
    return {quieted(a.is_negative ? b : a), status};
}
Result none_of(const Number& a) { return none_of(a, Number{}); }

Result sum(const Number& a, Number b, bool subtracts, u16 control) {
    if (a.is_none() || b.is_none()) return none_of(a, b);
    b.is_negative ^= subtracts;
    const u16 raised = denormals(a, b);
    if (a.kind == Kind::Infinite || b.kind == Kind::Infinite) {
        if (a.kind == b.kind && a.is_negative != b.is_negative) return {kNoNumber, kInvalid};
        return {infinite(a.kind == Kind::Infinite ? a.is_negative : b.is_negative), raised};
    }
    const bool is_down = rounding_of(control) == Rounding::Down;
    if (a.kind == Kind::Zero && b.kind == Kind::Zero) return {zero(a.is_negative == b.is_negative ? a.is_negative : is_down), 0};
    if (a.kind == Kind::Zero) return finished(b.is_negative, b.exponent, {b.bits, 0}, control, raised);
    if (b.kind == Kind::Zero) return finished(a.is_negative, a.exponent, {a.bits, 0}, control, raised);
    const bool a_is_larger = a.exponent != b.exponent ? a.exponent > b.exponent : a.bits >= b.bits;
    const Number &x = a_is_larger ? a : b, &y = a_is_larger ? b : a;
    const Wide first{x.bits >> 1, x.bits << 63}, second = right_kept({y.bits >> 1, y.bits << 63}, x.exponent - y.exponent);   // (a place free in front)
    const Wide total = x.is_negative == y.is_negative ? plus(first, second) : minus(first, second);
    if (total == Wide{}) return {zero(is_down), raised};
    return finished(x.is_negative, x.exponent + 1, total, control, raised);
}

// The whole number nearest to n as `how` has it, in 128 bits with the whole part in `high`; n.exponent < 64.
struct Whole {
    u64 value = 0;
    bool carries = false;   // it is 2^64
    u16 status = 0;
};
Whole whole_of(const Number& n, Rounding how) {
    if (n.kind == Kind::Zero) return {};
    const Wide w = right_kept({n.bits, 0}, 63 - n.exponent);
    const bool up = goes_up({w.low, 0}, (w.high & 1) != 0, n.is_negative, how);
    return {w.high + (up ? 1 : 0), up && w.high == ~u64{0}, static_cast<u16>((w.low != 0 ? kInexact : 0) | (up ? kC1 : 0))};
}

Stored stored(const Extended& x, int digits, int exponent_bits, u16 control) {
    const Number n = read(x);
    const int fraction = digits - 1, most = (1 << (exponent_bits - 1)) - 1;
    const u64 sign = n.is_negative ? u64{1} << (fraction + exponent_bits) : 0, all = ((u64{1} << exponent_bits) - 1) << fraction;
    if (n.is_none()) {
        const Result r = none_of(n);
        const Number q = read(r.value);
        return {(q.is_negative ? u64{1} << (fraction + exponent_bits) : 0) | all | ((q.bits & ~kTop) >> (64 - digits)), r.status};
    }
    if (n.kind == Kind::Zero) return {sign, 0};
    if (n.kind == Kind::Infinite) return {sign | all, 0};
    const Rounded r = rounded(n.is_negative, n.exponent, {n.bits, 0}, {digits, 1 - most, most}, rounding_of(control));
    if (r.is_infinite) return {sign | all, r.status};
    return {sign | (r.is_below ? 0 : static_cast<u64>(r.exponent + most) << fraction) | ((r.bits & ~kTop) >> (64 - digits)), r.status};
}

// A number of `digits` bits with an exponent of `exponent_bits`, in the low bits of `bits`.
Result widened(u64 bits, int digits, int exponent_bits) {
    const int fraction = digits - 1, most = (1 << (exponent_bits - 1)) - 1, field = static_cast<int>((bits >> fraction) & ((u64{1} << exponent_bits) - 1));
    const bool is_negative = ((bits >> (fraction + exponent_bits)) & 1) != 0;
    const u64 part = (bits & ((u64{1} << fraction) - 1)) << (64 - digits);
    if (field == (1 << exponent_bits) - 1) return {write(is_negative, 0x7FFF, kTop | part), 0};
    if (field != 0) return {write(is_negative, field - most + kBias, kTop | part), 0};
    if (part == 0) return {zero(is_negative), 0};
    const int empty = std::countl_zero(part);
    return {write(is_negative, 1 - most - empty + kBias, part << empty), kDenormal};
}

}  // namespace

Result add(const Extended& a, const Extended& b, u16 control) { return sum(read(a), read(b), false, control); }
Result subtract(const Extended& a, const Extended& b, u16 control) { return sum(read(a), read(b), true, control); }

Result multiply(const Extended& first, const Extended& second, u16 control) {
    const Number a = read(first), b = read(second);
    if (a.is_none() || b.is_none()) return none_of(a, b);
    const bool is_negative = a.is_negative != b.is_negative;
    const u16 raised = denormals(a, b);
    if (a.kind == Kind::Infinite || b.kind == Kind::Infinite) return a.kind == Kind::Zero || b.kind == Kind::Zero ? Result{kNoNumber, kInvalid} : Result{infinite(is_negative), raised};
    if (a.kind == Kind::Zero || b.kind == Kind::Zero) return {zero(is_negative), raised};
    return finished(is_negative, a.exponent + b.exponent + 1, product(a.bits, b.bits), control, raised);
}

Result divide(const Extended& first, const Extended& second, u16 control) {
    const Number a = read(first), b = read(second);
    if (a.is_none() || b.is_none()) return none_of(a, b);
    const bool is_negative = a.is_negative != b.is_negative;
    const u16 raised = denormals(a, b);
    if (a.kind == b.kind && a.kind != Kind::Finite) return {kNoNumber, kInvalid};
    if (a.kind == Kind::Infinite) return {infinite(is_negative), raised};
    if (b.kind == Kind::Zero) return {infinite(is_negative), kByZero};
    if (a.kind == Kind::Zero || b.kind == Kind::Infinite) return {zero(is_negative), raised};
    const bool is_less = a.bits < b.bits;
    u64 rest = 0;
    const u64 high = quotient(is_less ? Wide{a.bits, 0} : Wide{a.bits >> 1, a.bits << 63}, b.bits, rest);
    const u64 low = quotient({rest, 0}, b.bits, rest);
    return finished(is_negative, a.exponent - b.exponent - (is_less ? 1 : 0), {high, low | (rest != 0 ? 1 : 0)}, control, raised);
}

Result square_root(const Extended& x, u16 control) {
    const Number a = read(x);
    if (a.is_none()) return none_of(a);
    if (a.kind == Kind::Zero) return {x, 0};
    if (a.is_negative) return {kNoNumber, kInvalid};
    if (a.kind == Kind::Infinite) return {x, 0};
    const bool is_odd = (a.exponent & 1) != 0;
    Wide from = is_odd ? Wide{a.bits, 0} : Wide{a.bits >> 1, a.bits << 63}, rest, root;
    constexpr int kSteps = 66;   // the root's 64 bits and two more
    for (int i = 0; i < kSteps; ++i) {
        rest = left(rest, 2);
        rest.low |= from.high >> 62;
        from = left(from, 2);
        const Wide next = plus(left(root, 2), {0, 1});
        root = left(root, 1);
        if (!less(rest, next)) {
            rest = minus(rest, next);
            root.low |= 1;
        }
    }
    return finished(false, (a.exponent - (is_odd ? 1 : 0)) / 2, {(root.high << 62) | (root.low >> 2), (root.low << 62) | (rest == Wide{} ? 0 : 1)}, control, denormals(a));
}

Result round_to_whole(const Extended& x, u16 control) {
    const Number a = read(x);
    if (a.is_none()) return none_of(a);
    if (a.kind != Kind::Finite || a.exponent >= 63) return {x, 0};
    const Whole w = whole_of(a, rounding_of(control));
    const u16 status = static_cast<u16>(w.status | denormals(a));
    if (w.value == 0) return {zero(a.is_negative), status};
    const int empty = std::countl_zero(w.value);
    return {write(a.is_negative, 63 - empty + kBias, w.value << empty), status};
}

u16 compare(const Extended& first, const Extended& second, bool is_quiet) {
    const Number a = read(first), b = read(second);
    if (a.is_none() || b.is_none()) {
        const bool is_invalid = !is_quiet || a.kind > Kind::Quiet || b.kind > Kind::Quiet;
        return static_cast<u16>(kC0 | kC2 | kC3 | (is_invalid ? kInvalid : 0));
    }
    const u16 raised = denormals(a, b);
    if (a.kind == Kind::Zero && b.kind == Kind::Zero) return kC3;
    const auto place = [](const Number& n) { return n.kind == Kind::Zero ? kLeast - 100 : n.kind == Kind::Infinite ? kMost + 1 : n.exponent; };   // (100: below the smallest denormal)
    const auto is_smaller = [&](const Number& x, const Number& y) { return place(x) != place(y) ? place(x) < place(y) : x.kind == Kind::Finite && x.bits < y.bits; };
    bool is_less = false, is_more = false;
    if (a.is_negative != b.is_negative) {
        is_less = a.is_negative;
        is_more = !is_less;
    } else {
        is_less = a.is_negative ? is_smaller(b, a) : is_smaller(a, b);
        is_more = a.is_negative ? is_smaller(a, b) : is_smaller(b, a);
    }
    return static_cast<u16>(raised | (is_less ? kC0 : is_more ? 0 : kC3));
}

u16 examine(const Extended& x) {
    const Number a = read(x);
    u16 is = 0;
    switch (a.kind) {
    case Kind::Zero: is = kC3; break;
    case Kind::Finite: is = a.is_denormal ? kC3 | kC2 : kC2; break;
    case Kind::Infinite: is = kC2 | kC0; break;
    case Kind::Unsupported: break;
    default: is = kC0;
    }
    return static_cast<u16>(is | (a.is_negative ? kC1 : 0));
}

Result operand_of_single(u32 bits) { return widened(bits, 24, 8); }
Result operand_of_double(u64 bits) { return widened(bits, 53, 11); }
Result with_operand(Result computed, const Extended& a, const Result& operand) {
    if ((computed.status & kInvalid) == 0 && !read(a).is_none()) computed.status |= operand.status;
    return computed;
}
Result loaded(const Result& operand) {
    const Number n = read(operand.value);
    return n.is_none() ? none_of(n) : operand;
}

Extended of_whole(std::int64_t number) {
    if (number == 0) return zero(false);
    const u64 size = number < 0 ? u64{0} - static_cast<u64>(number) : static_cast<u64>(number);
    const int empty = std::countl_zero(size);
    return write(number < 0, 63 - empty + kBias, size << empty);
}

Extended of_decimal(const Extended& digits) {
    std::int64_t number = 0;
    for (int i = 8; i >= 0; --i) number = number * 100 + (digits[static_cast<std::size_t>(i)] >> 4) * 10 + (digits[static_cast<std::size_t>(i)] & 15);
    Extended x = of_whole(number);
    x[9] |= digits[9] & 0x80;
    return x;
}

bool is_number(const Extended& a) { return read(a).kind <= Kind::Finite; }

Stored to_single(const Extended& a, u16 control) { return stored(a, 24, 8, control); }
Stored to_double(const Extended& a, u16 control) { return stored(a, 53, 11, control); }

Stored to_whole(const Extended& x, unsigned bytes, u16 control) {
    const Number a = read(x);
    const u64 least = u64{1} << (8 * bytes - 1);   // (the size of the least number, and what stands for none)
    const Stored none{least, kInvalid};
    if (a.kind > Kind::Finite || (a.kind == Kind::Finite && a.exponent > 63)) return none;
    const Whole w = whole_of(a, rounding_of(control));
    if (w.carries || w.value > least || (w.value == least && !a.is_negative)) return none;
    const u64 all = least | (least - 1);
    return {(a.is_negative ? u64{0} - w.value : w.value) & all, w.status};
}

Result to_decimal(const Extended& x, u16 control) {
    constexpr u64 kPast = 1'000'000'000'000'000'000;   // 18 digits hold less
    const Number a = read(x);
    Result none{kNoNumber, kInvalid};
    if (a.kind > Kind::Finite || (a.kind == Kind::Finite && a.exponent > 63)) return none;
    const Whole w = whole_of(a, rounding_of(control));
    if (w.carries || w.value >= kPast) return none;
    Result r{{}, w.status};
    u64 rest = w.value;
    for (std::size_t i = 0; i < 9; ++i, rest /= 100) r.value[i] = static_cast<std::uint8_t>(((rest % 100 / 10) << 4) | (rest % 10));
    r.value[9] = a.is_negative ? 0x80 : 0;
    return r;
}

Extended constant(Constant which, u16 control) {
    // The bits cut off, and whether the nearest number is the next one.
    struct Known {
        int exponent;
        u64 bits;
        bool is_next_nearer;
    };
    static constexpr Known kKnown[] = {{0, kTop, false}, {1, 0xD49A784BCD1B8AFE, false}, {0, 0xB8AA3B295C17F0BB, true}, {1, 0xC90FDAA22168C234, true}, {-2, 0x9A209A84FBCFF798, true}, {-1, 0xB17217F7D1CF79AB, true}};
    if (which == Constant::Zero) return zero(false);
    const Known& k = kKnown[static_cast<std::size_t>(which)];
    const Rounding how = rounding_of(control);
    const bool up = which != Constant::One && (how == Rounding::Up || (how == Rounding::Nearest && k.is_next_nearer));
    return write(false, k.exponent + kBias, k.bits + (up ? 1 : 0));
}

Parts parts_of(const Extended& x) {
    const Number a = read(x);
    if (a.is_none()) {
        const Result r = none_of(a);
        return {r.value, r.value, r.status};
    }
    if (a.kind == Kind::Zero) return {infinite(true), x, kByZero};
    if (a.kind == Kind::Infinite) return {infinite(false), x, 0};
    return {of_whole(a.exponent), write(a.is_negative, kBias, a.bits), denormals(a)};
}

}  // namespace cb::emulate::x87_arithmetic
