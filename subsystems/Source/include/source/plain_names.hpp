// source/plain_names.hpp -- a 32-bit program's C as a person would want to read it, whether or not anything names its parts.
//
//     plain_names::Program p{texts, order, header, places};
//     const plain_names::Made made = plain_names::write(p, evidence);      // p rewritten; made.data_file: its variables and tables
//
// The decompiler names a function nothing names after where it is (`sub_0019CB`) and a variable the same way (`iRam0040c3d0`), and writes the
// address of a string or a table as a number. Here, for the source a person reads (never for the C that is built and judged, which keeps the
// decompiler's names):
//
//     functions   one with no name gets one worked out from what it does, and a comment over it that says so, why, and what the assembly calls it:
//                 what Windows calls it back as (WndProc), a message that opens with its name, `msg_CannotOpenFile` after a message only it uses,
//                 `do_CreateFile_ReadFile` after the imports that set it apart, `print_format` for the program's own printf, `return_0`,
//                 `WinMain_part2` for one only WinMain calls. The words before the first underscore are never what Microsoft or anyone called it.
//     variables   the name the program's symbol file gives, else one from how it is used (g_hInstance, WinMain_data), with a definition:
//                 its type, its size and what it holds at the start (`data_file`), strings and tables of pointers as such
//     addresses   the address of a string is the string, that of a variable `&name`, that of a function its name
//     types       a parameter or variable passed to Windows as one type is declared as it (HWND, LPCWSTR), a typedef of the number it is held in
//
// The names and constants of source/readable are written in first.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/ordered_map.hpp"
#include "formats/pe.hpp"
#include "source/readable.hpp"

namespace cb::source::plain_names {

struct Program {
    OrderedMap<std::string, std::string> texts;      // function -> its C
    std::vector<std::string> order;
    std::string header;                              // the declarations every function's C is read after
    OrderedMap<std::uint64_t, std::string> places;   // address -> function
};

struct Text {
    std::string text;
    bool wide = false;
};
struct Suggested {
    std::string name;
    std::string why;   // "passed to CreateThread"
};

struct Evidence {
    const readable::Sdk* sdk = nullptr;           // required
    const formats::pe::Image* image = nullptr;    // required
    std::function<std::optional<Text>(std::uint32_t)> string_at;   // the string at an address
    std::function<bool(std::uint32_t)> is_code;      // does the program run the byte at an address? Without it nothing between the functions is data
    std::map<std::uint32_t, std::string> symbols;    // what the program's symbol file calls what is at an address, as the linker had it
    std::map<std::uint32_t, Suggested> suggested;    // names other rules work out (naming/proposals), by function address
};

struct Variable {
    std::uint32_t address = 0, size = 0;
    std::string name;
    std::string definition;
};

struct Made {
    std::size_t functions = 0;   // functions given a name
    std::size_t variables = 0;   // variables and tables defined
    std::string data_file;       // their definitions, "" without any; its first lines include nothing
    std::vector<Variable> defined;   // the same one by one, by address
};

Made write(Program& program, const Evidence& evidence);

// Is this a name the decompiler made of an address (`sub_0019CB`)?
bool is_placeholder(std::string_view name);
// The words of a message as part of a name: "Cannot open file %s\n" -> "CannotOpenFile"; "" where it has no words.
std::string words_as_name(std::string_view message);

}  // namespace cb::source::plain_names
