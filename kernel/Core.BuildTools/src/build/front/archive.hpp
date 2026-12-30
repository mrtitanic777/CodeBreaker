// The files that hold many object files: Windows' 32-bit libraries.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::front {

struct ArchiveMember {
    std::string name;                       // a.obj
    std::vector<std::uint8_t> bytes;
    std::vector<std::string> symbols;       // those the library's index leads to this member with
    std::string mode = "0";                 // what Unix lets whom do with the file
};

// The two indexes, then the members in their order. A name stands in one member's `symbols` only. `order`: that of the first index's names, by member;
// empty: as they stand.
std::vector<std::uint8_t> make_archive(const std::vector<ArchiveMember>& members, const std::vector<std::size_t>& order = {});

// Its members, without `symbols`. Nothing: this is no library.
std::optional<std::vector<ArchiveMember>> read_archive(std::string_view file);

}  // namespace cb::build::front
