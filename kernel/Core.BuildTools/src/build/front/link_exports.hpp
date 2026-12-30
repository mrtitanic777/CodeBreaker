// The exports of a 32-bit link: what the linker lists of them (OPTION IMPFILE), and the .exp file, which says them to a link instead of all else.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/dll_exports.hpp"

namespace cb::build::front {

// A line for each: number, name, the DLL's own symbol, the import library's, and words (NUMBER, NONAME, DATA, CONSTANT, PRIVATE, PASSEDON).
std::vector<Export> listed_exports(std::string_view list);

// What the bytes of a .exp file say; nothing: it is none. `outside` stays empty.
std::optional<DllExports> read_exports_object(std::string_view bytes);

// Whether an object asks for exports of its own (__declspec(dllexport)).
bool exports_something(std::string_view object);

// Where an object asks for the program to begin (-entry:NAME, as assemblers write it); empty: it does not.
std::string entry_of_object(std::string_view object);

// An export for the linker: export 'name'.3='_symbol' noname
std::string export_directive(const Export& e);

// The import library as those of Visual C++ 4.0 are (import_library_of: as LIB 2.50 makes them): the entries of the table have other names,
// and libraries of both kinds in one program would make two ends of it.
std::vector<std::uint8_t> import_library_of_4(const DllExports& dll);

}  // namespace cb::build::front
