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

// Whether a parameter that gets a new value is in a register: in SI or DI when it is held where something is called, else by how many of them
// the call needs.
enum class Crowd { No, Room, Full, Held };

struct Kept {
    std::vector<int> variable;                // the variable of the C each local is (or is one value of)
    std::vector<int> place;                   // of each variable: its turn to get a register, 0 the first
    std::vector<std::vector<bool>> together;  // two variables that are both wanted in one straight piece of code: they never share a register
    std::vector<Spread> spread;               // of each variable
    std::vector<bool> is_parameter;
    std::vector<bool> is_replaced;            // a parameter whose own value is never read
    std::vector<Local::Shared> shared;
    std::vector<bool> near_bytes;             // a parameter read twice in a piece of code that also reaches a byte through a pointer
    std::vector<Crowd> crowd;
    std::vector<bool> crowded_out;            // of three or more in a function whose ways meet again: it stays in the frame
    std::vector<bool> in_di;                  // the second of two that one block keeps over its calls: DI, also when AX serves the first
    std::vector<bool> held_result;            // a variable that only a call gives its value, held over another call
    std::vector<bool> has_place;              // what a call gave, crowded out as well: its word in the frame is there though AX serves every use
    std::vector<bool> with_held;              // a parameter that calls leave CX to, but wanted in one piece of code with such a result: SI or DI
    std::vector<int> beside;                  // the most parameters that one block with a call reads besides this one
};

// A parameter that a loop reads, and beside it no more than one other place or loop: the loop gets a copy of its own, made just before it, and
// the parameter itself stays in the frame.
void copy_for_loops(Function& function);

Kept kept_over_calls(const Function& function);

}  // namespace cb::build::codegen16
