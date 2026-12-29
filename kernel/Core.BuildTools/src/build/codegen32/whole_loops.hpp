// What is done for loops before the code of whole.hpp is made, in the function's trees.
#pragma once

#include <cstddef>
#include <set>
#include <vector>

#include "build/codegen32/whole.hpp"

namespace cb::build::codegen32::whole {

// while (c) x; is if (c) do x; while (c); and the if is left out where c is known to hold. For size, a jump to the one test stands for the if.
void turn_loops(Function& f);

// An address in a loop that takes more than an instruction's operand to say, and that a counter of the loop is a part of, gets a variable of its own: set in
// front of the loop, and changed with the counter. After turn_loops. False: there is none.
bool step_addresses(Function& f);

// Variables that stay on the coprocessor's stack in an innermost loop, with all their digits, as Visual C++ 2.0 has them without /Op: those that the loop
// works on and does not copy from memory or to it. Not where anything is called, nor in a function with exceptions.
struct KeptFloats {
    std::size_t begin = 0, end = 0;      // the steps: they are loaded before `begin`, and stored behind `end` and at every other way out
    std::vector<int> locals;             // the first one lowest
    std::vector<bool> is_set;            // of each: whether it has a value before the loop
    std::vector<bool> is_wanted;         // ... and whether it is wanted after it
    std::set<int> labels;                // that stand in the loop
};
std::vector<KeptFloats> floats_to_keep(const Function& f);

}  // namespace cb::build::codegen32::whole
