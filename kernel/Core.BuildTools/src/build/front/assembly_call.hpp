// Files in assembler language on cl's line: Visual C++ 1.52c starts the assembler for them, MASM, as its user has it.
#pragma once

#include <string>
#include <vector>

#include "build/front/command_line.hpp"

namespace cb::build::front {

// MASM's own command line: `-DX=1 -Ifolder -Zi a.asm, a.obj, NUL, NUL`.
std::vector<std::string> masm_arguments(const CommandLine& command, const CommandLine::Source& source, const std::vector<std::string>& standard_folders);

// The same for ML, for one who has that alone (MASM 6.0 and later). It finds the folders of INCLUDE itself.
std::vector<std::string> ml_arguments(const std::vector<std::string>& masm);

}  // namespace cb::build::front
