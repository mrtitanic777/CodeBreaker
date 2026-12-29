// Functions that call setjmp: its call comes back a second time, and what was changed until then has to hold.
#pragma once

#include "build/front/unit.hpp"

namespace cb::build::front {

// Marks them (FunctionDeclaration::Options::returns_twice): all their variables stay in memory, as with 1.52c and 2.0,
// whatever is optimized. Standard C promises that for volatile ones only, but programs count on it, MFC 2.5's TRY among
// them. Not with /NF: a rebuilt module's code stays.
void mark_what_returns_twice(Unit& unit);

} // namespace cb::build::front
