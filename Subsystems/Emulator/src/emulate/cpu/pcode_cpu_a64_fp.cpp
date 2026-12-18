// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/cpu/pcode_cpu_a64_fp.cpp -- see pcode_cpu_a64_fp.hpp.
#include "emulate/fp_host.hpp"
#include "emulate/fused_multiply_add.hpp"
#include "emulate/cpu/pcode_cpu_a64_fp.hpp"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "emulate/cpu/pcode_vector.hpp"

namespace cb::emulate::pcode_cpu::a64fp {
namespace {

using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i64 = std::int64_t;

unsigned bits_of(u32 w, unsigned pos, unsigned width) { return (w >> pos) & (width >= 32 ? 0xFFFFFFFFu : ((1u << width) - 1)); }

double to_double(u64 bits, unsigned ftype) {
    if (ftype == 0) return std::bit_cast<float>(static_cast<u32>(bits));
    return std::bit_cast<double>(bits);
}

u64 from_double(double d, unsigned ftype) {
    if (ftype == 0) return std::bit_cast<u32>(static_cast<float>(d));
    return std::bit_cast<u64>(d);
}

float half_to_float(std::uint16_t h) {
    const unsigned sign = h >> 15, exp = (h >> 10) & 31, frac = h & 0x3FF;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(frac), -24);
    else if (exp == 31) v = frac ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    else v = std::ldexp(static_cast<float>(frac | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

std::uint16_t float_to_half(double d) {
    if (std::isnan(d)) return 0x7E00;
    const unsigned sign = std::signbit(d) ? 0x8000u : 0u;
    d = std::fabs(d);
    if (std::isinf(d) || d >= 65520.0) return static_cast<std::uint16_t>(sign | 0x7C00);
    if (d < std::ldexp(1.0, -14)) {   // subnormal: a multiple of 2^-24
        const double q = std::nearbyint(std::ldexp(d, 24));
        return static_cast<std::uint16_t>(sign | static_cast<unsigned>(q));
    }
    int e;
    const double m = std::frexp(d, &e);   // d = m * 2^e, m in [0.5, 1)
    double frac = std::nearbyint(std::ldexp(m, 11));   // 11 significant bits, in [1024, 2048]
    if (frac >= 2048.0) {
        frac /= 2;
        ++e;
    }
    const int exp = e + 14;
    if (exp >= 31) return static_cast<std::uint16_t>(sign | 0x7C00);
    return static_cast<std::uint16_t>(sign | (static_cast<unsigned>(exp) << 10) | (static_cast<unsigned>(frac) & 0x3FF));
}

double round_mode(double d, unsigned mode) {
    switch (mode) {
        case 0: return std::nearbyint(d);   // to nearest, ties to even
        case 1: return std::ceil(d);
        case 2: return std::floor(d);
        case 3: return std::trunc(d);
        default: return std::round(d);      // to nearest, ties away
    }
}

// Arm's NaN rules (FPProcessNaNs, FPProcessNaNs3 and FPDefaultNaN of the manual) for `ew` byte floats (2, 4 or 8), on the bit patterns.
bool quiet_bit_set(unsigned ew, u64 v) { return (v >> (ew == 8 ? 51 : ew == 4 ? 22 : 9) & 1) != 0; }
bool nan_bits(unsigned ew, u64 v) {
    switch (ew) {
        case 8: return (v & 0x7FF0000000000000ull) == 0x7FF0000000000000ull && (v & 0xFFFFFFFFFFFFFull) != 0;
        case 4: return (v & 0x7F800000u) == 0x7F800000u && (v & 0x7FFFFFu) != 0;
        default: return (v & 0x7C00u) == 0x7C00u && (v & 0x3FFu) != 0;
    }
}
bool signalling_bits(unsigned ew, u64 v) { return nan_bits(ew, v) && !quiet_bit_set(ew, v); }
u64 sign_bit(unsigned ew) { return 1ull << (8 * ew - 1); }
u64 quiet_bit(unsigned ew) { return 1ull << (ew == 8 ? 51 : ew == 4 ? 22 : 9); }
u64 default_nan(unsigned ew) { return (ew == 8 ? 0x7FF0000000000000ull : ew == 4 ? 0x7F800000ull : 0x7C00ull) | quiet_bit(ew); }

// What an operation on `ops` (in the manual's order) gives when `host` is the host's result: the first signalling NaN operand quieted, else the first quiet NaN operand; the default
// NaN when FPCR.DN is set, or when no operand is a NaN and the host's result is (an invalid operation).
u64 arm_nan(unsigned ew, const u64* ops, unsigned count, u64 host, bool dn) {
    int first_signalling = -1, first_quiet = -1;
    for (unsigned i = 0; i < count; ++i) {
        if (!nan_bits(ew, ops[i])) continue;
        if (signalling_bits(ew, ops[i])) {
            if (first_signalling < 0) first_signalling = static_cast<int>(i);
        } else if (first_quiet < 0) {
            first_quiet = static_cast<int>(i);
        }
    }
    if (first_signalling >= 0 || first_quiet >= 0) {
        if (dn) return default_nan(ew);
        return first_signalling >= 0 ? (ops[first_signalling] | quiet_bit(ew)) : ops[first_quiet];
    }
    return nan_bits(ew, host) ? default_nan(ew) : host;
}

double float_value(unsigned ew, u64 v) { return ew == 4 ? static_cast<double>(std::bit_cast<float>(static_cast<u32>(v))) : std::bit_cast<double>(v); }

// FPMax, FPMin, FPMaxNum and FPMinNum of two floats' bit patterns.
u64 arm_min_max(unsigned ew, u64 a, u64 b, bool is_max, bool number, bool dn) {
    const bool an = nan_bits(ew, a), bn = nan_bits(ew, b);
    if (number && an && !signalling_bits(ew, a) && !bn) return b;   // (a quiet NaN against a number: the number)
    if (number && bn && !signalling_bits(ew, b) && !an) return a;
    if (an || bn) {
        const u64 ops[2] = {a, b};
        return arm_nan(ew, ops, 2, 0, dn);
    }
    const double x = float_value(ew, a), y = float_value(ew, b);
    if (x == 0 && y == 0) {   // (two zeros: the maximum is the positive one, the minimum the negative one)
        const bool a_neg = (a & sign_bit(ew)) != 0, b_neg = (b & sign_bit(ew)) != 0;
        if (a_neg == b_neg) return a;
        return is_max ? (a_neg ? b : a) : (a_neg ? a : b);
    }
    return is_max ? (x > y ? a : b) : (x < y ? a : b);
}

u64 mask_of(bool is64) { return is64 ? ~0ull : 0xFFFFFFFFull; }

u64 sx(u64 v, unsigned width) {
    if (width >= 64) return v;
    const u64 m = 1ull << (width - 1);
    return ((v & ((1ull << width) - 1)) ^ m) - m;
}

// A floating-point value to an integer of `bits` bits, saturating; NaN is zero.
u64 to_integer(double d, unsigned mode, bool is_signed, unsigned bits_) {
    if (std::isnan(d)) return 0;
    const double r = round_mode(d, mode);
    if (is_signed) {
        const double lim = std::ldexp(1.0, static_cast<int>(bits_) - 1);
        if (r >= lim) return bits_ == 64 ? 0x7FFFFFFFFFFFFFFFull : 0x7FFFFFFFull;
        if (r < -lim) return bits_ == 64 ? 0x8000000000000000ull : 0x80000000ull;
        return static_cast<u64>(static_cast<i64>(r)) & mask_of(bits_ == 64);
    }
    const double lim = std::ldexp(1.0, static_cast<int>(bits_));
    if (r >= lim) return mask_of(bits_ == 64);
    if (r <= 0) return 0;
    return static_cast<u64>(r);
}

}  // namespace

bool is_nan_result(unsigned ftype, u64 value) {
    return ftype == 0 ? (value & 0x7F800000u) == 0x7F800000u && (value & 0x7FFFFFu) != 0
         : ftype == 1 ? (value & 0x7FF0000000000000ull) == 0x7FF0000000000000ull && (value & 0xFFFFFFFFFFFFFull) != 0
                      : (value & 0x7C00u) == 0x7C00u && (value & 0x3FFu) != 0;
}

u64 scalar_result(u32 w, u64 n, u64 m, u64 a, bool dn) {
    const unsigned ftype = bits_of(w, 22, 2);
    // three sources (bit 24 is set)
    if (bits_of(w, 24, 5) == 0x1F) {
    const bool o1 = bits_of(w, 21, 1), o0 = bits_of(w, 15, 1);
    if (ftype <= 1) {
        const unsigned ew = ftype == 0 ? 4 : 8;
        const u64 mask = ew == 4 ? 0xFFFFFFFFull : ~0ull;
        // The manual negates the addend and the first operand before it multiplies and adds (a NaN operand's sign changes with it).
        const u64 x = (n & mask) ^ (o1 != o0 ? sign_bit(ew) : 0), y = m & mask, z = (a & mask) ^ (o1 ? sign_bit(ew) : 0);
        u64 host;
        if (ew == 4) host = std::bit_cast<u32>(fused_multiply_add(std::bit_cast<float>(static_cast<u32>(x)), std::bit_cast<float>(static_cast<u32>(y)), std::bit_cast<float>(static_cast<u32>(z))));
        else host = std::bit_cast<u64>(fused_multiply_add(std::bit_cast<double>(x), std::bit_cast<double>(y), std::bit_cast<double>(z)));
        const double dx = float_value(ew, x), dy = float_value(ew, y);
        const bool invalid_product = (std::isinf(dx) && dy == 0) || (dx == 0 && std::isinf(dy));
        if (invalid_product && nan_bits(ew, z) && !signalling_bits(ew, z)) return default_nan(ew);
        const u64 ops[3] = {z, x, y};   // (the addend first, as FPMulAdd hands them to FPProcessNaNs3)
        return arm_nan(ew, ops, 3, host, dn);
    }
    const double x = std::bit_cast<double>(n), y = std::bit_cast<double>(m), z = std::bit_cast<double>(a);
    const double r = !o1 && !o0 ? fused_multiply_add(x, y, z) : !o1 && o0 ? fused_multiply_add(-x, y, z) : o1 && !o0 ? fused_multiply_add(-x, y, -z) : fused_multiply_add(x, y, -z);
    return std::bit_cast<u64>(r);
    }
    // one source
    if (bits_of(w, 24, 8) == 0x1E && bits_of(w, 10, 5) == 0x10) {
        const unsigned opcode = bits_of(w, 15, 6);
        if (ftype == 3) {
            const std::uint16_t h = static_cast<std::uint16_t>(n);
            if (opcode == 0) return h;
            if (opcode == 1) return static_cast<u64>(h & 0x7FFF);
            if (opcode == 2) return static_cast<u64>(h ^ 0x8000);
            if ((opcode == 4 || opcode == 5) && nan_bits(2, h)) {   // (a half's NaN in a wider format: its sign and payload kept, quieted)
                const unsigned to = opcode == 4 ? 4 : 8;
                if (dn) return default_nan(to);
                const u64 payload = static_cast<u64>(h & 0x3FF) << (to == 4 ? 13 : 42);
                return (static_cast<u64>(h >> 15) << (8 * to - 1)) | (to == 4 ? 0x7F800000ull : 0x7FF0000000000000ull) | payload | quiet_bit(to);
            }
            const double d = half_to_float(h);
            return from_double(d, opcode == 4 ? 0 : 1);
        }
        const u64 raw = ftype == 0 ? (n & 0xFFFFFFFFull) : n;
        const double d = to_double(raw, ftype);
        switch (opcode) {
            case 0: return raw;
            case 1: return ftype == 0 ? (raw & 0x7FFFFFFFull) : (raw & 0x7FFFFFFFFFFFFFFFull);
            case 2: return ftype == 0 ? (raw ^ 0x80000000ull) : (raw ^ 0x8000000000000000ull);
            case 3: {
                const u64 host = from_double(ftype == 0 ? static_cast<double>(std::sqrt(static_cast<float>(d))) : std::sqrt(d), ftype);
                return arm_nan(ftype == 0 ? 4 : 8, &raw, 1, host, dn);
            }
            case 4: case 5: {   // (the other precision: a NaN keeps its sign and the top of its payload, quieted)
                const unsigned to = opcode == 4 ? 0 : 1;
                const u64 host = from_double(d, to);
                if (nan_bits(ftype == 0 ? 4 : 8, raw)) return dn ? default_nan(to == 0 ? 4 : 8) : host | quiet_bit(to == 0 ? 4 : 8);
                return host;
            }
            case 7:   // (to half: a NaN keeps its sign and the top of its payload, quieted)
                if (nan_bits(ftype == 0 ? 4 : 8, raw)) {
                    if (dn) return default_nan(2);
                    const unsigned shift = ftype == 0 ? 13 : 42;
                    const u64 sign = raw >> (ftype == 0 ? 31 : 63);
                    return (sign << 15) | 0x7C00 | ((raw >> shift) & 0x3FF) | 0x200;
                }
                return float_to_half(d);
            default: {
                const unsigned mode = opcode == 8 ? 0 : opcode == 9 ? 1 : opcode == 10 ? 2 : opcode == 11 ? 3 : opcode == 12 ? 4 : 0;
                const u64 host = from_double(round_mode(d, mode), ftype);
                return arm_nan(ftype == 0 ? 4 : 8, &raw, 1, host, dn);
            }
        }
    }
    // two sources (bits 11:10 == 10)
    if (bits_of(w, 10, 2) == 2) {
        const unsigned opcode = bits_of(w, 12, 4);
        if (ftype <= 1) {
            const unsigned ew = ftype == 0 ? 4 : 8;
            const u64 mask = ew == 4 ? 0xFFFFFFFFull : ~0ull;
            const u64 x = n & mask, y = m & mask;
            if (opcode >= 4 && opcode <= 7) return arm_min_max(ew, x, y, (opcode & 1) == 0, opcode >= 6, dn);
            u64 host;
            if (ew == 4) {
                const float fa = std::bit_cast<float>(static_cast<u32>(x)), fb = std::bit_cast<float>(static_cast<u32>(y));
                const float fr = opcode == 0 || opcode == 8 ? fp_mul(fa, fb) : opcode == 1 ? fp_div(fa, fb) : opcode == 2 ? fp_add(fa, fb) : fp_sub(fa, fb);
                host = std::bit_cast<u32>(fr);
            } else {
                const double da_ = std::bit_cast<double>(x), db = std::bit_cast<double>(y);
                const double dr = opcode == 0 || opcode == 8 ? fp_mul(da_, db) : opcode == 1 ? fp_div(da_, db) : opcode == 2 ? fp_add(da_, db) : fp_sub(da_, db);
                host = std::bit_cast<u64>(dr);
            }
            const u64 ops[2] = {x, y};
            u64 r = arm_nan(ew, ops, 2, host, dn);
            if (opcode == 8) r ^= sign_bit(ew);   // (FNMUL: the product negated, a NaN's sign too)
            return r;
        }
        const double x = to_double(n, ftype), y = to_double(m, ftype);
        double r;
        switch (opcode) {
            case 0: r = fp_mul(x, y); break;
            case 1: r = fp_div(x, y); break;
            case 2: r = fp_add(x, y); break;
            case 3: r = fp_sub(x, y); break;
            case 4: r = std::isnan(x) || std::isnan(y) ? std::numeric_limits<double>::quiet_NaN() : fp_max(x, y); break;
            case 5: r = std::isnan(x) || std::isnan(y) ? std::numeric_limits<double>::quiet_NaN() : fp_min(x, y); break;
            case 6: r = fp_max(x, y); break;
            case 7: r = fp_min(x, y); break;
            default: r = -(fp_mul(x, y)); break;
        }
        return std::bit_cast<u64>(r);
    }
    return 0;
}

bool int_conversion(u32 w, u64 x, u64 v, u64& out) {
    const unsigned ftype = bits_of(w, 22, 2), rmode = bits_of(w, 19, 2), opcode = bits_of(w, 16, 3);
    const bool sf = bits_of(w, 31, 1) != 0;
    if (opcode == 2 || opcode == 3) {   // scvtf, ucvtf
        const u64 value = x & mask_of(sf);
        double d;
        float f;
        if (opcode == 2) {
            const i64 s = static_cast<i64>(sx(value, sf ? 64 : 32));
            d = static_cast<double>(s);
            f = static_cast<float>(s);
        } else {
            d = static_cast<double>(value);
            f = static_cast<float>(value);
        }
        out = ftype == 0 ? static_cast<u64>(std::bit_cast<u32>(f)) : std::bit_cast<u64>(d);
        return false;
    }
    const double d = to_double(v, ftype);
    const bool is_signed = !(opcode & 1);
    unsigned mode = rmode == 0 ? 0 : rmode == 1 ? 1 : rmode == 2 ? 2 : 3;
    if (opcode >= 4) mode = 4;
    out = to_integer(d, mode, is_signed, sf ? 64 : 32) & mask_of(sf);
    return true;
}

bool fixed_conversion(u32 w, u64 x, u64 v, u64& out) {
    const unsigned ftype = bits_of(w, 22, 2), opcode = bits_of(w, 16, 3), fbits = 64 - bits_of(w, 10, 6);
    const bool sf = bits_of(w, 31, 1) != 0;
    if (opcode == 2 || opcode == 3) {
        const u64 value = x & mask_of(sf);
        const double s = opcode == 2 ? static_cast<double>(static_cast<i64>(sx(value, sf ? 64 : 32))) : static_cast<double>(value);
        const double d = std::ldexp(s, -static_cast<int>(fbits));
        out = from_double(d, ftype);
        return false;
    }
    const double d = std::ldexp(to_double(v, ftype), static_cast<int>(fbits));
    out = to_integer(d, 3, opcode == 0, sf ? 64 : 32) & mask_of(sf);
    return true;
}

bool round_convert(u32 w, std::string_view mnemonic, bool scalar, const std::uint8_t* n, std::uint8_t* out, std::size_t& bytes, bool dn) {
    namespace vec = cb::emulate::vec;
    const unsigned ew = bits_of(w, 22, 1) != 0 ? 8 : 4;
    const bool q = bits_of(w, 30, 1) != 0;
    if (scalar) bytes = ew;
    else bytes = q ? 16 : 8;
    if (!scalar && ew == 8 && !q) return false;
    vec::FpEnv env;
    env.nan = vec::NanRule::Arm;
    env.defaultNan = dn;
    unsigned flags = 0;
    if (mnemonic == "fsqrt") {
        vec::fp1(out, n, bytes, ew, vec::Fp1::Sqrt, env, flags);
        return true;
    }
    if (mnemonic.starts_with("frint") && mnemonic.size() == 6) {
        switch (mnemonic[5]) {
            case 'n': env.round = vec::Round::NearestEven; break;
            case 'm': env.round = vec::Round::TowardNegative; break;
            case 'p': env.round = vec::Round::TowardPositive; break;
            case 'z': env.round = vec::Round::TowardZero; break;
            case 'a': env.round = vec::Round::NearestAway; break;
            case 'x': case 'i': env.round = vec::Round::NearestEven; break;
            default: return false;
        }
        vec::fp1(out, n, bytes, ew, vec::Fp1::RoundToInt, env, flags);
        return true;
    }
    if (mnemonic.starts_with("fcvt") && mnemonic.size() == 6 && (mnemonic[5] == 's' || mnemonic[5] == 'u')) {
        switch (mnemonic[4]) {
            case 'n': env.round = vec::Round::NearestEven; break;
            case 'm': env.round = vec::Round::TowardNegative; break;
            case 'p': env.round = vec::Round::TowardPositive; break;
            case 'z': env.round = vec::Round::TowardZero; break;
            case 'a': env.round = vec::Round::NearestAway; break;
            default: return false;
        }
        vec::floatToInt(out, n, bytes, ew, ew, mnemonic[5] == 's' ? vec::Sign::Signed : vec::Sign::Unsigned, 0, vec::IntOverflow::Saturate, env, flags);
        return true;
    }
    return false;
}

bool fixed_convert(u32 w, std::string_view mnemonic, bool scalar, const std::uint8_t* n, std::uint8_t* out, std::size_t& bytes) {
    namespace vec = cb::emulate::vec;
    const unsigned immh = bits_of(w, 19, 4), immhb = bits_of(w, 16, 7);
    const unsigned ew = (immh & 8) != 0 ? 8 : (immh & 4) != 0 ? 4 : 0;
    if (ew == 0) return false;
    const bool q = bits_of(w, 30, 1) != 0;
    bytes = scalar ? ew : q ? 16 : 8;
    if (!scalar && ew == 8 && !q) return false;
    vec::FpEnv env;
    env.nan = vec::NanRule::Arm;
    env.round = vec::Round::TowardZero;
    unsigned flags = 0;
    vec::floatToInt(out, n, bytes, ew, ew, mnemonic == "fcvtzs" ? vec::Sign::Signed : vec::Sign::Unsigned, 16 * ew - immhb, vec::IntOverflow::Saturate, env, flags);
    return true;
}

bool fused_lanes(u32 w, std::string_view mnemonic, int form, const std::uint8_t* n, const std::uint8_t* m, const std::uint8_t* d, std::uint8_t* out, std::size_t& bytes, bool dn) {
    const unsigned ew = bits_of(w, 22, 1) != 0 ? 8 : 4;
    const bool q = bits_of(w, 30, 1) != 0, subtract = mnemonic == "fmls";
    bytes = form == 2 ? ew : q ? 16 : 8;
    if (form == 0 && ew == 8 && !q) return false;
    unsigned index = 0;
    const unsigned rm = bits_of(w, 16, 5);
    (void)rm;
    if (form != 0) index = ew == 4 ? (bits_of(w, 11, 1) << 1) | bits_of(w, 21, 1) : bits_of(w, 11, 1);
    for (std::size_t i = 0; i < bytes; i += ew) {
        const std::size_t at = form == 0 ? i : static_cast<std::size_t>(index) * ew;
        const std::size_t from = form == 2 ? 0 : i;
        u64 x = 0, y = 0, acc = 0, host;
        std::memcpy(&x, n + from, ew);
        std::memcpy(&y, m + at, ew);
        std::memcpy(&acc, d + from, ew);
        if (subtract) x ^= sign_bit(ew);   // (FMLS negates the first operand before the multiply: a NaN's sign changes with it)
        if (ew == 4) host = std::bit_cast<u32>(fused_multiply_add(std::bit_cast<float>(static_cast<u32>(x)), std::bit_cast<float>(static_cast<u32>(y)), std::bit_cast<float>(static_cast<u32>(acc))));
        else host = std::bit_cast<u64>(fused_multiply_add(std::bit_cast<double>(x), std::bit_cast<double>(y), std::bit_cast<double>(acc)));
        const double dx = float_value(ew, x), dy = float_value(ew, y);
        const bool invalid_product = (std::isinf(dx) && dy == 0) || (dx == 0 && std::isinf(dy));
        const u64 ops[3] = {acc, x, y};   // (the addend first)
        const u64 r = invalid_product && nan_bits(ew, acc) && !signalling_bits(ew, acc) ? default_nan(ew) : arm_nan(ew, ops, 3, host, dn);
        std::memcpy(out + i, &r, ew);
    }
    return true;
}

bool any_nan_lane(const std::uint8_t* v, std::size_t bytes, unsigned ew) {
    for (std::size_t i = 0; i + ew <= bytes; i += ew) {
        u64 lane = 0;
        std::memcpy(&lane, v + i, ew);
        if (is_nan_result(ew == 4 ? 0 : 1, lane)) return true;
    }
    return false;
}

bool host_lanes(u32 w, std::string_view mnemonic, int form, const std::uint8_t* n, const std::uint8_t* m, std::uint8_t* out, std::size_t& bytes, bool dn) {
    const unsigned ew = bits_of(w, 22, 1) != 0 ? 8 : 4;
    const bool q = bits_of(w, 30, 1) != 0;
    bytes = form >= 2 ? ew : q ? 16 : 8;
    if (form == 0 && ew == 8 && !q) return false;
    unsigned index = 0;
    if (form == 1 || form == 3) index = ew == 4 ? (bits_of(w, 11, 1) << 1) | bits_of(w, 21, 1) : bits_of(w, 11, 1);
    int op;
    if (mnemonic == "fadd") op = 0;
    else if (mnemonic == "fsub") op = 1;
    else if (mnemonic == "fmul") op = 2;
    else if (mnemonic == "fdiv") op = 3;
    else if (mnemonic == "fabd") op = 4;
    else return false;
    for (std::size_t i = 0; i < bytes; i += ew) {
        const std::size_t at = form == 1 || form == 3 ? static_cast<std::size_t>(index) * ew : i;
        u64 xb = 0, yb = 0, host;
        std::memcpy(&xb, n + i, ew);
        std::memcpy(&yb, m + at, ew);
        if (ew == 4) {
            const float x = std::bit_cast<float>(static_cast<u32>(xb)), y = std::bit_cast<float>(static_cast<u32>(yb));
            host = std::bit_cast<u32>(op == 0 ? fp_add(x, y) : op == 1 ? fp_sub(x, y) : op == 2 ? fp_mul(x, y) : op == 3 ? fp_div(x, y) : fp_sub(x, y));
        } else {
            const double x = std::bit_cast<double>(xb), y = std::bit_cast<double>(yb);
            host = std::bit_cast<u64>(op == 0 ? fp_add(x, y) : op == 1 ? fp_sub(x, y) : op == 2 ? fp_mul(x, y) : op == 3 ? fp_div(x, y) : fp_sub(x, y));
        }
        const u64 ops[2] = {xb, yb};
        u64 r = arm_nan(ew, ops, 2, host, dn);
        if (op == 4) r &= ~sign_bit(ew);   // (FABD: the absolute value of the difference, a NaN's sign cleared)
        std::memcpy(out + i, &r, ew);
    }
    return true;
}

bool arm_float_lanes(u32 w, std::string_view mnemonic, int shape, const std::uint8_t* n, const std::uint8_t* m, std::uint8_t* out, std::size_t& bytes, bool dn) {
    const unsigned ew = bits_of(w, 22, 1) != 0 ? 8 : 4;
    const bool q = bits_of(w, 30, 1) != 0;
    std::string_view base = mnemonic;
    if (!base.empty() && (base.back() == 'p' || base.back() == 'v')) base.remove_suffix(1);
    const bool is_add = base == "fadd", is_max = base == "fmax" || base == "fmaxnm", number = base == "fmaxnm" || base == "fminnm";
    if (!is_add && base != "fmax" && base != "fmin" && base != "fmaxnm" && base != "fminnm") return false;
    const auto apply = [&](u64 a, u64 b) -> u64 {
        if (!is_add) return arm_min_max(ew, a, b, is_max, number, dn);
        u64 host;
        if (ew == 4) host = std::bit_cast<u32>(fp_add(std::bit_cast<float>(static_cast<u32>(a)), std::bit_cast<float>(static_cast<u32>(b))));
        else host = std::bit_cast<u64>(fp_add(std::bit_cast<double>(a), std::bit_cast<double>(b)));
        const u64 ops[2] = {a, b};
        return arm_nan(ew, ops, 2, host, dn);
    };
    const auto lane = [&](const std::uint8_t* v, std::size_t i) {
        u64 x = 0;
        std::memcpy(&x, v + i * ew, ew);
        return x;
    };
    const auto put = [&](std::size_t i, u64 x) { std::memcpy(out + i * ew, &x, ew); };
    const std::size_t lanes = (q ? 16 : 8) / ew;
    switch (shape) {
        case 0:   // by lane
            if (ew == 8 && !q) return false;
            bytes = q ? 16 : 8;
            for (std::size_t i = 0; i < lanes; ++i) put(i, apply(lane(n, i), lane(m, i)));
            return true;
        case 1: {   // pairwise: the pairs of Vn then of Vm
            if (ew == 8 && !q) return false;
            bytes = q ? 16 : 8;
            u64 all[8];
            for (std::size_t i = 0; i < lanes; ++i) all[i] = lane(n, i), all[lanes + i] = lane(m, i);
            for (std::size_t i = 0; i < lanes; ++i) put(i, apply(all[2 * i], all[2 * i + 1]));
            return true;
        }
        case 2:   // scalar pair: the two lanes of Vn
            bytes = ew;
            put(0, apply(lane(n, 0), lane(n, 1)));
            return true;
        default: {   // across the four singles of Vn, a tree as the manual reduces
            if (ew != 4 || !q) return false;
            bytes = 4;
            put(0, apply(apply(lane(n, 0), lane(n, 1)), apply(lane(n, 2), lane(n, 3))));
            return true;
        }
    }
}

}  // namespace cb::emulate::pcode_cpu::a64fp
