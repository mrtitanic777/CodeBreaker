// Functions that call setjmp: its call comes back a second time, and what was changed until then has to hold.
#pragma once

#include "build/front/unit.hpp"

namespace cb::build::front {

// Marks them (FunctionDeclaration::Options::returns_twice): all their variables stay in memory, as with 1.52c and 2.0,
// whatever is optimized. Standard C promises that for volatile ones only, but programs count on it, MFC 2.5's TRY among
// them. The C of a rebuilt module calls setjmp by another name: there `#pragma returns_twice(name)` says which (/NF only).
//
// In 32 bits a call of _setjmp by its name calls _setjmp3 from here on, which is told how many words follow: none, or in a function with __try the
// two that longjmp needs to leave its blocks. As cl does, not for a call through a pointer or of _setjmpex; what a rebuilt module calls stays.
void mark_what_returns_twice(Unit& unit);

} // namespace cb::build::front
