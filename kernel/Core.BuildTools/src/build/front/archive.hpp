// The files that hold many object files: Windows' 32-bit libraries.
#pragma once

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
};

// The two indexes, then the members in their order. A name stands in one member's `symbols` only.
std::vector<std::uint8_t> make_archive(const std::vector<ArchiveMember>& members);

// Its members, without `symbols`. Nothing: this is no library.
std::optional<std::vector<ArchiveMember>> read_archive(std::string_view file);

}  // namespace cb::build::front
