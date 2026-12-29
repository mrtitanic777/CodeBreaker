// Going through the trees of expressions.
#pragma once

#include <functional>

#include "build/front/arena.hpp"
#include "build/front/tree.hpp"

namespace cb::build::front::cplusplus {

// Each operand of an expression, in the order they are worked out. The visitor may put another in its place.
void for_each_part(Expression& e, const std::function<void(Expression*&)>& visit);

// This node alone once more: its parts are the same ones.
Expression* node_again(Arena& arena, const Expression* e);

// The same tree once more, with temporaries of its own. Its variables stay.
Expression* copy_of(Arena& arena, const Expression* e);

} // namespace cb::build::front::cplusplus
