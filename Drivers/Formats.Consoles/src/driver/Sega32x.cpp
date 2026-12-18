// The Sega 32X: a Genesis cartridge with the add-on's SH-2 program in it (formats/sega32x.hpp). The 32X's boot code
// copies that program to the start of SDRAM ($06000000), where both SH-2s run it; the master and slave start addresses
// are the entry points. The whole cartridge is also there as the SH-2s see it, at $02000000 (its 68000 half is a
// Genesis program).
#include "ConsoleImage.hpp"

#include "formats/sega32x.hpp"

#include <algorithm>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // "SEGA" at $100 and the two SH-2 start addresses (at $3E0) in SDRAM or the cartridge window: 100 with "32X" in the
    // system field, 90 without it (homebrew often keeps the Genesis "SEGA SSF" / "SEGA MEGA DRIVE" there) -- still above
    // what Genesis claims, which stands back for either.
    const cb::ByteView head(bytes, std::min<std::size_t>(size, cb::formats::sega32x::kMinSize));
    if (cb::formats::sega32x::is_rom_start(head, false)) {
        return 100;
    }
    return cb::formats::sega32x::is_rom_start(head, true) ? 90 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::sega32x::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "32X";
    image.machine = "SH-2";
    image.name = rom.header.module_name;
    image.addressBits = 32;
    const cb::ByteView program = rom.sh2_program();
    if (!program.empty()) {
        image.sections.push_back({"SDRAM program", cb::formats::sega32x::kSdram, program.size(), rom.header.sh2_offset, program.size()});
    }
    const std::uint64_t window = std::min<std::uint64_t>(rom.data.size(), cb::formats::sega32x::kCartWindowSize);
    image.sections.push_back({"ROM (cartridge window)", cb::formats::sega32x::kCartWindow, window, 0, window,
                              CB_SECTION_DATA | CB_SECTION_READABLE});
    image.entryPoint = rom.header.master_start;
    image.functions.push_back({rom.header.master_start, "master", true});
    if (rom.header.slave_start != rom.header.master_start) {
        image.functions.push_back({rom.header.slave_start, "slave", false});
    }
    return image;
}

const ConsoleFormat Format{"32X", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
