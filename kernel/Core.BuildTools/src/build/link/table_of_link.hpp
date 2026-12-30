// The order of LINK's table of names, which its programs show: it numbers exports and places variables in it.
#pragma once

#include <cstddef>
#include <string_view>

namespace cb::build::linking {

// A sum over the letters without their case, the length before them. (Measured with LINK 5.60.)
inline unsigned place_in_table_of_link(std::string_view name) {
    const auto letter = [&](std::size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(name[i])) | 0x20u; };
    const auto turned = [](unsigned v) { return (v << 4 | v >> 12) & 0xFFFFu; };
    auto sum = static_cast<unsigned>(name.size());
    std::size_t i = 0;
    for (; i + 4 <= name.size(); i += 4) sum = turned(sum) ^ (letter(i) | letter(i + 1) << 8) ^ (letter(i + 2) | letter(i + 3) << 8);
    for (; i < name.size(); ++i) sum = turned(sum) ^ letter(i);
    constexpr unsigned kPlaces = 0x4000;
    return sum % kPlaces;
}

}  // namespace cb::build::linking
