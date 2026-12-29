// What is done for loops before the code of whole.hpp is made, in the function's trees.
#pragma once

#include "build/codegen32/whole.hpp"

namespace cb::build::codegen32::whole {

// while (c) x; is if (c) do x; while (c); and the if is left out where c is known to hold. For size, a jump to the one test stands for the if.
void turn_loops(Function& f);

}  // namespace cb::build::codegen32::whole
