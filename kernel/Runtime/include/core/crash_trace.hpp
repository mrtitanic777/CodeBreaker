// core/crash_trace.hpp -- the last words of a program: text written with no buffer and no allocation, and where a crash happened.
// Plain C++17, for the decompiler engine's own program.
#pragma once

#include <cstddef>

namespace cb::crash_trace {

// Writes `size` bytes to the standard output (1) or the standard error (2) at once.
void write(int stream, const char* text, std::size_t size);
// From here on a crash (an access violation, the stack used up) writes where it happened on the standard error, before the process
// ends as it would: each frame's function, file and line, from the program's .pdb where there is one. (Windows; elsewhere nothing changes.)
void on();

}  // namespace cb::crash_trace
