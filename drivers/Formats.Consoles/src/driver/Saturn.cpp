// The Sega Saturn: a disc image (formats/saturn.hpp): IP.BIN, the boot sectors the BIOS loads to $06002000 of the
// high work RAM, and the first program the disc names, loaded at the address IP.BIN's header gives. Both SH-2s share
// one program; the entry is IP.BIN's initial program ($E80), the four area-code entries ($E00 on) and the first
// program's start are the other entry points. The first program is found through the disc's ISO 9660 volume, so its
// section has no file bytes pointed at; IP.BIN is the system area's first sectors (one section per sector in a raw
// 2352-byte image).
#include "ConsoleImage.hpp"

#include "formats/saturn.hpp"

#include <algorithm>
#include <cstring>
#include <string>

namespace FormatsConsoles {
namespace {

// A raw (2352-byte) sector's 12-byte sync and 4-byte header before its user data (mode 1; a mode-2 sector has 8 more).
constexpr std::size_t kRawHeader = 16;

constexpr char kHardwareId[] = "SEGA SEGASATURN ";

bool HasId(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 16 && std::memcmp(bytes + at, kHardwareId, 16) == 0;
}

// Sections for `length` bytes of the system area from `from`, at `address`; the user data of sector n is at
// n * stride + skip in the file (a cooked image holds a range whole, a raw one in a piece per sector).
void AddSystemRange(ConsoleImage& image, const std::string& name, std::uint64_t address, std::uint64_t from,
                    std::uint64_t length, std::size_t stride, std::size_t skip) {
    const std::uint64_t sector = cb::formats::saturn::kSector;
    if (stride == sector) {
        image.sections.push_back({name, address, length, from, length});
        return;
    }
    for (std::uint64_t at = from; at < from + length;) {
        const std::uint64_t number = at / sector;
        const std::uint64_t piece = std::min(from + length - at, (number + 1) * sector - at);
        image.sections.push_back({name + " " + std::to_string(number), address + (at - from), piece,
                                  number * stride + skip + at % sector, piece});
        at += piece;
    }
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // "SEGA SEGASATURN " at the start of the first sector: cooked, or raw (mode 1 or mode 2).
    return cb::formats::saturn::is_disc_start(cb::ByteView(bytes, std::min<std::size_t>(size, 64))) ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace saturn = cb::formats::saturn;
    const auto disc = saturn::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "SATURN";
    image.machine = "SH-2";
    image.name = disc.header.title;
    image.addressBits = 32;
    // (The reader's sector_size is the user data's, 2048 either way: where it lies in the file is told by the ID.)
    const bool cooked = HasId(bytes, size, 0);
    const std::size_t stride = cooked ? saturn::kSector : saturn::kRawSector;
    const std::size_t skip = cooked ? 0 : HasId(bytes, size, kRawHeader) ? kRawHeader : kRawHeader + 8;
    const std::uint32_t ipLength = disc.ip_length();
    AddSystemRange(image, "IP.BIN", saturn::kIpBase, 0, ipLength, stride, skip);
    if (!disc.first_read.empty()) {
        image.sections.push_back({"FIRST PROGRAM", disc.load_address(), disc.first_read.size(), 0, 0});
    }
    // IP.BIN's initial program, reached through the area-code entries that each begin with a `bra` to the next.
    const std::uint32_t initial = saturn::kIpBase + saturn::kInitAt;
    image.entryPoint = saturn::kInitAt + 2 <= ipLength ? initial : saturn::kIpBase;
    image.functions.push_back({image.entryPoint, "ip_init", true});
    static const char* const kAreas[4] = {"area_japan", "area_taiwan", "area_usa", "area_europe"};
    for (std::uint32_t i = 0; i < 4; ++i) {
        const std::uint32_t at = saturn::kAreaEntries + 0x20 * i;
        if (at + 2 <= ipLength) {
            image.functions.push_back({saturn::kIpBase + at, kAreas[i], false});
        }
    }
    if (!disc.first_read.empty()) {
        image.functions.push_back({disc.load_address(), "first_program", false});
    }
    return image;
}

const ConsoleFormat Format{"SATURN", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
