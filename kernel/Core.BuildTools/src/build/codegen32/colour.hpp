// The registers chosen: values that are wanted at the same time are neighbours in a graph, and neighbours get different ones.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// Every register in the code is the processor's afterwards. What finds none is kept on the stack.
void colour(Unit& u);
// Of those on the stack: what a register still has is not loaded again, and what nothing loads is not stored.
void reload_less(Unit& u);

}  // namespace cb::build::codegen32
