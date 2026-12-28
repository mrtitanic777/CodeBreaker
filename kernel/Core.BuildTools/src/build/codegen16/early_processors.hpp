// What the 8086 and 8088 (/G0) do not have: a number pushed, a shift by more than one, and a product with a number that goes to any register.
#pragma once

#include "build/codegen16/lower.hpp"

namespace cb::build::codegen16 {

// The same code without them, as Microsoft C 8 has it.
void use_early_instructions(Lowered& function, bool favour_size);

}  // namespace cb::build::codegen16
