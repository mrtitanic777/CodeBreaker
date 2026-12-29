// Functions put in the place of their calls: /Ob1 and /Ob2, #pragma auto_inline, inline_depth and inline_recursion.
#pragma once

#include "build/front/unit.hpp"

namespace cb::build::front {

// Works on the trees of C, which those of C++ are too by now, so that neither generator knows of it. A body that is no expression goes before the
// statement its call stands in; what is worked out before the call is kept in variables then. What nobody calls any more is left out.
void expand_inline(Unit& unit);

}  // namespace cb::build::front
