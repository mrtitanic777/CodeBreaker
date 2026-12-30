// The dictionary at the end of a 16-bit library: it leads from a name to the page its module begins on.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cb::build::front {

inline constexpr std::size_t kDictionaryBlock = 512;

// `names` with their pages, put in in this order. `least`: as many blocks at least.
std::vector<std::uint8_t> library_dictionary(const std::vector<std::pair<std::string, std::uint32_t>>& names, std::size_t least = 2);

}  // namespace cb::build::front
