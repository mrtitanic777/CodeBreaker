// toolchain/microsoft_switches.hpp -- what Microsoft C's switches for a memory model (/AM, /AMw, /Alfu) say of the segments.
#pragma once

#include <string_view>

namespace cb::toolchain {

// Whether they say that the stack is not in the data segment: /AMw and /AMu, or another model's.
bool has_own_stack_segment(std::string_view microsoft_switches);
// ... whether every function sets DS itself, whatever it was (/A?u).
bool loads_data_segment(std::string_view microsoft_switches);

}  // namespace cb::toolchain
