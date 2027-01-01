// formats/pe_x64_flow.hpp -- the functions of an x64 image that has no exception directory, found from what its code calls.
//
// Windows' own compilers give every x64 function that keeps a frame a `.pdata` entry. A program built without them -- an EFI loader, a kernel
// of someone's own -- states only its entry point: Picasso PC's kernel, 186 KB of code, had one function. Here each known function is read from its
// start, and these start functions too:
//   1. the target of a direct `call`;
//   2. the target of a `jmp` that leaves the function for a place after padding (a tail call);
//   3. a code address the code takes (`lea reg, [rip + d]`) or the data holds (8 bytes, aligned), where the code before it has ended.
// What only a computed address reaches stays unfound.
#pragma once

#include <cstdint>
#include <set>

#include "formats/pe.hpp"

namespace cb::formats::pe_x64_flow {

// `starts` (RVAs) and every function reached from them.
std::set<std::uint32_t> follow(const pe::Image& image, std::set<std::uint32_t> starts);

}  // namespace cb::formats::pe_x64_flow
