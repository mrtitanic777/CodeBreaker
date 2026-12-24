// MSX: a cartridge image (formats/msx.hpp) that starts "AB" (at its first byte, or at $4000 of a 48 KB image that fills
// pages 0 to 2). It sits at $4000, $0000 or $8000, told by its INIT address; INIT, then STATEMENT and DEVICE where they
// point into the image, are the entry points.
#include "ConsoleImage.hpp"

#include "formats/msx.hpp"

#include <algorithm>

namespace FormatsConsoles {
namespace {

bool AbAt(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 2 && bytes[at] == 'A' && bytes[at + 1] == 'B';
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    return AbAt(bytes, size, 0) || AbAt(bytes, size, 0x4000) ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::msx::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "MSX";
    image.machine = "Z80";
    const std::uint64_t bytesInSpace = std::min<std::uint64_t>(program.image.size(), 0x10000 - program.origin);
    image.sections.push_back({"ROM", program.origin, bytesInSpace, 0, bytesInSpace});
    if (program.entries.empty()) {   // a cartridge with no machine-code entry (BASIC only): the image's start
        image.entryPoint = program.origin;
        image.functions.push_back({program.origin, "start", true});
        return image;
    }
    image.entryPoint = program.entries.front().address;
    bool first = true;
    for (const auto& entry : program.entries) {
        image.functions.push_back({entry.address, std::string(entry.name), first});
        first = false;
    }
    return image;
}

const ConsoleFormat Format{"MSX", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
