// Statements that nothing comes to: behind a return or a jump, and behind a condition that is known.
#pragma once

#include "build/front/unit.hpp"

namespace cb::build::front {

// Works on the trees of C, which those of C++ are too by now. Of functions made with optimization only, as Microsoft's compilers do it.
void leave_out_unreachable(Unit& unit);

}  // namespace cb::build::front
