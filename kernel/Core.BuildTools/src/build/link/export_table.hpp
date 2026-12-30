// The functions that a library for Windows NT gives to others: the section .edata.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::linking {

struct ExportEntry {
    std::string name;                       // empty: it has only its number
    std::uint32_t address = 0;              // from the program's base on
    std::optional<std::uint16_t> ordinal;   // none: the first that is free
    std::string passed_on;                  // DLL.NAME: the function is there
};
// `address`: where the section stands. `library`: the name it says of itself. `time`: then it is laid out as LINK 2.50 does it.
Bytes export_table(std::vector<ExportEntry> entries, const std::string& library, std::uint32_t address, std::optional<std::uint32_t> time);

}  // namespace cb::build::linking
