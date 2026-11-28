// decompile/period16.hpp -- 16-bit Windows C in the period's own spelling, not the decompiler's.
//
//     std::string c = period16::text(decompiled);      int2 -> int, uint2 / xunknown2 -> WORD, uint4 -> DWORD, int4 -> LONG ...
//     std::string h = period16::header(m_h);           the same, its typedefs of the decompiler's names replaced by the period's
//
// The decompiler names a value by its size (int2, uint1, xunknown4: two bytes, signed or not or not known). Code written for
// Windows 3.x and 95 says the same with the SDK's names and C's own: BYTE, WORD, DWORD and LONG, char and int. Each name below is
// the same C type as the one it replaces on the 16-bit target (OpenWatcom wcc, -j: char is signed; int is 16 bits), so what is
// compiled is the same code. The 16-bit build compiles the text in this spelling and writes it into the module's source form
// (functions::Compiler::period16); its own passes, which run before, read the decompiler's.
#pragma once

#include <string>
#include <string_view>

namespace cb::decompile::period16 {

// The decompiler's type name -> the period's, or "" for a name that is not one of them.
std::string_view period_name(std::string_view decompiler_name);
// `c` with every one of those names, as a whole identifier, in the period's spelling.
std::string text(std::string_view c);
// A header: the typedefs that define the decompiler's names go (each is a type the period's names below already are), the period's
// are defined first where the header does not include windows.h, then the rest as text().
std::string header(std::string_view h);

}  // namespace cb::decompile::period16
