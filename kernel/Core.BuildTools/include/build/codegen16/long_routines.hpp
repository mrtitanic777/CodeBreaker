// build/codegen16/long_routines.hpp -- the routines of Microsoft C's library that 16-bit code calls for integers of 4 bytes, by name and by how they are called:
//
//   __aFlmul  __aFldiv  __aFuldiv  __aFlrem  __aFulrem     two values pushed, high half first: of a product the left one, of a quotient the divisor. DX:AX is the result
//   __aFlshl  __aFlshr  __aFulshr                          the value in DX:AX, the count in CL, the result in DX:AX
//   __aFNalmul ...                                         a value in memory changed where it is: the other value pushed (a count: a word whose low byte it is), then its near address
//   __aFFalmul ...                                         the same with its far address
//
// __aN... are the near ones of the small and compact models. Each takes its arguments off the stack itself. AX, BX, CX, DX, ES and the flags are lost.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace cb::build::codegen16 {

enum class LongForm : std::uint8_t { Values, Near, Far };   // both by value; the left one at a near, at a far address
enum class LongOperator : std::uint8_t { Mul, Div, UnsignedDiv, Rem, UnsignedRem, Shl, Shr, UnsignedShr };

inline constexpr unsigned kLongOperators = 8, kLongForms = 3;
inline constexpr unsigned kLongRoutines = 2 * kLongForms * kLongOperators;

// A routine's place in the table: also in _rtinfo.h of Open Watcom's generator, which writes its name into the object.
constexpr unsigned long_routine(bool far_code, LongForm form, LongOperator op) {
    return ((far_code ? 1u : 0u) * kLongForms + static_cast<unsigned>(form)) * kLongOperators + static_cast<unsigned>(op);
}

inline constexpr std::array<std::string_view, kLongRoutines> kLongRoutineNames = {
    "__aNlmul",   "__aNldiv",   "__aNuldiv",   "__aNlrem",   "__aNulrem",   "__aNlshl",   "__aNlshr",   "__aNulshr",
    "__aNNalmul", "__aNNaldiv", "__aNNauldiv", "__aNNalrem", "__aNNaulrem", "__aNNalshl", "__aNNalshr", "__aNNaulshr",
    "__aNFalmul", "__aNFaldiv", "__aNFauldiv", "__aNFalrem", "__aNFaulrem", "__aNFalshl", "__aNFalshr", "__aNFaulshr",
    "__aFlmul",   "__aFldiv",   "__aFuldiv",   "__aFlrem",   "__aFulrem",   "__aFlshl",   "__aFlshr",   "__aFulshr",
    "__aFNalmul", "__aFNaldiv", "__aFNauldiv", "__aFNalrem", "__aFNaulrem", "__aFNalshl", "__aFNalshr", "__aFNaulshr",
    "__aFFalmul", "__aFFaldiv", "__aFFauldiv", "__aFFalrem", "__aFFaulrem", "__aFFalshl", "__aFFalshr", "__aFFaulshr",
};

}  // namespace cb::build::codegen16
