// What is done to a 16-bit function's instructions once they have their registers: values that are at hand already are not fetched again, what
// nothing reads is dropped, jumps are shortened, and the function gets its entry and its ways out.
#pragma once

#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

struct Body {
    std::vector<Ins> code;
    int labels = 0;
};

// `is_private`: the locals whose address goes nowhere.
// `stored_whole`: the locals of which Microsoft C stores both halves when one is read.
void tidy(Body& body, const std::vector<bool>& is_private, const std::vector<bool>& stored_whole, bool favour_size);

// How often each local is still read or written in memory, more for what is in a loop.
std::vector<int> uses_in_memory(const Body& body, std::size_t locals);

// The frame, the registers kept, and what the function does when it is entered and left.
// `locals`: the function's, and after them the places of values that no register was left for.
void finish(Body& body, const Function& function, const std::vector<Local>& locals);

}  // namespace cb::build::codegen16
