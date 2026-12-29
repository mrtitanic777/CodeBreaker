// How Microsoft C 8 multiplies by a small number for speed: by doubling and adding, from the number's highest bit down.
#pragma once

#include <vector>

namespace cb::build::codegen16 {

struct Doubling {
    int times = 0;     // how often the value so far is doubled
    int adds = 0;      // what is done then with the value it began with: 1 added, -1 taken off, 0 nothing
};

// The steps for 3 to 15 when that is no power of two; none for any other number, which the processor multiplies by.
std::vector<Doubling> doublings_for(int number);

}  // namespace cb::build::codegen16
