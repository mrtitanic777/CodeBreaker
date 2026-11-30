// decompile/cpp_program.hpp -- was a Windows program written in C++? One answer for everyone who needs it (the lane that writes the program, the line `convert`
// says its language on): a program that carries run-time type information (a class the compiler made a table for), or imports the C++ runtime
// (MSVCP*.dll, __CxxFrameHandler*, _CxxThrowException) or a decorated name (`?name@Class@@...`) is C++, and comes back as C++ source, whatever its size
// -- a C program has none of these. The program's own classes are not asked for: a C++ program of free functions and the library's string and vector is C++.
#pragma once

#include "formats/pe.hpp"

namespace cb::decompile::cpp_program {

// The image is a 32-bit or 64-bit Windows program (x86 or x64).
bool written_in_cpp(const formats::pe::Image& image);

}  // namespace cb::decompile::cpp_program
