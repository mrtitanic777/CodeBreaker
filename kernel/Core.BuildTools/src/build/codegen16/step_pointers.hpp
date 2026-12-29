// Loops over arrays: `p[i]` with i counted up or down is reached through a pointer that moves along, as Microsoft C 8 does.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// The loops still have their test at the top. What is done once before a loop stands before it, marked `enters`.
void step_pointers(Function& function);

}  // namespace cb::build::codegen16
