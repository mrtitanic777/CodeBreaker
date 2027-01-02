// formats/pe_x64_flow.hpp -- the functions of an x64 image that has no exception directory, found from what its code calls.
//
// Windows' own compilers give every x64 function that keeps a frame a `.pdata` entry. A program built without them -- an EFI loader, a kernel
// of someone's own -- states only its entry point: Picasso PC's kernel, 186 KB of code, had one function. Here each known function is read from its
// start, and these start functions too:
//   1. the target of a direct `call`;
//   2. the target of a `jmp` that leaves the function for a place after padding (a tail call);
//   3. a code address the code takes (`lea reg, [rip + d]`) or the data holds (8 bytes, aligned), where the code before it has ended.
//   4. code none of these reached that is aligned and comes after an end and its padding (int3, or the no-ops other compilers pad with), unless it goes
//      back into the function before it: what only a computed address leads to, or nothing.
// The places a switch's table leads to are parts of its function, never functions.
#pragma once

#include <cstdint>
#include <map>
#include <set>

#include "formats/pe.hpp"

namespace cb::formats::pe_x64_flow {

// `starts` (RVAs) and every function reached from them.
std::set<std::uint32_t> follow(const pe::Image& image, std::set<std::uint32_t> starts);

// Where each entry of the table of each switch's jump leads, by the jump (RVAs): up to the next table, or the first entry that leads out of the function.
// `starts`: every function of the image.
std::map<std::uint32_t, std::vector<std::uint32_t>> tables(const pe::Image& image, const std::set<std::uint32_t>& starts);

}  // namespace cb::formats::pe_x64_flow
