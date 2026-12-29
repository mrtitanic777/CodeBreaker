// Instructions made shorter than Microsoft C 8 has them, where the C of a rebuilt module gives both compilers long ones (Function::shortest).
#pragma once

#include "build/codegen16/tidy.hpp"

namespace cb::build::codegen16 {

// The code has its registers, and `tidy` is through with it. True when something changed: `tidy` may find more to do then.
bool shorten(Body& body, const LocalFacts& locals, int processor);

}  // namespace cb::build::codegen16
