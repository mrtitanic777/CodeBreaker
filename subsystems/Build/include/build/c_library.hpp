// build/c_library.hpp -- WinCompiler's own C library (config/clib), for a program that brings none: its headers, its sources, and which of them a program needs.
//
//     for (const c_library::Object& o : c_library::needed(objects, {"_mainCRTStartup"}, c_library::System::Win32)) ...     // compiled, with all that these need themselves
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
// A DLL of 16-bit Windows counts as a system of its own: it starts otherwise, and is called on the stack of the program.
enum class System : std::uint8_t { Win32, Dos, Windows16, Windows16Library };
constexpr bool is_windows16(System s) { return s == System::Windows16 || s == System::Windows16Library; }

struct Target {
    System system = System::Win32;
    char model = 'S';             // the memory model, in 16 bits: S, M, C or L
    Target(System s, char m = 'S') : system(s), model(m) {}     // (a system alone is one, too)
    bool has_far_code() const { return model == 'M' || model == 'L'; }
    bool has_far_data() const { return model == 'C' || model == 'L'; }
};

// The folder to give a compiler as INCLUDE, on the disk (a download unpacks it).
std::filesystem::path include_folder();

struct File {
    std::string name;             // as #include has it: "stdio.h", "sys/stat.h"
    std::string text;
};
std::vector<File> headers();

// A source of the library. Its first line says what it gives: "/* _strlwr _strupr: small and large letters */".
struct Source {
    std::string name;             // below config/clib/source: "string/strlen.c", "system/win32/memory.c"
    std::vector<std::string> gives;       // as C has them: the linker sees an underscore in front. "@WEP": it sees just WEP
};
const std::vector<Source>& sources(System system);

// The symbols that these objects (COFF or OMF) call for and none of them has; and those that they have.
std::set<std::string> missing(std::span<const Bytes> objects);
std::set<std::string> given(std::span<const Bytes> objects);

struct Object {
    std::string source;           // (or the symbol, for one that is put together by hand)
    Bytes bytes;
};
// The library's objects that a program of these objects needs, and all those that they need in turn, compiled now. `also`: symbols that no object calls for (the
// start). What the program has itself is not taken, and what the library does not have is left out.
// Throws Error with the compiler's messages if a source does not compile.
std::vector<Object> needed(std::span<const Bytes> program, const std::set<std::string>& also, Target target);

}  // namespace cb::build::c_library
