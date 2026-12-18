// The Nintendo DS: a cartridge ROM (formats/nds.hpp). It holds a program for each of the two processors, each loaded at
// the RAM address its header names: the ARM9's (the main processor, the first entry point) and the ARM7's. One section
// each, straight from the file; one whose range the file does not hold is left out. Overlays are loaded on demand and
// are not sections.
#include "ConsoleImage.hpp"

#include "formats/gba.hpp"
#include "formats/nds.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // The Game Boy Advance's logo at $C0 and its checksum $CF56 at $15C: what the console checks.
    const auto& logo = cb::formats::gba::kLogo;
    if (size < cb::formats::nds::kHeaderSize) {
        return 0;
    }
    const unsigned crc = bytes[0x15C] | bytes[0x15D] << 8;
    return crc == cb::formats::nds::kLogoCrc && std::memcmp(bytes + 0xC0, logo.data(), logo.size()) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::nds::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "NDS";
    image.machine = "ARM9";
    image.name = rom.header.title;
    image.addressBits = 32;
    using Cpu = cb::formats::nds::Cpu;
    const struct {
        Cpu cpu;
        const char* section;
        const char* entry;
    } programs[] = {{Cpu::Arm9, "ARM9", "arm9_entry"}, {Cpu::Arm7, "ARM7", "arm7_entry"}};
    for (const auto& program : programs) {
        const auto& binary = rom.binary(program.cpu);
        if (rom.memory(program.cpu).empty()) {
            continue;
        }
        image.sections.push_back({program.section, binary.ram_address, binary.size, binary.rom_offset, binary.size});
        if (program.cpu == Cpu::Arm9) {
            image.entryPoint = binary.entry;
        }
        image.functions.push_back({binary.entry, program.entry, program.cpu == Cpu::Arm9});
    }
    return image;
}

const ConsoleFormat Format{"NDS", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
