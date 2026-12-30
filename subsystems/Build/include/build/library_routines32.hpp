// build/library_routines32.hpp -- the routines of Microsoft's C library that a program's 32-bit code calls without its C saying so (build/codegen32): integers
// of 8 bytes, a float made an integer, a large frame, the frames of __try. For a link that has no library of Microsoft's; written from what they are to do.
#pragma once

#include <set>
#include <span>
#include <string>

#include "core/bytes.hpp"

namespace cb::build {

// Those of the routines that these objects (OMF) call and none of them holds, with the ones they call themselves. One that a line of the link imports
// (import 'NAME' ...) is the import's: the program has it from its own C library.
std::set<std::string> library_routines32_missing(std::span<const Bytes> objects, std::span<const std::string> lines);

// The assembly file with them, for CodeBreaker's assembler. With __global_unwind2 the program must have KERNEL32's RtlUnwind, as _RtlUnwind@16.
std::string library_routines32_source(const std::set<std::string>& names);
// ... and assembled (OMF).
Bytes library_routines32_object(const std::set<std::string>& names);

}  // namespace cb::build
