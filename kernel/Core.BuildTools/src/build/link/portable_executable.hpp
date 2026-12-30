// Programs and libraries for Windows NT and 95: the PE file.
#pragma once

#include <cstdint>

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// `stub`: the program for DOS in front, whole. `resources`: a .res file, or nothing. `time`: of the link, in seconds since 1970.
Bytes portable_executable(const Program& program, ByteView stub, ByteView resources, std::uint32_t time);

}  // namespace cb::build::linking
