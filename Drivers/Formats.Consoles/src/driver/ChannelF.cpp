// The Fairchild Channel F: a Videocart image (formats/chf.hpp), the bytes in the F8's memory from $0800 (the BIOS's two
// 1 KB ROMs, below it, are not in the file). The BIOS starts the cartridge at $0800, which begins `LR 5,A` `NOP`
// ($55 $2B). The file has no header: that start is its only mark, so it is a weak one (60).
#include "ConsoleImage.hpp"

#include "formats/chf.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    const bool pages = size != 0 && size % 256 == 0 && size <= cb::formats::chf::kMaxSize;
    return pages && bytes[0] == 0x55 && bytes[1] == 0x2B ? 60 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::chf::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "CHF";
    image.machine = "F8";
    image.sections.push_back({"ROM", cb::formats::chf::kBase, rom.data.size(), 0, rom.data.size()});
    image.entryPoint = cb::formats::chf::kBase;
    image.functions.push_back({cb::formats::chf::kBase, "start", true});
    return image;
}

const ConsoleFormat Format{"CHF", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
