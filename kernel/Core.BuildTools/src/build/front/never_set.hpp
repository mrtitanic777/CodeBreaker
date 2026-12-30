// Local variables that are read and that nothing gives a value: /NV, no switch of Microsoft's, for the C of a rebuilt module. There such a variable stands
// for what the original had in a register or in a buffer, so that the C is not to be trusted.
#pragma once

#include <string>
#include <vector>

#include "build/front/unit.hpp"

namespace cb::build::front {

// Their names, a function after the other. It goes by the order of the text alone, as Open Watcom's warning W200 does: a variable is named when it is read
// before the first label (a loop's head and what follows an `if` are labels, a case is none) with nothing in front of it that gives it a value, or when
// nothing in the function gives it one. Its address taken, or a member of it named, counts as a value.
std::vector<std::string> never_set(const Unit& unit);

}  // namespace cb::build::front
