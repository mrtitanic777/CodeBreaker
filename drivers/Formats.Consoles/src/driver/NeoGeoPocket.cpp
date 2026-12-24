// The SNK Neo Geo Pocket and Pocket Color: a cartridge image (formats/ngp.hpp). The TLCS-900/H has 24 address lines
// and the file is the ROM from its first byte, at $200000 (its first 64 bytes are the header the BIOS reads). The
// program's start address from that header is the entry.
#include "ConsoleImage.hpp"

#include "formats/ngp.hpp"

#include <algorithm>
#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // The SNK licence text that opens the header: "COPYRIGHT BY SNK CORPORATION", or the same licensed (a space first).
    if (size < cb::formats::ngp::kHeaderSize || size > cb::formats::ngp::kMaxSize) {
        return 0;
    }
    return std::memcmp(bytes, "COPYRIGHT BY SNK CORPORATION", 28) == 0 || std::memcmp(bytes, " LICENSED BY SNK CORPORATION", 28) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace ngp = cb::formats::ngp;
    const auto rom = ngp::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = rom.header.colour ? "NGPC" : "NGP";
    image.machine = "TLCS-900H";
    image.name = rom.header.title;
    image.addressBits = 24;
    image.sections.push_back({"ROM", ngp::kRomBase, rom.data.size(), 0, rom.data.size()});
    image.entryPoint = rom.header.start;
    image.functions.push_back({rom.header.start, "start", true});
    return image;
}

const ConsoleFormat Format{"NGP", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
