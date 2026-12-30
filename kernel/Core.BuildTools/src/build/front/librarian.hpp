// The command line of Microsoft's LIB: object files in, a library out.
#pragma once

#include <string>
#include <vector>

#include "build/front/compile.hpp"
#include "build/front/target.hpp"

namespace cb::build::front {

// 32 bits: object files, libraries and options in any order (/OUT, /LIST, /REMOVE, /EXTRACT; /DEF, /EXPORT, /INCLUDE, /NAME for the library of a DLL). 16 bits: library commands,listing,new library; with
// the commands +FILE -MODULE -+FILE *MODULE -*MODULE. @NAME is a response file in both.
Compiled run_librarian(const std::vector<std::string>& arguments, Machine machine, const Host& host);

// ... of 16 bits (librarian16.cpp).
Compiled run_librarian16(const std::vector<std::string>& arguments, const Host& host);

// The command line of Microsoft's IMPLIB (import_librarian16.cpp): options, the library to be made, and 16-bit DLLs or their definition files.
Compiled run_import_librarian16(const std::vector<std::string>& arguments, const Host& host);

}  // namespace cb::build::front
