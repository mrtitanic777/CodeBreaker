// CodeBreaker's own 32-bit code generator: a C function in, the code Microsoft Visual C++ 2.0 would have made of it out, as near as it can.
// The tree is the 16-bit generator's, with an int of 32 bits and pointers that are a U32. docs/development/own-compiler.md says how it is made and measured.
#pragma once

#include <string>

#include "build/codegen16/codegen16.hpp"

namespace cb::build::codegen32 {

using codegen16::Function;
using codegen16::Result;

// `steps`: the instructions after each step are added to it, for finding faults.
// The function's code, or why there is none. The function's tree is changed on the way. Every place the linker fills in has 4 bytes.
Result generate(Function& function, std::string* steps = nullptr);

}  // namespace cb::build::codegen32
