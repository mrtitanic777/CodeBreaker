// A tree written out, with every conversion the language makes, for tests and for looking at.
#pragma once

#include <string>

#include "build/front/tree.hpp"

namespace cb::build::front {

// (+ (value a) 1): the operator, then its operands.
std::string text_of(const Expression* e);
std::string text_of(const Statement* s);
std::string text_of(const Initializer* i);

}  // namespace cb::build::front
