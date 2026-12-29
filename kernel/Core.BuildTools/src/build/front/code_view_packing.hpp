// The debug information in a finished program, brought into the form that debuggers read: each type once, and the names of all modules in tables of their own.
// The linker leaves what the object files say, module by module (CodeView 4, NB05); Microsoft's LINK packs it (NB09).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cb::build::front {

// The program with its information packed. Empty: it is done, or there is none in it; else why it stays as the linker left it.
std::string pack_code_view(std::vector<std::uint8_t>& program);

}  // namespace cb::build::front
