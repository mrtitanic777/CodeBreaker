// Drivers for Windows 3.x and 95 (VxDs): the LE file.
#pragma once

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// `stub`: the program for DOS in front. Fault: something that such a driver cannot have.
Bytes linear_executable(const Program& program, ByteView stub);

}  // namespace cb::build::linking
