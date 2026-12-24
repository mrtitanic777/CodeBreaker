// The Vectrex: a cartridge image (formats/vectrex.hpp), up to 32 KB, that starts with the BIOS's header `g GCE`. The ROM
// sits at $0000 of the 6809's address space; the program starts at the byte after the header's last zero, its one fixed
// way in (a game's interrupts go through RAM vectors it fills in).
#include "ConsoleImage.hpp"

#include "formats/vectrex.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    return size >= 8 && size <= cb::formats::vectrex::kMaxSize && std::memcmp(bytes, "g GCE", 5) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::vectrex::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "VECTREX";
    image.machine = "6809";
    for (const auto& line : rom.title) {   // the title lines, as the BIOS draws them
        if (!image.name.empty()) {
            image.name += ' ';
        }
        image.name += line.text;
    }
    image.sections.push_back({"ROM", 0x0000, rom.data.size(), 0, rom.data.size()});
    image.entryPoint = rom.entry;
    image.functions.push_back({rom.entry, "start", true});
    return image;
}

const ConsoleFormat Format{"VECTREX", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
