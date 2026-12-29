// The loops a decompiler writes for `rep movs`, `rep stos` and `repne scasb`: those instructions again (Function::shortest).
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// The loops have their test at the bottom by now.
void find_rebuilt_strings(Function& function);

}  // namespace cb::build::codegen16
