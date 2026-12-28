// Variables that only hold a copy of something that stays as it is: a segment register, a parameter that is never changed, an address. The C of
// rebuilt modules is full of them.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// Puts what is copied where the copy is read, and drops the copy. True when something changed.
bool use_originals(Function& function);

// A function's tree of its own: the generator changes the one it is given.
Function copy_of(const Function& function);

}  // namespace cb::build::codegen16
