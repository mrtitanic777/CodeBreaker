// What is done to a 16-bit function's instructions once they have their registers: values that are at hand already are not fetched again, what
// nothing reads is dropped, jumps are shortened, and the function gets its entry and its ways out.
#pragma once

#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

struct Body {
    std::vector<Ins> code;
    int labels = 0;
    // The registers as parameters are loaded into them where several are (ranges.hpp); empty: by their places. The function begins with `at_start`.
    std::vector<Reg> load_order;
    RegSet at_start = 0;
    // For a debugger: the registers each local was given (none: it is in memory), and, once there is a frame, where each variable is.
    std::vector<RegSet> in_registers;
    std::vector<MachineCode::Home> homes;
};

// What is known of the locals, by their numbers.
struct LocalFacts {
    std::vector<bool> is_private;     // its address goes nowhere
    std::vector<bool> stored_whole;   // Microsoft C stores both halves when one is read
    std::vector<int> place;           // the local whose place in memory it has: its own number, but for one value of a variable that has several
};

// `joins`: two instructions on neighbouring words may become one of the 80386 (longs_of_386.hpp).
void tidy(Body& body, const LocalFacts& locals, bool favour_size, bool joins);

// How often each local is still read or written in memory, more for what is in a loop.
std::vector<int> uses_in_memory(const Body& body, std::size_t locals);

// The frame, the registers kept, and what the function does when it is entered and left.
// `locals`: the function's, and after them the places of values that no register was left for.
void finish(Body& body, const Function& function, const std::vector<Local>& locals);

// `dec cx; jnz` back to where a loop begins is one instruction, a byte shorter. (The last step: nothing asks after it what is read and written.)
void count_with_loop(Body& body);

}  // namespace cb::build::codegen16
