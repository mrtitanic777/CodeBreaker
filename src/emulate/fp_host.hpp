// emulate/fp_host.hpp -- the host's floating point as the ARM cores need it, the same on every compiler and C library: the larger and the smaller of two numbers, and the sum,
// difference, product and quotient of two when one of them is a NaN.
//
// std::fmax and std::fmin leave open which zero comes back from fmax(-0, +0) and which NaN from two NaNs, and a compiler is free to give either by the order it happens to put the
// operands in (GCC does: the same call, inlined in two places, came back with a different sign of zero), so two cores that both "called fmax" disagreed. These are what the ARM
// manual says for a zero (the larger of +0 and -0 is +0, the smaller -0) and, as fmax and fmin do, return the other operand when one is a NaN.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace cb::emulate {

template <class T>
T fp_max(T x, T y) {
    if (std::isnan(x)) return y;
    if (std::isnan(y)) return x;
    if (x == y) return std::signbit(x) ? y : x;   // (equal: only the zeros differ, and +0 is the larger)
    return x > y ? x : y;
}

template <class T>
T fp_min(T x, T y) {
    if (std::isnan(x)) return y;
    if (std::isnan(y)) return x;
    if (x == y) return std::signbit(x) ? x : y;   // (-0 is the smaller)
    return x < y ? x : y;
}


// The ARM manual's choice of the NaN that an operation on two numbers returns when one is a NaN (FPProcessNaNs, with the default NaN mode off): the first signaling NaN, else the
// first quiet one, made quiet. The host's add, subtract, multiply and divide return the first operand's NaN, but a compiler may swap the operands of an addition or a
// multiplication (they commute), and with it which NaN comes back: GCC did, so a core that only wrote `x + y` gave the other operand's payload.
template <class T>
bool fp_nan_result(T x, T y, T& result) {
    using I = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
    constexpr I quiet = I{1} << (std::numeric_limits<T>::digits - 2);
    const auto signaling = [](T v) { return std::isnan(v) && (std::bit_cast<I>(v) & quiet) == 0; };
    if (!std::isnan(x) && !std::isnan(y)) return false;
    const T pick = signaling(x) ? x : signaling(y) ? y : std::isnan(x) ? x : y;
    result = std::bit_cast<T>(static_cast<I>(std::bit_cast<I>(pick) | quiet));
    return true;
}

// The NaN an operation on x and y returns, or `result` when neither is one (the operation made the NaN). Kept out of line: NaNs
// are rare, and with this in it MSVC does not inline the operation.
template <class T>
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
T fp_nan_or(T x, T y, T result) {
    T n;
    return fp_nan_result(x, y, n) ? n : result;
}

// `result` of an operation on x and y. A NaN operand always makes the result a NaN, so any other result needs no check of the operands.
template <class T>
T fp_choose_nan(T x, T y, T result) {
    return result == result ? result : fp_nan_or(x, y, result);   // (a NaN is the one value not equal to itself)
}

template <class T>
T fp_add(T x, T y) {
    return fp_choose_nan(x, y, x + y);
}
template <class T>
T fp_sub(T x, T y) {
    return fp_choose_nan(x, y, x - y);
}
template <class T>
T fp_mul(T x, T y) {
    return fp_choose_nan(x, y, x * y);
}
template <class T>
T fp_div(T x, T y) {
    return fp_choose_nan(x, y, x / y);
}

}  // namespace cb::emulate
