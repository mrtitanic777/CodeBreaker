// The stack: the registers kept for the caller, room for what is in memory, and where everything is.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// Puts in what saves and gives back registers and makes room.
void add_entry_and_exit(Unit& u);
// Gives every operand on the stack its address. The instructions are in their last order.
void place_operands(Unit& u);

}  // namespace cb::build::codegen32
