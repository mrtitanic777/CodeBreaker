#include "build/rc/images.hpp"

#include <algorithm>
#include <cstddef>

namespace cb::build::rc {
namespace {

std::uint32_t at16(const Bytes& b, std::size_t at) { return static_cast<std::uint32_t>(b[at] | b[at + 1] << 8); }
std::uint32_t at32(const Bytes& b, std::size_t at) { return at16(b, at) | at16(b, at + 2) << 16; }

void u16(Bytes& to, std::uint32_t v) {
    to.push_back(static_cast<std::uint8_t>(v));
    to.push_back(static_cast<std::uint8_t>(v >> 8));
}
void u32(Bytes& to, std::uint32_t v) {
    u16(to, v);
    u16(to, v >> 16);
}

}  // namespace

Bytes bitmap(const Bytes& file, std::optional<Say>& fault) {
    constexpr std::size_t kFileHeader = 14, kCoreHeader = 12, kInfoHeader = 40;
    if (file.size() < kFileHeader + 4 || file[0] != 'B' || file[1] != 'M') return fault = Say::BitmapFormat, Bytes{};
    const std::uint32_t header = at32(file, kFileHeader);
    if (header != kCoreHeader && header != kInfoHeader) return fault = Say::BitmapHeader, Bytes{};
    return Bytes(file.begin() + kFileHeader, file.end());
}

std::optional<Images> images(const Bytes& file, std::uint16_t first) {
    constexpr std::size_t kHeader = 6, kPlace = 16, kLeastImage = 16;
    if (file.size() < kHeader || at16(file, 0) != 0 || (at16(file, 2) != 1 && at16(file, 2) != 2)) return std::nullopt;
    Images out;
    out.is_icon = at16(file, 2) == 1;
    const std::size_t count = at16(file, 4);
    if (file.size() < kHeader + count * kPlace) return std::nullopt;
    out.group.assign(file.begin(), file.begin() + kHeader);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t place = kHeader + i * kPlace, size = at32(file, place + 8), from = at32(file, place + 12);
        if (from > file.size() || size > file.size() - from || size < kLeastImage) return std::nullopt;
        Bytes image;
        if (out.is_icon) {
            append(out.group, ByteView(file).subspan(place, 4));
        } else {    // (the image begins with the place that points; the group has the width and the height of the picture with its mask)
            append(image, ByteView(file).subspan(place + 4, 4));
            u16(out.group, at16(file, from + 4));
            u16(out.group, at16(file, from + 8));
        }
        append(image, ByteView(file).subspan(from, size));
        u16(out.group, at16(file, from + 12));      // planes
        u16(out.group, at16(file, from + 14));      // bits
        u32(out.group, static_cast<std::uint32_t>(image.size()));
        u16(out.group, first + static_cast<std::uint32_t>(i));
        out.images.push_back(std::move(image));
    }
    return out;
}

Bytes font_directory(const std::vector<std::pair<std::uint16_t, Bytes>>& fonts, bool is_32) {
    constexpr std::size_t kDevice = 0x65, kFace = 0x69;     // (where the header says where the texts are)
    constexpr std::size_t kHeaderIn32 = 148;
    Bytes out;
    u16(out, static_cast<std::uint32_t>(fonts.size()));
    for (const auto& [id, font] : fonts) {
        u16(out, id);
        if (is_32) {                // (the texts are left out)
            append(out, ByteView(font).first(std::min(font.size(), kHeaderIn32)));
            out.resize(out.size() + (kHeaderIn32 - std::min(font.size(), kHeaderIn32)) + 2);
            continue;
        }
        append(out, ByteView(font).first(kFontHeader));
        for (const std::size_t place : {kDevice, kFace}) {
            std::size_t at = at32(font, place);
            if (at != 0)
                while (at < font.size() && font[at] != 0) out.push_back(font[at++]);
            out.push_back(0);
        }
    }
    return out;
}

}  // namespace cb::build::rc
