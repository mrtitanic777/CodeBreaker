// The Bandai WonderSwan and WonderSwan Color: a cartridge image (formats/wonderswan.hpp). The NEC V30MZ has 20
// address lines; the ROM ends at $FFFFF, so a file of up to 896 KB sits from $100000 minus its size and a larger
// one shows its last 896 KB (the rest is bank-switched). The last 16 bytes of the file are the footer, which is also
// the reset code (the CPU starts at $FFFF0, a far jump); the entry is where that jump goes.
//
// There is no header to name the console: the cartridge is told by its footer alone (a power-of-two size of 64 KB to
// 16 MB, the far jump, and the checksum the footer holds), so a file is claimed only when that checksum is right, with
// the weaker confidence of 60. A dump whose checksum is wrong is not recognised without its extension.
#include "ConsoleImage.hpp"

#include "formats/wonderswan.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    namespace wonderswan = cb::formats::wonderswan;
    if (size < 0x10000 || size > 0x1000000 || (size & (size - 1)) != 0) {
        return 0;
    }
    const std::uint8_t* footer = bytes + size - wonderswan::kFooter;
    if (footer[0] != 0xEA) {   // the far jump to the start
        return 0;
    }
    // The footer's checksum: the sum of every byte but the last two, modulo 2^16.
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i + 2 < size; ++i) {
        sum += bytes[i];
    }
    const std::uint32_t held = static_cast<std::uint32_t>(footer[14]) | static_cast<std::uint32_t>(footer[15]) << 8;
    return (sum & 0xFFFF) == held ? 60 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace wonderswan = cb::formats::wonderswan;
    const auto rom = wonderswan::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = rom.is_color() ? "WSC" : "WS";
    image.machine = "V30MZ";
    image.addressBits = 20;
    const std::uint64_t mapped = rom.mapped();
    image.sections.push_back({"ROM", rom.base(), mapped, rom.data.size() - mapped, mapped});
    image.entryPoint = rom.entry();
    image.functions.push_back({rom.entry(), "start", true});
    const std::uint32_t reset = wonderswan::kEnd - static_cast<std::uint32_t>(wonderswan::kFooter);   // $FFFF0: the footer's far jump
    if (reset != rom.entry()) {
        image.functions.push_back({reset, "reset", false});
    }
    return image;
}

const ConsoleFormat Format{"WS", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
