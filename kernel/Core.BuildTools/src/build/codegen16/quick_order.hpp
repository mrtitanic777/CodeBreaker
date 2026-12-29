// The order of a function's steps as Microsoft C's quick generator has them.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// Loops that ask at their top whether they run on ask at their bottom, and are entered there.
void ask_at_the_bottom(Function& function);

}  // namespace cb::build::codegen16
