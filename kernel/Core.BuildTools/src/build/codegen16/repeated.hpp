// What a straight piece of code works out more than once is worked out once and kept, as Microsoft C 8 does.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

void share_repeated(Function& function);

}  // namespace cb::build::codegen16
