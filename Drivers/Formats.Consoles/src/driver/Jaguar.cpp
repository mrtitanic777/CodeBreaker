// The Atari Jaguar: a cartridge image or a COFF executable (formats/jaguar.hpp). The 68000 (the GPU and DSP code
// is data here) has a 24-bit address space. A cartridge is the ROM as it sits at $800000; the start address in its
// header at $404 is the entry. A COFF executable's sections load at their own addresses (typically $4000 in DRAM),
// the a.out header's entry is the entry, and the section holding it (or named .text) is code, the others data.
//
// Neither has a signature that names the console: a COFF is told by the 68000's magic ($0150) and a section count,
// a cartridge by a start address in its ROM (even, past the header), both with the lower confidence of 60.
#include "ConsoleImage.hpp"

#include "formats/jaguar.hpp"

#include <algorithm>

namespace FormatsConsoles {
namespace {

std::uint32_t Be16(const std::uint8_t* at) {
    return static_cast<std::uint32_t>(at[0]) << 8 | at[1];
}

std::uint32_t Be32(const std::uint8_t* at) {
    return Be16(at) << 16 | Be16(at + 2);
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    namespace jaguar = cb::formats::jaguar;
    // A COFF of the 68000 (big-endian magic $0150) with 1 to 32 sections.
    if (size >= 20 && Be16(bytes) == 0x0150 && Be16(bytes + 2) != 0 && Be16(bytes + 2) <= 32) {
        return 60;
    }
    // A cartridge: the start address after the header at $400 lies in the ROM and is even.
    if (size >= jaguar::kHeaderAt + 8 && size <= jaguar::kRomMax) {
        const std::uint32_t start = Be32(bytes + jaguar::kHeaderAt + 4);
        if (start % 2 == 0 && start >= jaguar::kRomBase + jaguar::kHeaderAt + 8 && start < jaguar::kRomBase + size) {
            return 60;
        }
    }
    return 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace jaguar = cb::formats::jaguar;
    const auto program = jaguar::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "JAGUAR";
    image.machine = "68000";
    image.addressBits = 24;
    for (const jaguar::Segment& segment : program.segments) {
        const bool holdsEntry = program.entry >= segment.address && program.entry - segment.address < segment.size;
        const bool code = program.kind == jaguar::Kind::Cartridge || holdsEntry || segment.name == ".text";
        const std::uint32_t flags = code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                         : CB_SECTION_DATA | CB_SECTION_READABLE | CB_SECTION_WRITABLE;
        image.sections.push_back({segment.name, segment.address, segment.size, segment.offset, segment.size, flags});
    }
    image.entryPoint = program.entry;
    image.functions.push_back({program.entry, "start", true});
    return image;
}

const ConsoleFormat Format{"JAGUAR", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
