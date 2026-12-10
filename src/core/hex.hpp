// core/hex.hpp -- small hexadecimal formatters kept out of core/text.hpp so a change here does not recompile everything
// that includes the string helpers. (Width-free hex without a prefix is text::hex / text::hex_upper in core/text.hpp.)
#pragma once

#include <cstdint>
#include <string>

namespace cb::text {

// A 32-bit value as "0x" and exactly eight upper-case hexadecimal digits: 0x0000BEEF.
inline std::string hex8(std::uint32_t v) {
    std::string s = "0x00000000";
    for (int i = 9; i > 1; --i, v >>= 4) s[static_cast<std::size_t>(i)] = "0123456789ABCDEF"[v & 15];
    return s;
}

}  // namespace cb::text
