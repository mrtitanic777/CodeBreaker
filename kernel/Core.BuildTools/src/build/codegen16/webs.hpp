// A variable of the C that holds several values one after the other, each with its own uses, made a variable for each of them: every one can then
// have a register of its own, be put in where it is used, or go when nothing uses it.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// True when something changed.
bool split_values(Function& function);

}  // namespace cb::build::codegen16
