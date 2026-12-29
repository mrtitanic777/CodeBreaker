// Loops that only fill an array or copy one: a repeated string instruction, as Microsoft C 8 has it.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// The loops have their test at the bottom by now, and their counts go down to 0 where they can.
void find_string_loops(Function& function);

}  // namespace cb::build::codegen16
