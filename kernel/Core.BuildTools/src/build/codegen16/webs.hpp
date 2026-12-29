// A variable of the C that holds several values one after the other, each with its own uses, made a variable for each of them: every one can then
// have a register of its own, be put in where it is used, or go when nothing uses it.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// True when something changed.
bool split_values(Function& function);

// Local::may_be_ungiven, for a function nothing has been done to yet: what is read so later on and not here is the generator's fault (ungiven.hpp).
void note_ungiven(Function& function);

}  // namespace cb::build::codegen16
