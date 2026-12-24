// The ColecoVision: a cartridge image (formats/coleco.hpp), up to 32 KB, which the BIOS checks at $8000 for $AA $55 or
// $55 $AA. The whole cartridge sits at $8000; its start address, then the RST $08 .. $38 and NMI vectors that hold a
// jump or a return, are the entry points.
#include "ConsoleImage.hpp"

#include "formats/coleco.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // The BIOS's own check: $AA $55 (title screen first) or $55 $AA (game at once).
    const bool magic = size >= 0x24 && (bytes[0] ^ bytes[1]) == 0xFF && (bytes[0] == 0xAA || bytes[0] == 0x55);
    return magic ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::coleco::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "COLECO";
    image.machine = "Z80";
    image.name = program.header.title;
    image.sections.push_back({"ROM", cb::formats::coleco::kOrigin, program.image.size(), 0, program.image.size()});
    image.entryPoint = program.header.start;
    image.functions.push_back({program.header.start, "start", true});
    for (const auto& entry : program.entries) {
        if (entry.address != program.header.start) {
            image.functions.push_back({entry.address, entry.name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"COLECO", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
