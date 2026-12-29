// The tree written out as instructions, every value in a register of its own: a variable's load is an instruction by itself, and stays one until the
// registers are chosen (tidy.hpp puts it back into the operand).
#pragma once

#include <stdexcept>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// Thrown for what the generator does not do yet.
class NotYet : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

Unit lower(Function& f);

}  // namespace cb::build::codegen32
