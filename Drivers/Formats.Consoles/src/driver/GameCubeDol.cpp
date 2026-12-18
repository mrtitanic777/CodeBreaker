// The GameCube and the Wii: a DOL executable (formats/dol.hpp). Each used section of the header (up to 7 of code and 11
// of data) is loaded at its address in the console's memory ($80000000 and up; the Wii's second memory at $90000000),
// and the header's entry point, in a code section, is where the program starts; the zero-filled bss area has no bytes
// in the file. A DOL has no magic: a header the reader accepts (every section inside the file and in console memory,
// the entry point in code) is the signature, so the answer is a 60.
#include "ConsoleImage.hpp"

#include "formats/dol.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (size < cb::formats::dol::kHeaderSize || size > (std::size_t{64} << 20)) {
        return 0;
    }
    // The entry point ($E0) is a word-aligned address in the console's memory: the cheap check before the reader.
    const std::uint32_t entry = static_cast<std::uint32_t>(bytes[0xE0]) << 24 | bytes[0xE1] << 16 | bytes[0xE2] << 8 | bytes[0xE3];
    if (entry % 4 != 0 || (entry >> 24 != 0x80 && entry >> 24 != 0x81 && (entry >> 24) < 0x90)) {
        return 0;
    }
    try {
        (void)cb::formats::dol::parse(cb::ByteView(bytes, size));
        return 60;
    } catch (...) {
        return 0;
    }
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto dol = cb::formats::dol::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "DOL";
    image.machine = "PowerPC";
    image.addressBits = 32;
    for (const auto& segment : dol.segments()) {
        const std::uint32_t flags = segment.code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                                 : CB_SECTION_DATA | CB_SECTION_READABLE | CB_SECTION_WRITABLE;
        image.sections.push_back({segment.name, segment.address, segment.memory_size, segment.offset, segment.size, flags});
    }
    if (dol.bss_size != 0) {
        image.sections.push_back({"bss", dol.bss_address, dol.bss_size, 0, 0, CB_SECTION_DATA | CB_SECTION_READABLE | CB_SECTION_WRITABLE});
    }
    image.entryPoint = dol.entry;
    image.functions.push_back({dol.entry, "entry", true});
    return image;
}

const ConsoleFormat Format{"DOL", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
