// What is done for loops before the code of whole.hpp is made, in the function's trees.
#pragma once

#include "build/codegen32/whole.hpp"

namespace cb::build::codegen32::whole {

// while (c) x; is if (c) do x; while (c); and the if is left out where c is known to hold. For size, a jump to the one test stands for the if.
void turn_loops(Function& f);

// An address in a loop that takes more than an instruction's operand to say, and that a counter of the loop is a part of, gets a variable of its own: set in
// front of the loop, and changed with the counter. After turn_loops.
void step_addresses(Function& f);

}  // namespace cb::build::codegen32::whole
