// WinCompiler's own compiler, from the source to the object file (src/build/front, codegen16, codegen32): it takes the command line of Microsoft's cl.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "build/tools.hpp"

namespace cb::build::tools {

enum class Bits { Sixteen, ThirtyTwo };

// cl with these arguments: names of files are looked for in `folder`, those of <...> in the folders of `variables`' INCLUDE after the
// ones of /I. Without /c a 32-bit program is linked, too, with the libraries of LIB. CL holds arguments that stand before the others. (Only
// the variables given here count, not the process's.) Exit code 0, or 2 when something is wrong; what cl writes to the screen is in `out`.
Run compile_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables = {});

}  // namespace cb::build::tools
