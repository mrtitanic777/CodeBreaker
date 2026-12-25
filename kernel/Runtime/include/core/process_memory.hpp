// core/process_memory.hpp -- the memory of this process as the system gives it: a range of addresses taken as it is needed, how much
// the process holds, and a ceiling on it. For an allocator (decompile/engine/small_blocks.hh) and its account (governor.cc): nothing
// here allocates, and the header is plain C++17 for the decompiler engine.
#pragma once

#include <cstddef>

namespace cb::process_memory {

inline constexpr std::size_t kPlace = std::size_t{1} << 16;   // a range begins at a multiple of this

// `bytes` of addresses with no memory behind them yet; null when there is no such range.
char* reserve(std::size_t bytes);
// Puts memory, all zero, behind a part of a reserved range (whole pages); false when there is none to be had.
bool use(char* at, std::size_t bytes);
// What the process holds for itself alone, in bytes; negative when the system does not say.
long long held();
// Has the system refuse this process memory past `bytes` (Windows; elsewhere nothing changes).
void set_ceiling(unsigned long long bytes);

}  // namespace cb::process_memory
