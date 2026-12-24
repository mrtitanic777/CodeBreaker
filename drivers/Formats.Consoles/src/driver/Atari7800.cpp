// The Atari 7800: an A78 cartridge image (formats/atari7800.hpp), a 128-byte header and the ROM. A linear ROM sits at the
// top of the 6502C's address space (16 KB at $C000 ... 48 KB at $4000); a SuperGame board shows its first 16 KB bank at
// $8000 at power-on and keeps the last bank fixed at $C000. The vectors (NMI, RESET, IRQ at $FFFA) are the entry points.
#include "ConsoleImage.hpp"

#include "formats/atari7800.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // "ATARI7800" at byte 1 of the header is what the format is told by.
    return size >= cb::formats::atari7800::kHeaderSize && std::memcmp(bytes + 1, "ATARI7800", 9) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace a78 = cb::formats::atari7800;
    const auto rom = a78::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "A7800";
    image.machine = "6502";
    image.name = rom.title;
    const std::uint64_t at = a78::kHeaderSize;
    if (rom.supergame) {
        const std::uint64_t bank = a78::kBankSize;
        image.sections.push_back({"ROM bank 0", 0x8000, bank, at, bank});
        image.sections.push_back({"ROM fixed bank", 0xC000, bank, at + rom.fixed_bank() * bank, bank});
    } else {
        image.sections.push_back({"ROM", rom.base, rom.data.size(), at, rom.data.size()});
    }
    image.entryPoint = rom.vectors.reset;
    image.functions.push_back({rom.vectors.reset, "reset", true});
    image.functions.push_back({rom.vectors.nmi, "nmi", false});
    image.functions.push_back({rom.vectors.irq, "irq", false});
    return image;
}

const ConsoleFormat Format{"A7800", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
