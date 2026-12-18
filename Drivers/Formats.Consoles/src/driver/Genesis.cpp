// The Sega Genesis / Mega Drive: a cartridge image (formats/genesis.hpp). The ROM sits at $000000 (up to 4 MB, no bank
// switching below that); the 68000's reset vector is the entry, the exception and interrupt vectors that point into the
// ROM are the other entry points. An .smd dump is de-interleaved by the reader, so its section has no bytes in the file.
#include "ConsoleImage.hpp"

#include "formats/genesis.hpp"
#include "formats/sega32x.hpp"
#include "formats/segacd.hpp"

#include <algorithm>
#include <cstring>

namespace FormatsConsoles {
namespace {

bool HasSega(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 4 && std::memcmp(bytes + at, "SEGA", 4) == 0;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    const cb::ByteView head(bytes, std::min<std::size_t>(size, 0x400));
    // A Sega CD disc carries the same header at $100 after its own ID, and a 32X cartridge is a Genesis ROM with the
    // add-on's header: each is its own console's.
    if (cb::formats::segacd::is_disc_start(head) || cb::formats::sega32x::is_rom_start(head, true)) {
        return 0;
    }
    if (size < cb::formats::genesis::kMinSize) {
        return 0;
    }
    if (HasSega(bytes, size, cb::formats::genesis::kHeaderAt)) {
        return 100;
    }
    if (HasSega(bytes, size, cb::formats::genesis::kHeaderAt + 1)) {   // a dump with a stray byte first
        return 60;
    }
    // An .smd dump: a copier's 512-byte header, then 16 KB blocks; its bytes 8 and 9 are $AA $BB.
    if (size % 0x4000 == 512 && bytes[8] == 0xAA && bytes[9] == 0xBB) {
        return 60;
    }
    return 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::genesis::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "GENESIS";
    image.machine = "68000";
    image.name = !rom.header.overseas_name.empty() ? rom.header.overseas_name : rom.header.domestic_name;
    image.addressBits = 24;
    const std::uint64_t length = std::min<std::uint64_t>(rom.data.size(), cb::formats::genesis::kRomWindow);
    // The file holds the ROM as is, except an .smd dump (a header and interleaved blocks): the reader's image is then
    // not in the file.
    image.sections.push_back({"ROM", 0, length, 0, rom.smd ? 0 : length});
    image.entryPoint = rom.reset;
    image.functions.push_back({rom.reset, "reset", true});
    for (const auto& vector : rom.vectors) {
        image.functions.push_back({vector.address, vector.name, false});
    }
    return image;
}

const ConsoleFormat Format{"GENESIS", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
