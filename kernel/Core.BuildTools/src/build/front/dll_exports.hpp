// What a DLL gives to others, and the two files LIB 2.50 (Visual C++ 2.0) makes of it: the import library, which a program that uses the DLL is
// linked with, and the .exp file, an object with the table of exports, which the DLL itself is linked with.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cb::build::front {

struct Export {
    std::string name;               // in the DLL
    std::string inside;             // the DLL's own symbol: _f@4; of one that is passed on to another DLL: OTHER.name
    std::string outside;            // the symbol the import library has for it, without __imp_
    std::uint32_t number = 0;       // its ordinal; 0: any
    bool has_name = true;           // else others know it by its number alone
    bool is_data = false;           // reached through __imp_ only
    bool is_constant = false;       // ... or by its symbol, which then is the address of a pointer to it
    bool is_private = false;        // not in the import library
    bool is_passed_on = false;
    bool is_by_number = false;      // the import library asks for the number
};

struct DllExports {
    std::string dll;                // MYDLL.dll
    std::vector<Export> all;        // in the order they were named
    std::string description;        // of the definition file: goes into the DLL as a constant
    std::string for_linker;         // options: -DLL -OUT:MYDLL.dll
};

// Gives a number to each that has none: the free ones, from the lowest one given (or from 1).
void number_exports(std::vector<Export>& exports);

// Both take exports that are numbered.
std::vector<std::uint8_t> import_library_of(const DllExports& dll, bool has_debug_information);
std::vector<std::uint8_t> exports_object_of(const DllExports& dll);

}  // namespace cb::build::front
