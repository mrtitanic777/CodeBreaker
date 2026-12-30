// Whether a function's code can come to the end of the function without a return.
#pragma once

#include "build/front/tree.hpp"

namespace cb::build::front {

// Looks at what is written alone, as Microsoft's C++ compilers do: a loop whose condition is a constant other than 0 ends by a break only, and a
// `continue` in a do loop is not followed.
bool comes_to_end(const Statement* s);

}  // namespace cb::build::front
