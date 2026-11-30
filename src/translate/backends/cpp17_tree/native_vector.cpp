// translate/backends/cpp17_tree/native_vector.cpp -- see native_vector.hpp.
#include "translate/backends/cpp17_tree/native_vector.hpp"

#include <algorithm>
#include <map>

namespace cb::translate::cpp17tree::native::vec {

namespace {

// ---- the value type: a processor register's bytes
const char* const kSupport = R"CB(// the processor's vector registers (16 and 32 bytes) as the program's code uses them: bytes, whole-value shifts and bit operations, parts, and the conversions to and from the intrinsics' types
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#if defined(__GNUC__) && !defined(__clang__) && !defined(_MSC_VER)
#pragma GCC target("sse4.2,avx2,avx512f,avx512vl,pclmul,popcnt")
#endif
#include <immintrin.h>
#include <cmath>
template <std::size_t N> struct cb_bytes {
    std::uint8_t b[N];
    cb_bytes() = default;
    template <class T, class = std::enable_if_t<std::is_arithmetic_v<T>>> cb_bytes(T value) {
        std::memset(b, 0, N);
        if constexpr (N == 10 && std::is_floating_point_v<T>) {   // (the x87's extended number: sign, 15 bits of exponent, 64 of mantissa)
            const double d = static_cast<double>(value);
            std::uint64_t bits;
            std::memcpy(&bits, &d, 8);
            const std::uint64_t exponent = (bits >> 52) & 0x7ff, fraction = bits & 0xfffffffffffffull;
            std::uint64_t mantissa = 0;
            unsigned wide = 0;
            if (exponent == 0x7ff) { wide = 0x7fff; mantissa = 0x8000000000000000ull | (fraction << 11); }
            else if (exponent != 0) { wide = static_cast<unsigned>(exponent + 16383 - 1023); mantissa = 0x8000000000000000ull | (fraction << 11); }
            else if (fraction != 0) { int shift = 0; std::uint64_t f = fraction; while (!(f & 0x10000000000000ull)) { f <<= 1; ++shift; } wide = static_cast<unsigned>(16383 - 1022 - shift); mantissa = (f & 0xfffffffffffffull) << 11 | 0x8000000000000000ull; }
            std::memcpy(b, &mantissa, 8);
            const unsigned top = wide | static_cast<unsigned>(bits >> 63) << 15;
            b[8] = static_cast<std::uint8_t>(top);
            b[9] = static_cast<std::uint8_t>(top >> 8);
        } else {
            std::memcpy(b, &value, sizeof(T) < N ? sizeof(T) : N);
        }
    }
    template <std::size_t M = N, class = std::enable_if_t<M == 10>> operator double() const {   // (the x87's extended number as a double)
        std::uint64_t mantissa;
        std::memcpy(&mantissa, b, 8);
        const unsigned top = b[8] | static_cast<unsigned>(b[9]) << 8;
        const bool negative = (top & 0x8000) != 0;
        const int exponent = static_cast<int>(top & 0x7fff);
        double r;
        if (exponent == 0x7fff) r = (mantissa << 1) == 0 ? HUGE_VAL : std::nan("");
        else r = std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63);
        return negative ? -r : r;
    }
    std::uint8_t& operator[](std::ptrdiff_t i) { return b[i]; }
    const std::uint8_t& operator[](std::ptrdiff_t i) const { return b[i]; }
    operator std::uint8_t*() { return b; }
    operator const std::uint8_t*() const { return b; }
    template <class T, class = std::enable_if_t<std::is_arithmetic_v<T> && !(N == 10 && std::is_floating_point_v<T>)>> explicit operator T() const {   // (its low bytes as a number)
        T r;
        if (sizeof(T) <= N) { std::memcpy(&r, b, sizeof(T)); } else { std::memset(&r, 0, sizeof(T)); std::memcpy(&r, b, N); }
        return r;
    }
};
template <std::size_t N> cb_bytes<N> operator+(const cb_bytes<N>& a, const cb_bytes<N>& c) {   // the whole value as one number, wrapping
    cb_bytes<N> r;
    unsigned carry = 0;
    for (std::size_t i = 0; i < N; ++i) { const unsigned v = static_cast<unsigned>(a.b[i]) + c.b[i] + carry; r.b[i] = static_cast<std::uint8_t>(v); carry = v >> 8; }
    return r;
}
template <std::size_t N> cb_bytes<N> operator-(const cb_bytes<N>& a, const cb_bytes<N>& c) {
    cb_bytes<N> r;
    unsigned borrow = 0;
    for (std::size_t i = 0; i < N; ++i) { const unsigned v = static_cast<unsigned>(a.b[i]) - c.b[i] - borrow; r.b[i] = static_cast<std::uint8_t>(v); borrow = (v >> 8) & 1; }
    return r;
}
template <std::size_t N> cb_bytes<N> operator*(const cb_bytes<N>& a, const cb_bytes<N>& c) {   // the low N bytes of the product
    cb_bytes<N> r;
    std::memset(r.b, 0, N);
    for (std::size_t i = 0; i < N; ++i) {
        unsigned carry = 0;
        for (std::size_t j = 0; i + j < N; ++j) { const unsigned v = static_cast<unsigned>(r.b[i + j]) + static_cast<unsigned>(a.b[i]) * c.b[j] + carry; r.b[i + j] = static_cast<std::uint8_t>(v); carry = v >> 8; }
    }
    return r;
}
template <std::size_t N, class... W> cb_bytes<N> cb_bytes_of(W... words) {   // a constant: its 8-byte words, the first the lowest
    cb_bytes<N> r;
    std::memset(r.b, 0, N);
    const std::uint64_t w[] = {static_cast<std::uint64_t>(words)...};
    std::memcpy(r.b, w, sizeof(w) < N ? sizeof(w) : N);
    return r;
}
template <std::size_t N> void cb_store(void* p, const cb_bytes<N>& v) {   // the register's bytes written to memory
    std::memcpy(p, v.b, N);
}
template <std::size_t N> cb_bytes<N> cb_load(const void* p) {   // the register's bytes read from memory
    cb_bytes<N> r;
    std::memcpy(r.b, p, N);
    return r;
}
template <std::size_t N> cb_bytes<N> operator&(const cb_bytes<N>& a, const cb_bytes<N>& c) { cb_bytes<N> r; for (std::size_t i = 0; i < N; ++i) r.b[i] = a.b[i] & c.b[i]; return r; }
template <std::size_t N> cb_bytes<N> operator|(const cb_bytes<N>& a, const cb_bytes<N>& c) { cb_bytes<N> r; for (std::size_t i = 0; i < N; ++i) r.b[i] = a.b[i] | c.b[i]; return r; }
template <std::size_t N> cb_bytes<N> operator^(const cb_bytes<N>& a, const cb_bytes<N>& c) { cb_bytes<N> r; for (std::size_t i = 0; i < N; ++i) r.b[i] = a.b[i] ^ c.b[i]; return r; }
template <std::size_t N> cb_bytes<N> operator~(const cb_bytes<N>& a) { cb_bytes<N> r; for (std::size_t i = 0; i < N; ++i) r.b[i] = static_cast<std::uint8_t>(~a.b[i]); return r; }
template <std::size_t N> bool operator==(const cb_bytes<N>& a, const cb_bytes<N>& c) { return std::memcmp(a.b, c.b, N) == 0; }
template <std::size_t N> bool operator!=(const cb_bytes<N>& a, const cb_bytes<N>& c) { return std::memcmp(a.b, c.b, N) != 0; }
template <std::size_t N> cb_bytes<N> operator<<(const cb_bytes<N>& a, int n) {   // the whole value as one number, the first byte the lowest
    cb_bytes<N> r;
    std::memset(r.b, 0, N);
    if (n < 0 || n >= static_cast<int>(8 * N)) return r;
    const std::size_t bytes = static_cast<std::size_t>(n) / 8, bits = static_cast<std::size_t>(n) % 8;
    for (std::size_t i = bytes; i < N; ++i) {
        r.b[i] = static_cast<std::uint8_t>(a.b[i - bytes] << bits);
        if (bits != 0 && i > bytes) r.b[i] = static_cast<std::uint8_t>(r.b[i] | (a.b[i - bytes - 1] >> (8 - bits)));
    }
    return r;
}
template <std::size_t N> cb_bytes<N> operator>>(const cb_bytes<N>& a, int n) {
    cb_bytes<N> r;
    std::memset(r.b, 0, N);
    if (n < 0 || n >= static_cast<int>(8 * N)) return r;
    const std::size_t bytes = static_cast<std::size_t>(n) / 8, bits = static_cast<std::size_t>(n) % 8;
    for (std::size_t i = 0; i + bytes < N; ++i) {
        r.b[i] = static_cast<std::uint8_t>(a.b[i + bytes] >> bits);
        if (bits != 0 && i + bytes + 1 < N) r.b[i] = static_cast<std::uint8_t>(r.b[i] | (a.b[i + bytes + 1] << (8 - bits)));
    }
    return r;
}
template <std::size_t N> std::uint64_t cb_part(const cb_bytes<N>& v, unsigned from, unsigned bytes) {
    std::uint64_t r = 0;
    std::memcpy(&r, v.b + from, bytes < 8 ? bytes : 8);
    return r;
}
template <class F, std::size_t N> F cb_partf(const cb_bytes<N>& v, unsigned from) {
    F r;
    std::memcpy(&r, v.b + from, sizeof(F));
    return r;
}
template <std::size_t N, class V> void cb_put(cb_bytes<N>& v, unsigned from, unsigned bytes, V value) {
    std::uint8_t piece[8] = {};
    if constexpr (std::is_pointer_v<V>) {
        const std::uintptr_t number = reinterpret_cast<std::uintptr_t>(value);
        std::memcpy(piece, &number, sizeof(number) < 8 ? sizeof(number) : 8);
    } else {
        std::memcpy(piece, &value, sizeof(V) < 8 ? sizeof(V) : 8);
    }
    std::memcpy(v.b + from, piece, bytes < 8 ? bytes : 8);
}
template <class To, std::size_t N> To cb_cast(cb_bytes<N>& v) {   // the register as the address of its first byte, or as what it is
    if constexpr (std::is_same_v<To, cb_bytes<N>>) return v;
    else if constexpr (std::is_pointer_v<To>) return (To)(v.b);
    else return static_cast<To>(v);
}
inline __m128i cb_i(const cb_bytes<16>& v) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.b)); }
inline __m128 cb_ps(const cb_bytes<16>& v) { return _mm_loadu_ps(reinterpret_cast<const float*>(v.b)); }
inline __m128d cb_pd(const cb_bytes<16>& v) { return _mm_loadu_pd(reinterpret_cast<const double*>(v.b)); }
inline __m256i cb_i(const cb_bytes<32>& v) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(v.b)); }
inline __m256 cb_ps(const cb_bytes<32>& v) { return _mm256_loadu_ps(reinterpret_cast<const float*>(v.b)); }
inline __m256d cb_pd(const cb_bytes<32>& v) { return _mm256_loadu_pd(reinterpret_cast<const double*>(v.b)); }
inline cb_bytes<16> cb_from(__m128i x) { cb_bytes<16> r; _mm_storeu_si128(reinterpret_cast<__m128i*>(r.b), x); return r; }
inline cb_bytes<16> cb_from(__m128 x) { cb_bytes<16> r; _mm_storeu_ps(reinterpret_cast<float*>(r.b), x); return r; }
inline cb_bytes<16> cb_from(__m128d x) { cb_bytes<16> r; _mm_storeu_pd(reinterpret_cast<double*>(r.b), x); return r; }
inline cb_bytes<32> cb_from(__m256i x) { cb_bytes<32> r; _mm256_storeu_si256(reinterpret_cast<__m256i*>(r.b), x); return r; }
inline cb_bytes<32> cb_from(__m256 x) { cb_bytes<32> r; _mm256_storeu_ps(reinterpret_cast<float*>(r.b), x); return r; }
inline cb_bytes<32> cb_from(__m256d x) { cb_bytes<32> r; _mm256_storeu_pd(reinterpret_cast<double*>(r.b), x); return r; }
)CB";

// ---- the instructions
enum class Kind {
    Int2,       // (a, b): both vectors of integers
    Ps2,        // (a, b): packed or scalar singles
    Pd2,        // (a, b): packed or scalar doubles
    Shift,      // (a, count): count a 16-byte value or a number
    Unary,      // (src) or (dest, src)
    UnaryPs,
    UnaryPd,
    ImmInt,     // <imm>(src) or <imm>(dest, src)
    ImmPs,
    ImmPd,
    ImmShiftBytes,   // <imm>(a): whole-register byte shifts
    Imm2Int,    // <imm>(a, b)
    Imm2Ps,
    Imm2Pd,
    BlendvInt,  // (a, b, mask)
    BlendvPs,
    BlendvPd,
    Move,       // (a) -> a
};

struct Row {
    const char* name;   // the legacy name; the VEX forms are v<name>_avx (16 bytes; 32 too for the floating-point ones) and v<name>_avx2 (32)
    Kind kind;
    const char* stem;   // the intrinsic after `_mm_` or `_mm256_` (`%` is 128 or 256)
};

constexpr Row kRows[] = {
    {"paddb", Kind::Int2, "add_epi8"}, {"paddw", Kind::Int2, "add_epi16"}, {"paddd", Kind::Int2, "add_epi32"}, {"paddq", Kind::Int2, "add_epi64"},
    {"psubb", Kind::Int2, "sub_epi8"}, {"psubw", Kind::Int2, "sub_epi16"}, {"psubd", Kind::Int2, "sub_epi32"}, {"psubq", Kind::Int2, "sub_epi64"},
    {"pand", Kind::Int2, "and_si%"}, {"pandn", Kind::Int2, "andnot_si%"}, {"por", Kind::Int2, "or_si%"}, {"pxor", Kind::Int2, "xor_si%"},
    {"pcmpeqb", Kind::Int2, "cmpeq_epi8"}, {"pcmpeqw", Kind::Int2, "cmpeq_epi16"}, {"pcmpeqd", Kind::Int2, "cmpeq_epi32"}, {"pcmpeqq", Kind::Int2, "cmpeq_epi64"},
    {"pcmpgtb", Kind::Int2, "cmpgt_epi8"}, {"pcmpgtw", Kind::Int2, "cmpgt_epi16"}, {"pcmpgtd", Kind::Int2, "cmpgt_epi32"}, {"pcmpgtq", Kind::Int2, "cmpgt_epi64"},
    {"pmullw", Kind::Int2, "mullo_epi16"}, {"pmulld", Kind::Int2, "mullo_epi32"}, {"pmulhw", Kind::Int2, "mulhi_epi16"}, {"pmulhuw", Kind::Int2, "mulhi_epu16"},
    {"pmuludq", Kind::Int2, "mul_epu32"}, {"pmuldq", Kind::Int2, "mul_epi32"}, {"pmaddwd", Kind::Int2, "madd_epi16"}, {"pmaddubsw", Kind::Int2, "maddubs_epi16"},
    {"pmulhrsw", Kind::Int2, "mulhrs_epi16"}, {"psadbw", Kind::Int2, "sad_epu8"}, {"pavgb", Kind::Int2, "avg_epu8"}, {"pavgw", Kind::Int2, "avg_epu16"},
    {"pmaxsb", Kind::Int2, "max_epi8"}, {"pmaxsw", Kind::Int2, "max_epi16"}, {"pmaxsd", Kind::Int2, "max_epi32"}, {"pmaxub", Kind::Int2, "max_epu8"}, {"pmaxuw", Kind::Int2, "max_epu16"}, {"pmaxud", Kind::Int2, "max_epu32"},
    {"pminsb", Kind::Int2, "min_epi8"}, {"pminsw", Kind::Int2, "min_epi16"}, {"pminsd", Kind::Int2, "min_epi32"}, {"pminub", Kind::Int2, "min_epu8"}, {"pminuw", Kind::Int2, "min_epu16"}, {"pminud", Kind::Int2, "min_epu32"},
    {"paddsb", Kind::Int2, "adds_epi8"}, {"paddsw", Kind::Int2, "adds_epi16"}, {"paddusb", Kind::Int2, "adds_epu8"}, {"paddusw", Kind::Int2, "adds_epu16"},
    {"psubsb", Kind::Int2, "subs_epi8"}, {"psubsw", Kind::Int2, "subs_epi16"}, {"psubusb", Kind::Int2, "subs_epu8"}, {"psubusw", Kind::Int2, "subs_epu16"},
    {"packsswb", Kind::Int2, "packs_epi16"}, {"packssdw", Kind::Int2, "packs_epi32"}, {"packuswb", Kind::Int2, "packus_epi16"}, {"packusdw", Kind::Int2, "packus_epi32"},
    {"punpcklbw", Kind::Int2, "unpacklo_epi8"}, {"punpcklwd", Kind::Int2, "unpacklo_epi16"}, {"punpckldq", Kind::Int2, "unpacklo_epi32"}, {"punpcklqdq", Kind::Int2, "unpacklo_epi64"},
    {"punpckhbw", Kind::Int2, "unpackhi_epi8"}, {"punpckhwd", Kind::Int2, "unpackhi_epi16"}, {"punpckhdq", Kind::Int2, "unpackhi_epi32"}, {"punpckhqdq", Kind::Int2, "unpackhi_epi64"},
    {"pshufb", Kind::Int2, "shuffle_epi8"}, {"psignb", Kind::Int2, "sign_epi8"}, {"psignw", Kind::Int2, "sign_epi16"}, {"psignd", Kind::Int2, "sign_epi32"},
    {"phaddw", Kind::Int2, "hadd_epi16"}, {"phaddd", Kind::Int2, "hadd_epi32"}, {"phaddsw", Kind::Int2, "hadds_epi16"},
    {"phsubw", Kind::Int2, "hsub_epi16"}, {"phsubd", Kind::Int2, "hsub_epi32"}, {"phsubsw", Kind::Int2, "hsubs_epi16"},
    {"addps", Kind::Ps2, "add_ps"}, {"subps", Kind::Ps2, "sub_ps"}, {"mulps", Kind::Ps2, "mul_ps"}, {"divps", Kind::Ps2, "div_ps"}, {"maxps", Kind::Ps2, "max_ps"}, {"minps", Kind::Ps2, "min_ps"},
    {"addss", Kind::Ps2, "add_ss"}, {"subss", Kind::Ps2, "sub_ss"}, {"mulss", Kind::Ps2, "mul_ss"}, {"divss", Kind::Ps2, "div_ss"}, {"maxss", Kind::Ps2, "max_ss"}, {"minss", Kind::Ps2, "min_ss"},
    {"andps", Kind::Ps2, "and_ps"}, {"andnps", Kind::Ps2, "andnot_ps"}, {"orps", Kind::Ps2, "or_ps"}, {"xorps", Kind::Ps2, "xor_ps"},
    {"unpcklps", Kind::Ps2, "unpacklo_ps"}, {"unpckhps", Kind::Ps2, "unpackhi_ps"},
    {"addpd", Kind::Pd2, "add_pd"}, {"subpd", Kind::Pd2, "sub_pd"}, {"mulpd", Kind::Pd2, "mul_pd"}, {"divpd", Kind::Pd2, "div_pd"}, {"maxpd", Kind::Pd2, "max_pd"}, {"minpd", Kind::Pd2, "min_pd"},
    {"addsd", Kind::Pd2, "add_sd"}, {"subsd", Kind::Pd2, "sub_sd"}, {"mulsd", Kind::Pd2, "mul_sd"}, {"divsd", Kind::Pd2, "div_sd"}, {"maxsd", Kind::Pd2, "max_sd"}, {"minsd", Kind::Pd2, "min_sd"},
    {"andpd", Kind::Pd2, "and_pd"}, {"andnpd", Kind::Pd2, "andnot_pd"}, {"orpd", Kind::Pd2, "or_pd"}, {"xorpd", Kind::Pd2, "xor_pd"},
    {"unpcklpd", Kind::Pd2, "unpacklo_pd"}, {"unpckhpd", Kind::Pd2, "unpackhi_pd"},
    {"psllw", Kind::Shift, "sll_epi16"}, {"pslld", Kind::Shift, "sll_epi32"}, {"psllq", Kind::Shift, "sll_epi64"},
    {"psrlw", Kind::Shift, "srl_epi16"}, {"psrld", Kind::Shift, "srl_epi32"}, {"psrlq", Kind::Shift, "srl_epi64"},
    {"psraw", Kind::Shift, "sra_epi16"}, {"psrad", Kind::Shift, "sra_epi32"},
    {"pabsb", Kind::Unary, "abs_epi8"}, {"pabsw", Kind::Unary, "abs_epi16"}, {"pabsd", Kind::Unary, "abs_epi32"},
    {"sqrtps", Kind::UnaryPs, "sqrt_ps"}, {"sqrtpd", Kind::UnaryPd, "sqrt_pd"}, {"rcpps", Kind::UnaryPs, "rcp_ps"}, {"rsqrtps", Kind::UnaryPs, "rsqrt_ps"},
    {"pshufd", Kind::ImmInt, "shuffle_epi32"}, {"pshuflw", Kind::ImmInt, "shufflelo_epi16"}, {"pshufhw", Kind::ImmInt, "shufflehi_epi16"},
    {"roundps", Kind::ImmPs, "round_ps"}, {"roundpd", Kind::ImmPd, "round_pd"},
    {"pslldq", Kind::ImmShiftBytes, "slli_si%"}, {"psrldq", Kind::ImmShiftBytes, "srli_si%"},
    {"palignr", Kind::Imm2Int, "alignr_epi8"}, {"pblendw", Kind::Imm2Int, "blend_epi16"},
    {"blendps", Kind::Imm2Ps, "blend_ps"}, {"roundss", Kind::Imm2Ps, "round_ss"}, {"shufps", Kind::Imm2Ps, "shuffle_ps"}, {"cmpps", Kind::Imm2Ps, "cmp_ps"}, {"cmpss", Kind::Imm2Ps, "cmp_ss"},
    {"blendpd", Kind::Imm2Pd, "blend_pd"}, {"roundsd", Kind::Imm2Pd, "round_sd"}, {"shufpd", Kind::Imm2Pd, "shuffle_pd"}, {"cmppd", Kind::Imm2Pd, "cmp_pd"}, {"cmpsd", Kind::Imm2Pd, "cmp_sd"},
    {"pblendvb", Kind::BlendvInt, "blendv_epi8"}, {"blendvps", Kind::BlendvPs, "blendv_ps"}, {"blendvpd", Kind::BlendvPd, "blendv_pd"},
};

std::string with(std::string text, const std::string& what, const std::string& to) {
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + to.size())) text.replace(at, what.size(), to);
    return text;
}

// One definition for `bytes` bytes (16: `_mm_`, 32: `_mm256_`).
std::string define(const std::string& name, Kind kind, std::string stem, int bytes) {
    const std::string prefix = bytes == 16 ? "_mm_" : "_mm256_";
    const std::string v = "cb_bytes<" + std::to_string(bytes) + ">";
    stem = with(stem, "%", std::to_string(bytes * 8));
    const std::string call = prefix + stem;
    const auto sig = [&](const std::string& params) { return "inline " + v + " " + name + "(" + params + ")"; };
    const auto tsig = [&](const std::string& params) { return "template <int I> inline " + v + " " + name + "(" + params + ")"; };
    switch (kind) {
    case Kind::Int2: return sig(v + " a, " + v + " b") + " { return cb_from(" + call + "(cb_i(a), cb_i(b))); }\n";
    case Kind::Ps2: return sig(v + " a, " + v + " b") + " { return cb_from(" + call + "(cb_ps(a), cb_ps(b))); }\n";
    case Kind::Pd2: return sig(v + " a, " + v + " b") + " { return cb_from(" + call + "(cb_pd(a), cb_pd(b))); }\n";
    case Kind::Shift: return sig(v + " a, cb_bytes<16> count") + " { return cb_from(" + call + "(cb_i(a), cb_i(count))); }\n";
    case Kind::Unary: return sig(v + " a") + " { return cb_from(" + call + "(cb_i(a))); }\n" + sig(v + ", " + v + " a") + " { return " + name + "(a); }\n";
    case Kind::UnaryPs: return sig(v + " a") + " { return cb_from(" + call + "(cb_ps(a))); }\n" + sig(v + ", " + v + " a") + " { return " + name + "(a); }\n";
    case Kind::UnaryPd: return sig(v + " a") + " { return cb_from(" + call + "(cb_pd(a))); }\n" + sig(v + ", " + v + " a") + " { return " + name + "(a); }\n";
    case Kind::ImmInt: return tsig(v + " a") + " { return cb_from(" + call + "(cb_i(a), I)); }\n" + tsig(v + ", " + v + " a") + " { return " + name + "<I>(a); }\n";
    case Kind::ImmPs: return tsig(v + " a") + " { return cb_from(" + call + "(cb_ps(a), I)); }\n" + tsig(v + ", " + v + " a") + " { return " + name + "<I>(a); }\n";
    case Kind::ImmPd: return tsig(v + " a") + " { return cb_from(" + call + "(cb_pd(a), I)); }\n" + tsig(v + ", " + v + " a") + " { return " + name + "<I>(a); }\n";
    case Kind::ImmShiftBytes: return tsig(v + " a") + " { return cb_from(" + call + "(cb_i(a), I)); }\n";
    case Kind::Imm2Int: return tsig(v + " a, " + v + " b") + " { return cb_from(" + call + "(cb_i(a), cb_i(b), I)); }\n";
    case Kind::Imm2Ps: return tsig(v + " a, " + v + " b") + " { return cb_from(" + call + "(cb_ps(a), cb_ps(b), I)); }\n";
    case Kind::Imm2Pd: return tsig(v + " a, " + v + " b") + " { return cb_from(" + call + "(cb_pd(a), cb_pd(b), I)); }\n";
    case Kind::BlendvInt: return sig(v + " a, " + v + " b, " + v + " m") + " { return cb_from(" + call + "(cb_i(a), cb_i(b), cb_i(m))); }\n";
    case Kind::BlendvPs: return sig(v + " a, " + v + " b, " + v + " m") + " { return cb_from(" + call + "(cb_ps(a), cb_ps(b), cb_ps(m))); }\n";
    case Kind::BlendvPd: return sig(v + " a, " + v + " b, " + v + " m") + " { return cb_from(" + call + "(cb_pd(a), cb_pd(b), cb_pd(m))); }\n";
    case Kind::Move: return sig(v + " a") + " { return a; }\n";
    }
    return {};
}

std::vector<int> arities_of(Kind k) {
    switch (k) {
    case Kind::Unary: case Kind::UnaryPs: case Kind::UnaryPd: case Kind::ImmInt: case Kind::ImmPs: case Kind::ImmPd: return {1, 2};
    case Kind::ImmShiftBytes: case Kind::Move: return {1};
    case Kind::BlendvInt: case Kind::BlendvPs: case Kind::BlendvPd: return {3};
    default: return {2};
    }
}

bool is_imm(Kind k) { return k >= Kind::ImmInt && k <= Kind::Imm2Pd; }
bool is_float(Kind k) { return k == Kind::Ps2 || k == Kind::Pd2 || k == Kind::UnaryPs || k == Kind::UnaryPd || k == Kind::ImmPs || k == Kind::ImmPd || k == Kind::Imm2Ps || k == Kind::Imm2Pd || k == Kind::BlendvPs || k == Kind::BlendvPd; }
bool scalar(const std::string& stem) { return stem.ends_with("_ss") || stem.ends_with("_sd"); }   // (no 256-bit form)

using Table = std::map<std::string, Op>;

const Table& table() {
    static const Table t = [] {
        Table out;
        const auto add = [&](const std::string& name, const std::string& text, bool imm, int bytes, std::vector<int> arities = {}) {
            Op& op = out[name];
            op.name = name;
            op.text += text;
            op.imm = imm;
            if (std::find(op.widths.begin(), op.widths.end(), bytes) == op.widths.end()) op.widths.push_back(bytes);
            op.arities = std::move(arities);
        };
        for (const Row& r : kRows) {
            const std::string legacy = r.name;
            const bool imm = is_imm(r.kind);
            add(legacy, define(legacy, r.kind, r.stem, 16), imm, 16, arities_of(r.kind));
            // the VEX forms of the 128-bit registers (the same operation; the upper half is cleared) and, for the floating-point ones, of the 256-bit
            const std::string vex = "v" + legacy + "_avx";
            if (r.kind != Kind::Unary && r.kind != Kind::UnaryPs && r.kind != Kind::UnaryPd) {
                add(vex, define(vex, r.kind, r.stem, 16), imm, 16, arities_of(r.kind));
                if ((is_float(r.kind) || r.kind == Kind::Shift) && !scalar(r.stem)) add(vex, define(vex, r.kind, r.stem, 32), imm, 32, arities_of(r.kind));
            }
            if (!scalar(r.stem)) add("v" + legacy + "_avx2", define("v" + legacy + "_avx2", r.kind, r.stem, 32), imm, 32, arities_of(r.kind));
        }
        // (the forms a program's code reaches beyond the rows: a lane-wise unsigned 64-bit minimum of AVX-512VL, the masked load of AVX2 as the loaded value it is, the 128-bit lane permutes)
        add("vpminuq_avx512vl", define("vpminuq_avx512vl", Kind::Int2, "min_epu64", 16), false, 16, {2});
        add("vpminuq_avx512vl", define("vpminuq_avx512vl", Kind::Int2, "min_epu64", 32), false, 32, {2});
        add("vpmaskmovd_avx2", "inline cb_bytes<16> vpmaskmovd_avx2(cb_bytes<16> m, cb_bytes<16> a) { return cb_from(_mm_and_si128(cb_i(a), _mm_srai_epi32(cb_i(m), 31))); }\n", false, 16, {2});
        add("vpmaskmovd_avx2", "inline cb_bytes<32> vpmaskmovd_avx2(cb_bytes<32> m, cb_bytes<32> a) { return cb_from(_mm256_and_si256(cb_i(a), _mm256_srai_epi32(cb_i(m), 31))); }\n", false, 32, {2});
        add("vperm2f128_avx", "template <int I> inline cb_bytes<32> vperm2f128_avx(cb_bytes<32> a, cb_bytes<32> b) { return cb_from(_mm256_permute2f128_si256(cb_i(a), cb_i(b), I)); }\n", true, 32, {2});
        add("vperm2i128_avx2", "template <int I> inline cb_bytes<32> vperm2i128_avx2(cb_bytes<32> a, cb_bytes<32> b) { return cb_from(_mm256_permute2x128_si256(cb_i(a), cb_i(b), I)); }\n", true, 32, {2});
        add("vmovntdq_avx", "template <std::size_t N> inline cb_bytes<N> vmovntdq_avx(cb_bytes<N> a) { return a; }\n", false, 16);
        add("vmovntdqa_avx", "template <std::size_t N> inline cb_bytes<N> vmovntdqa_avx(cb_bytes<N> a) { return a; }\n", false, 16);
        add("rdtsc", "inline std::uint64_t rdtsc() { return __rdtsc(); }\n", false, 8);
        add("pcmpistri",
            "template <int I> inline std::uint32_t pcmpistri(cb_bytes<16> a, cb_bytes<16> b) { return static_cast<std::uint32_t>(_mm_cmpistri(cb_i(a), cb_i(b), I)); }\n", true, 16);
        add("pcmpistrm", "template <int I> inline cb_bytes<16> pcmpistrm(cb_bytes<16> a, cb_bytes<16> b) { return cb_from(_mm_cmpistrm(cb_i(a), cb_i(b), I)); }\n", true, 16);
        return out;
    }();
    return t;
}

}  // namespace

const std::string& support() {
    static const std::string s = kSupport;
    return s;
}

const Op* find(const std::string& name) {
    if (name.starts_with("cpuid")) {   // cpuid, cpuid_basic_info, cpuid_Version_info ...: the leaf is the argument; the result is the address of four words, in the order the description reads them (eax, ebx, edx, ecx)
        static std::map<std::string, Op> cpuids;
        auto [at, fresh] = cpuids.try_emplace(name);
        if (fresh) {
            at->second.name = name;
            at->second.text =
                "inline std::uintptr_t " + name + "(std::uint32_t leaf, ...) {\n"
                "#if defined(_MSC_VER)\n"
                "    int r[4];\n"
                "    __cpuidex(r, static_cast<int>(leaf), 0);\n"
                "#else\n"
                "    unsigned r[4];\n"
                "    __asm__ volatile(\"cpuid\" : \"=a\"(r[0]), \"=b\"(r[1]), \"=c\"(r[2]), \"=d\"(r[3]) : \"a\"(leaf), \"c\"(0));\n"
                "#endif\n"
                "    static thread_local std::uint32_t words[4];\n"
                "    words[0] = static_cast<std::uint32_t>(r[0]);\n"
                "    words[1] = static_cast<std::uint32_t>(r[1]);\n"
                "    words[2] = static_cast<std::uint32_t>(r[3]);\n"
                "    words[3] = static_cast<std::uint32_t>(r[2]);\n"
                "    return reinterpret_cast<std::uintptr_t>(words);\n"
                "}\n";
        }
        return &at->second;
    }
    const auto it = table().find(name);
    return it == table().end() ? nullptr : &it->second;
}

std::vector<std::string> names() {
    std::vector<std::string> out;
    for (const auto& [name, op] : table()) out.push_back(name);
    return out;
}

}  // namespace cb::translate::cpp17tree::native::vec
