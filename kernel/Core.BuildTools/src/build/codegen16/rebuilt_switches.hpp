// The chains of `if (x == 1) ... if (x == 2) ...` a decompiler writes for a switch: a switch again (Function::shortest).
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// The chains that Function::chains says are made switches; how many there are is put in Function::chains_found.
void find_rebuilt_switches(Function& function);

}  // namespace cb::build::codegen16
