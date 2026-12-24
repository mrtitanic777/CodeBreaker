// The NES: an iNES / NES 2.0 file (formats/nes.hpp). The PRG ROM is where the CPU sees it at power-on ($8000, or
// $C000 for 16 KB: mirrored at $8000 too), the three 6502 vectors are its entry points, reset first.
#include "ConsoleImage.hpp"

#include "formats/nes.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    return size >= cb::formats::nes::kHeaderSize && std::memcmp(bytes, "NES\x1A", 4) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::nes::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "NES";
    image.machine = "6502";
    const std::uint64_t prgAt = cb::formats::nes::kHeaderSize + rom.trainer.size();
    // Bank switching (a mapper other than NROM) puts other banks there later; at power-on the first and the last are.
    const std::uint64_t visible = std::min<std::uint64_t>(rom.prg.size(), 0x8000);
    if (rom.prg.size() <= 0x4000) {
        image.sections.push_back({"PRG", 0x8000, 0x4000, prgAt, rom.prg.size()});
        image.sections.push_back({"PRG (mirror)", 0xC000, 0x4000, prgAt, rom.prg.size()});
    } else if (rom.prg.size() <= 0x8000) {
        image.sections.push_back({"PRG", 0x8000, visible, prgAt, visible});
    } else {
        image.sections.push_back({"PRG bank 0", 0x8000, 0x4000, prgAt, 0x4000});
        image.sections.push_back({"PRG last bank", 0xC000, 0x4000, prgAt + rom.prg.size() - 0x4000, 0x4000});
    }
    image.entryPoint = rom.vectors.reset;
    image.functions.push_back({rom.vectors.reset, "reset", true});
    image.functions.push_back({rom.vectors.nmi, "nmi", false});
    image.functions.push_back({rom.vectors.irq, "irq", false});
    return image;
}

const ConsoleFormat Format{"NES", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
