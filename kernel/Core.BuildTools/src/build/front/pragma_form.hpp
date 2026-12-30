// Whether a #pragma is written as it has to be.
#pragma once

#include "build/front/token.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

// Says what is wrong with it, with Microsoft's numbers. False: nothing is to be done for it.
bool is_well_written(Unit& unit, const Pragma& pragma);

}  // namespace cb::build::front
