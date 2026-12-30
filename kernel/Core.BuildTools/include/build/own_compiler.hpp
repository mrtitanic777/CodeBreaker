// WinCompiler's own compiler, from the source to the object file (src/build/front, codegen16, codegen32): it takes the command line of Microsoft's cl.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "build/tools.hpp"

namespace cb::build::tools {

enum class Bits { Sixteen, ThirtyTwo };

// cl with these arguments: names of files are looked for in `folder`, those of <...> in the folders of `variables`' INCLUDE after the
// ones of /I. Without /c a program is linked, too, with the libraries of LIB. CL holds arguments that stand before the others. (Only
// the variables given here count, not the process's.) Exit code 0, or 2 when something is wrong; what cl writes to the screen is in `out`.
Run compile_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables = {});

// LINK called without cl, as makefiles do: in 16 bits `objects,program,map,libraries,definitions;`, in 32 bits files and options; @NAME is a
// response file. LINK holds options that stand before the others.
Run link_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables = {});

// LIB, which makes libraries of object files: in 32 bits files and options, in 16 bits `library commands,listing,new library;`. It takes no variables.
Run library_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder);

// IMPLIB, which makes the import library of 16-bit DLLs, from the DLLs or from their definition files. It takes no variables.
Run import_library_c(const std::vector<std::string>& arguments, const std::filesystem::path& folder);

// RC, the resource compiler: a script to a .res file and, in 16 bits, the .res file into a finished program. INCLUDE holds folders for the files a
// script includes and names.
Run compile_resources(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables = {});

}  // namespace cb::build::tools
