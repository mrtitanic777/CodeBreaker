// What is done to the instructions once the registers are chosen: loads go into the operands that use them, and each instruction gets its shortest form.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

void fold(Unit& u);

}  // namespace cb::build::codegen32
