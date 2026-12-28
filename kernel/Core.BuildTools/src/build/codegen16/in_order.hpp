// The sides of what may be worked out either way round, put in the order Microsoft C 8 takes them in.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// `a + b` and `b + a`, `a > b` and `b < a` give the same code: the variable declared last is taken first.
void put_in_order(Function& function);

}  // namespace cb::build::codegen16
