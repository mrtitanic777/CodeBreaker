// recompile/import_names.hpp -- the name the recompiled program gives a console import's thunk: the runtime's `__imp__` function.
//
//     import_symbol("xam.xex", 1)          -> "__imp__NetDll_WSAStartup"
//     import_symbol("xbdm.xex", 7)         -> "__imp__xbdm_Ordinal_7"
//
// The names are Xenia's export tables for xam.xex and xboxkrnl.exe (src/recompile/import_tables/*_table.inc, Xenia's licence beside them), the ones
// the Xbox 360 runtime implements its exports by; an ordinal they do not name, and every ordinal of another library, is
// `__imp__<library stem>_Ordinal_<n>`, which the runtime reports when it is called.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace cb::recompile {

std::string import_symbol(std::string_view library, std::uint32_t ordinal);

}  // namespace cb::recompile
