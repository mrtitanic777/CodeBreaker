// Functions put in the place of their calls: /Ob1 and /Ob2, #pragma auto_inline, inline_depth and inline_recursion.
#pragma once

#include <functional>

#include "build/front/unit.hpp"

namespace cb::build::front {

// Works on the trees of C, which those of C++ are too by now, so that neither generator knows of it. A body that is no expression goes before the
// statement its call stands in; what is worked out before the call is kept in variables then. What nobody calls any more is left out.
void expand_inline(Unit& unit);

// Every expression in a statement and every part of one.
void for_every_expression(Statement& s, const std::function<void(Expression&)>& visit);
// Every statement in one, that one first: as they begin in the source.
void for_every_statement(Statement& s, const std::function<void(Statement&)>& visit);

}  // namespace cb::build::front
