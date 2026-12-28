// The 80386's instructions on 32 bits, for longs and far pointers that go from memory to where they are wanted: `push dword [bp+6]`.
#pragma once

#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

// Two pushes of neighbouring words become one of both, as Microsoft C 8 has it: also where they are two arguments that have nothing to do with
// each other. The code is finished: no pass after this one looks at single words.
void join_pushes(std::vector<Ins>& code);

}  // namespace cb::build::codegen16
