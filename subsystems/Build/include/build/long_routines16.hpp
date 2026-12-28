// build/long_routines16.hpp -- the routines a program's 16-bit code calls to multiply, divide and shift integers of 4 bytes (build/codegen16/long_routines.hpp:
// __aFlmul and its like, and Open Watcom's __U4M, __I4M, __U4D and __I4D), as C source with their instructions, for a link that has no library of Microsoft's. They are written from what they are to do.
#pragma once

#include <set>
#include <span>
#include <string>
#include <string_view>

#include "core/bytes.hpp"

namespace cb::build {

// Those of the routines that these objects (OMF) call and none of them holds.
std::set<std::string> long_routines_missing(std::span<const Bytes> objects);

// The C file with them, for CodeBreaker's 16-bit compiler.
// Open Watcom's have one name near and far: `far_code` says which the program calls.
std::string long_routines_source(const std::set<std::string>& names, bool far_code);

}  // namespace cb::build
