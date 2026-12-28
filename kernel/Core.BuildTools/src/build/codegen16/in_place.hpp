// Results worked out in the register of a variable that is not needed any more.
#pragma once

#include "build/codegen16/lower.hpp"

namespace cb::build::codegen16 {

// `g = c + b`, with c in SI since a call and wanted no longer: `add si,[b]`, not `mov ax,[b]; add ax,si`. What is given back is worked out in AX,
// from the variable on.
void work_in_place(Lowered& function);

}  // namespace cb::build::codegen16
