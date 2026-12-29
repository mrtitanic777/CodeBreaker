// The quick generator: code without optimization, as Microsoft C 8 has it from its second generator (/Od, /f). Each statement is made on its own, from
// the tree as it stands: variables are in the frame, values in the registers until something else needs those, and then in words of the frame.
#pragma once

#include "build/codegen16/machine.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

MachineCode quick_code(Function& function);

}  // namespace cb::build::codegen16
