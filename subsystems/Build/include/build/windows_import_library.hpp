// build/windows_import_library.hpp -- the import libraries of Windows (kernel32.lib, libw.lib) made from CodeBreaker's lists when a link asks for one.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/tool_run.hpp"

namespace cb::build {

// What our librarians make a library of. uuid.lib has no DLL: it is OLE's identifiers as data.
struct ImportLibrarySource {
    std::string c;                          // 32 bits: functions with the names and arguments of the DLL's, or the data; empty in 16 bits
    std::vector<std::string> definitions;   // a definition file for each DLL (32 bits: one, or none)
};
// ... for the library of this name; nothing when the lists know no such DLL.
std::optional<ImportLibrarySource> windows_import_library(std::string_view library, Processor target);

// The functions of a 32-bit library that comes from a DLL, each as the linker names it: _Sleep@4.
struct WindowsImport {
    std::string symbol, dll, name;
};
std::vector<WindowsImport> windows_imports32(std::string_view library);

}  // namespace cb::build
