// Loads take EAX, ECX and EDX in turn.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// A value that is loaded, used within its block and not changed gets the register that was written longest ago, of those that are free as long as
// it is wanted.
void take_turns(Unit& u);

}  // namespace cb::build::codegen32
