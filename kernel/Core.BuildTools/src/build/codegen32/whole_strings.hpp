// Loops that do no more than fill or copy, in the trees of whole.hpp: string instructions do them.
#pragma once

#include "build/codegen32/whole.hpp"

namespace cb::build::codegen32::whole {

// `i++, j++;` becomes two statements, and `p = p + 4` becomes `p += 4`: the passes over loops look for these.
void plain_statements(Function& f);

// A loop whose statements only store one value each, or copy from one object with a name to another, becomes Op::Fill and Op::Move, as with Visual C++ 2.0.
// With `shortest` also a loop that copies by pointers, where a string instruction does the same bytes in the same order. Before turn_loops.
void use_strings(Function& f);
// Whether it has such a loop.
bool has_strings(Function& f);

}  // namespace cb::build::codegen32::whole
