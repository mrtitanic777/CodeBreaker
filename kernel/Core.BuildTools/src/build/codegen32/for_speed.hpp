// What Visual C++ writes otherwise for speed when the registers are chosen.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// A byte or a word made wider without its sign: the register is cleared before it is loaded, or its upper part after it.
void widen_in_two_steps(Unit& u);
// A copy that is then shifted by three or less: one LEA.
void shift_in_copying(Unit& u);

}  // namespace cb::build::codegen32
