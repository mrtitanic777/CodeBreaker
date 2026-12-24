// The Game Boy Advance: a cartridge image (formats/gba.hpp). The whole ROM is where the console maps it, $08000000; the
// BIOS runs the first instruction there (in ARM state, normally a branch to the real start), so that is the entry point,
// and the branch's target follows it as a function.
#include "ConsoleImage.hpp"

#include "formats/gba.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // The BIOS compares the logo at $04 with its own copy, and the reader requires the fixed $96 at $B2: nothing else has both.
    const auto& logo = cb::formats::gba::kLogo;
    if (size < cb::formats::gba::kHeaderSize || size > cb::formats::gba::kMaxRom) {
        return 0;
    }
    return std::memcmp(bytes + 4, logo.data(), logo.size()) == 0 && bytes[0xB2] == cb::formats::gba::kFixedValue ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::gba::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "GBA";
    image.machine = "ARM7TDMI";
    image.name = rom.header.title;
    image.addressBits = 32;
    const std::uint64_t base = cb::formats::gba::kRomBase;
    image.sections.push_back({"ROM", base, size, 0, size});
    image.entryPoint = base;
    image.functions.push_back({base, "entry", true});
    if (rom.header.entry && *rom.header.entry != base && *rom.header.entry >= base && *rom.header.entry < rom.end()) {
        image.functions.push_back({*rom.header.entry, "start", false});
    }
    return image;
}

const ConsoleFormat Format{"GBA", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
