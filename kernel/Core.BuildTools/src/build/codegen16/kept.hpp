// Which of the variables that are kept over calls Microsoft C 8 puts in SI, and which in DI.
#pragma once

#include <vector>

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

struct Kept {
    std::vector<int> variable;                // the variable of the C each local is (or is one value of)
    std::vector<int> place;                   // of each variable: its turn to get a register, 0 the first
    std::vector<std::vector<bool>> together;  // two variables that are both wanted in one straight piece of code: they never share a register
};

Kept kept_over_calls(const Function& function);

}  // namespace cb::build::codegen16
