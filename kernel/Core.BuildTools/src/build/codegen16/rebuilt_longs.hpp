// A long that a decompiler writes as its two halves, `f(n + 1, n + 1 >> 15)`: a long again (Function::shortest).
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// Words that stand together on the stack, of which the high one is the sign of the low one's value, become one argument.
// The halves of a difference with its borrow are one difference.
void find_rebuilt_longs(Function& function);

}  // namespace cb::build::codegen16
