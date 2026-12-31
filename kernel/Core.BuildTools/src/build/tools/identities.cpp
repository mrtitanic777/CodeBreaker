// build/tools/identities.cpp -- see tools.hpp. What WinCompiler's compiler, linker and assembler are made of (identity.cmake).
#include "build/tools.hpp"
#include "own_tools_identity.hpp"

namespace cb::build::tools {

bool available() { return true; }

std::string_view own_compiler_identity() { return CB_OWN_COMPILER_IDENTITY; }
std::string_view own_linker_identity() { return CB_OWN_LINKER_IDENTITY; }
std::string_view own_assembler_identity() { return CB_OWN_ASSEMBLER_IDENTITY; }

}  // namespace cb::build::tools
