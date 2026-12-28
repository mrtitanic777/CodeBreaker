// Which of the variables that are kept over calls Microsoft C 8 puts in SI, and which in DI.
#pragma once

#include <vector>

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// Whether a register pays for a variable that is only read, by the straight pieces of code it is read in.
enum class Spread {
    No,      // one piece, or none
    Alone,   // pieces that cannot follow each other, one of them with several reads
    Costs,
    Pays,
};

struct Kept {
    std::vector<int> variable;                // the variable of the C each local is (or is one value of)
    std::vector<int> place;                   // of each variable: its turn to get a register, 0 the first
    std::vector<std::vector<bool>> together;  // two variables that are both wanted in one straight piece of code: they never share a register
    std::vector<Spread> spread;               // of each variable
};

Kept kept_over_calls(const Function& function);

}  // namespace cb::build::codegen16
