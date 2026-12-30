// Programs for DOS: .exe and .com files, and raw images of memory.
#pragma once

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// In the format that the program's plan names.
Bytes dos_program(const Program& program, const Program::Say& say);

}  // namespace cb::build::linking
