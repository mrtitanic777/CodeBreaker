// A function made ready for code that keeps nothing in registers: for the few that the generator has no better code for.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// Every value is worked out by a step of its own and waits in the frame, so that each step is one operator on variables and numbers.
void take_in_small_steps(Function& f);

// Changes in place whose value is used, where that takes the reading, the work and the writing apart: of a volatile one, and of 4 bytes where a routine works.
void take_changes_apart(Function& f);

}  // namespace cb::build::codegen16
