// Local variables that are read before they have a value: C4700 where nothing can have given them one, C4701 where only some ways do.
#pragma once

#include "build/front/unit.hpp"

namespace cb::build::front {

// Works on the trees of C, before functions are put in the place of their calls. Microsoft's optimizers are the ones that say it: nobody hears of a
// function that is not optimized.
void warn_of_uninitialized(Unit& unit);

}  // namespace cb::build::front
