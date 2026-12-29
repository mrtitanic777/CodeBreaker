// A number that several instructions near each other hold, taken from a register they can all have it from (Function::shortest).
#pragma once

#include "build/codegen16/tidy.hpp"

namespace cb::build::codegen16 {

// The last step before the bytes are made: only registers nothing needs there are used, from the 80386 on with their upper halves.
void share_numbers(Body& body, int processor);

}  // namespace cb::build::codegen16
