// The order of the finished instructions, chosen for the Pentium.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// The processor begins two instructions at once where the second has nothing to do with the first, and waits a cycle where an address is made of a
// register that has just been written: instructions are taken in the order that pairs them and avoids the wait. The operands' places are still open
// (Operand::local): where the stack is at each instruction is worked out after this.
void schedule(Unit& u);

}  // namespace cb::build::codegen32
