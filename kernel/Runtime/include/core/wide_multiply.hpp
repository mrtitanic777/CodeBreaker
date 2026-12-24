// core/wide_multiply.hpp -- the full product of two 64-bit numbers, on every compiler and processor CodeBreaker is built for.
#pragma once

#include <cstdint>

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

namespace cb {

// The low 64 bits of a * b; the high ones through `high`.
inline std::uint64_t multiply_64x64(std::uint64_t a, std::uint64_t b, std::uint64_t* high) {
#if defined(_MSC_VER) && defined(_M_X64)
    return _umul128(a, b, high);
#elif defined(__SIZEOF_INT128__)
    const unsigned __int128 product = static_cast<unsigned __int128>(a) * b;
    *high = static_cast<std::uint64_t>(product >> 64);
    return static_cast<std::uint64_t>(product);
#else   // (a 32-bit processor: from the four products of the halves)
    const std::uint64_t a0 = a & 0xFFFFFFFFull, a1 = a >> 32, b0 = b & 0xFFFFFFFFull, b1 = b >> 32;
    const std::uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    const std::uint64_t middle = (p00 >> 32) + (p01 & 0xFFFFFFFFull) + (p10 & 0xFFFFFFFFull);
    *high = p11 + (p01 >> 32) + (p10 >> 32) + (middle >> 32);
    return (middle << 32) | (p00 & 0xFFFFFFFFull);
#endif
}

}  // namespace cb
