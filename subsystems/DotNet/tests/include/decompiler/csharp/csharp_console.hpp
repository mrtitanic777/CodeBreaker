// csharp_console.hpp -- what csharp_decompiler_test.cpp asks of the operating system (Windows/, Posix/).
#pragma once

#include <string>

namespace cb::dotnet::decompiler::csharp {

// ilspycmd writes its standard output through Console.Out, whose encoding is the console's code page: UTF-8 by default here (a UTF-8
// console). CB_DN_CS_CODEPAGE=437 writes what a console of that code page gets: a character it has no code for becomes its best fit.
std::string encode_like_console(const std::string& utf8);

// CB_DN_CS_CRASH=1: a crash prints its code and the module-relative addresses of the call stack (look them up in a linker /MAP file).
void install_crash_filter();

}  // namespace cb::dotnet::decompiler::csharp
