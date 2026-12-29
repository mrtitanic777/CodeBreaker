// The 80486 waits when a register is set and the next instruction reaches memory through it. Microsoft C puts something else between the two where it can.
#pragma once

#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

// `labels`: how many there are in the code.
void fill_gaps(std::vector<Ins>& code, int labels);

}  // namespace cb::build::codegen16
