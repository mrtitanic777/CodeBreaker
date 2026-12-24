// The Sega Dreamcast: a disc image, .iso or raw .bin (formats/dreamcast.hpp). IP.BIN, the boot track's 32 KB system
// area, is loaded by the BIOS at $0C008000 (main RAM, physical addresses: the program uses them cached at +$80000000)
// and entered at $300; it loads 1ST_READ.BIN to $0C010000, a SH-4 program. The first program is found through the
// disc's ISO 9660 volume (and descrambled when it is a CD-R's), so its section has no file bytes pointed at. IP.BIN is
// the system area's first sectors (one section per sector in a raw 2352-byte image). A .gdi sheet or a .cdi image
// holds the boot track elsewhere than at the start of the file, and is not claimed here.
#include "ConsoleImage.hpp"

#include "formats/dreamcast.hpp"

#include <algorithm>
#include <cstring>
#include <string>

namespace FormatsConsoles {
namespace {

// A raw (2352-byte) sector's 12-byte sync and 4-byte header before its user data (mode 1; a mode-2 sector has 8 more).
constexpr std::size_t kRawHeader = 16;

constexpr char kHardwareId[] = "SEGA SEGAKATANA ";

bool HasId(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 16 && std::memcmp(bytes + at, kHardwareId, 16) == 0;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // "SEGA SEGAKATANA " at the start of the first sector: cooked, or raw (mode 1 or mode 2).
    return cb::formats::dreamcast::is_disc_start(cb::ByteView(bytes, std::min<std::size_t>(size, 64))) ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace dreamcast = cb::formats::dreamcast;
    const auto disc = dreamcast::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "DREAMCAST";
    image.machine = "SH-4";
    image.name = disc.header.title;
    image.addressBits = 32;
    const bool cooked = HasId(bytes, size, 0);
    const std::uint64_t sector = dreamcast::kSector;
    const std::uint64_t stride = cooked ? dreamcast::kSector : dreamcast::kRawSector;
    const std::uint64_t skip = cooked ? 0 : HasId(bytes, size, kRawHeader) ? kRawHeader : kRawHeader + 8;
    const std::uint64_t length = disc.ip_length();
    if (cooked) {
        image.sections.push_back({"IP.BIN", dreamcast::kIpBase, length, 0, length});
    } else {
        for (std::uint64_t at = 0; at < length;) {
            const std::uint64_t number = at / sector;
            const std::uint64_t piece = std::min(length - at, (number + 1) * sector - at);
            image.sections.push_back({"IP.BIN " + std::to_string(number), dreamcast::kIpBase + at, piece,
                                      number * stride + skip + at % sector, piece});
            at += piece;
        }
    }
    if (!disc.program.empty()) {
        image.sections.push_back({"1ST_READ.BIN", dreamcast::kFirstReadBase, disc.program.size(), 0, 0});
    }
    image.entryPoint = dreamcast::kIpBase + dreamcast::kIpEntry;
    image.functions.push_back({image.entryPoint, "ip_entry", true});
    if (!disc.program.empty()) {
        image.functions.push_back({dreamcast::kFirstReadBase, "first_read", false});
    }
    return image;
}

const ConsoleFormat Format{"DREAMCAST", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
