// Programs and libraries for 16-bit Windows: the NE file.
#pragma once

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// `stub`: the program for DOS in front, whole. `resources`: a .res file, or nothing.
Bytes new_executable(const Program& program, ByteView stub, ByteView resources);

}  // namespace cb::build::linking
