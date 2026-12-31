// What a program of segments (for DOS, for 16-bit Windows) has for debuggers, as LINK 5.60 hands it to CVPACK. Each segment that the modules have in
// common counts, with its name and its class: a place is its number and the offset in it, however many of them the loader knows as one.
#pragma once

#include <string>
#include <vector>

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// `libraries`: their names, in the order of their numbers.
Bytes code_view_of_segments(const Program& program, std::vector<std::string> libraries);

}  // namespace cb::build::linking
