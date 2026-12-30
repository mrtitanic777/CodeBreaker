// build/c_library.hpp -- WinCompiler's own C library (config/clib), for a program that brings none: its headers, its sources, and which of them a program needs.
//
//     auto wanted = c_library::missing(objects);
//     wanted.insert("_mainCRTStartup");
//     for (const c_library::Object& o : c_library::needed(wanted, c_library::System::Win32)) ...     // compiled, with all that these need themselves
#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::c_library {

// What a program is made for; config/clib/source/system has a folder for each.
enum class System : std::uint8_t { Win32 };

// The folder to give a compiler as INCLUDE, on the disk (a download unpacks it).
std::filesystem::path include_folder();

struct File {
    std::string name;             // as #include has it: "stdio.h", "sys/stat.h"
    std::string text;
};
std::vector<File> headers();

// A source of the library. Its first line says what it gives: "/* strlen strcpy: length and copies */".
struct Source {
    std::string name;             // below config/clib/source: "string_copy.c", "system/win32/memory.c"
    std::vector<std::string> gives;
};
const std::vector<Source>& sources(System system);

// The symbols that these objects (COFF or OMF) call for and none of them has.
std::set<std::string> missing(std::span<const Bytes> objects);

struct Object {
    std::string source;
    Bytes bytes;
};
// The library's objects with these symbols, and all those that they need in turn, compiled now. A symbol that the library does not have is left out.
// Throws Error with the compiler's messages if a source does not compile.
std::vector<Object> needed(const std::set<std::string>& symbols, System system);

}  // namespace cb::build::c_library
