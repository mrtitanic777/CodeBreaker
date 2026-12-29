// Floating point for the 16-bit code generator: each operator becomes steps on the stack of the 8087, or of the library's routines that work without one.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// What a FloatStep does (its `value`): the first byte of the instruction, and the second one, or with an address the digit that belongs in its register field.
namespace x87 {
inline constexpr int kLoad32 = 0xD900, kLoad64 = 0xDD00, kLoad80 = 0xDB05, kLoadI16 = 0xDF00, kLoadI32 = 0xDB00, kLoadI64 = 0xDF05;
inline constexpr int kStore32 = 0xD902, kStore64 = 0xDD02, kStorePop32 = 0xD903, kStorePop64 = 0xDD03, kStorePop80 = 0xDB07;
inline constexpr int kWith32 = 0xD800, kWith64 = 0xDC00;   // and the operator's digit
inline constexpr int kAdd = 0, kMul = 1, kComparePop = 3, kSub = 4, kSubFrom = 5, kDiv = 6, kDivInto = 7;
inline constexpr int kAddPop = 0xDEC1, kMulPop = 0xDEC9, kSubPop = 0xDEE9, kSubFromPop = 0xDEE1, kDivPop = 0xDEF9, kDivIntoPop = 0xDEF1;   // (below the top `op` the top; From, Into: the other way round)
inline constexpr int kNegate = 0xD9E0, kAbsolute = 0xD9E1, kZero = 0xD9EE, kOne = 0xD9E8, kCompareTwoPop = 0xDED9, kPop = 0xDDD8, kStatusInAx = 0xDFE0, kStatus = 0xDD07;
inline constexpr int kWait = 0x9B00;                       // what was stored is there
}  // namespace x87

// Afterwards no value of the tree is a floating one: only FloatStep and FloatStatus know them, and calls that leave one on the stack.
void take_floats_apart(Function& f);

}  // namespace cb::build::codegen16
