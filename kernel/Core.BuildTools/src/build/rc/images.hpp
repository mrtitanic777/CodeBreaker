// Icons, cursors, bitmaps and fonts: files of their own that become resources.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/rc/messages.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

// A bitmap's file without the header that only a file has. Nothing wrong: `fault` stays empty.
Bytes bitmap(const Bytes& file, std::optional<Say>& fault);

struct Images {
    bool is_icon = true;
    std::vector<Bytes> images;
    Bytes group;                    // what names them
};
// An .ico or .cur file; the images get the numbers from `first` on. Nothing when it is neither.
std::optional<Images> images(const Bytes& file, std::uint16_t first);

// What Windows reads first of a file of fonts: the number, header, device and face of each.
Bytes font_directory(const std::vector<std::pair<std::uint16_t, Bytes>>& fonts, bool is_32);
inline constexpr std::size_t kFontHeader = 0x71;

}  // namespace cb::build::rc
