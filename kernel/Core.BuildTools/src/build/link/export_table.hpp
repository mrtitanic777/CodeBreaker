// The functions that a library for Windows NT gives to others: the section .edata.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

struct ExportEntry {
    std::string name;                       // empty: it has only its number
    std::uint32_t address = 0;              // from the program's base on
    std::optional<std::uint16_t> ordinal;   // none: the first that is free
    std::string passed_on;                  // DLL.NAME: the function is there
    std::string known_as, internal;         // its name even when it has only its number, and the symbol in the program
    bool has_own_number = false;            // the directives said it
    bool is_data = false, is_constant = false, is_private = false;
};
// Those that the directives and the objects ask for, each with its ordinal.
std::vector<ExportEntry> exports_of(const Program& program);
void number_exports(std::vector<ExportEntry>& entries, bool is_like_link_32);

// `address`: where the section stands. `library`: the name it says of itself. `time`: then it is laid out as LINK 2.50 does it.
Bytes export_table(const std::vector<ExportEntry>& entries, const std::string& library, std::uint32_t address, std::optional<std::uint32_t> time);

// What an import library is made from, a line for each: number, name, what stands behind it, what programs call it, and words, with a tab after each but the last.
std::string export_list(const std::vector<ExportEntry>& entries);

}  // namespace cb::build::linking
