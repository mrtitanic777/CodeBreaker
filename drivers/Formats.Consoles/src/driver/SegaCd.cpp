// The Sega CD / Mega-CD: a disc image (formats/segacd.hpp), of which the system area is read. Two 68000 programs
// are on its boot sectors: the main CPU's (the security code and the IP, loaded at $FF0000 of its work RAM) and the
// sub CPU's (the SP, loaded at $6000 of its PRG-RAM, before the main program's range). The entry is the security
// code; the IP's entry and the SP's four jump-table entries are the other entry points. A raw 2352-byte image keeps
// each sector's 2048 bytes apart, so its programs are one section per sector.
#include "ConsoleImage.hpp"

#include "formats/segacd.hpp"

#include <algorithm>
#include <string>

namespace FormatsConsoles {
namespace {

// Sections for `length` bytes of the disc's system area from `from`, at `address`. The user data of sector n is at
// n * stride + skip in the file: a cooked image (stride 2048) holds a range whole, a raw one in a piece per sector.
void AddSystemRange(ConsoleImage& image, const std::string& name, std::uint64_t address, std::uint64_t from,
                    std::uint64_t length, std::size_t stride, std::size_t skip) {
    const std::uint64_t sector = cb::formats::segacd::kSector;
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
    // "SEGADISCSYSTEM" at the start of the first sector, cooked or raw.
    return cb::formats::segacd::is_disc_start(cb::ByteView(bytes, std::min<std::size_t>(size, 64))) ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace segacd = cb::formats::segacd;
    const auto disc = segacd::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "SEGACD";
    image.machine = "68000";
    image.name = !disc.header.overseas_name.empty() ? disc.header.overseas_name
               : !disc.header.domestic_name.empty() ? disc.header.domestic_name : disc.header.volume;
    image.addressBits = 24;
    const std::size_t skip = disc.sector_size == segacd::kRawSector ? segacd::kRawHeader : 0;
    AddSystemRange(image, "MAIN", disc.main_address(disc.main_begin), disc.main_begin, disc.main_end - disc.main_begin,
                   disc.sector_size, skip);
    if (disc.has_sub()) {
        AddSystemRange(image, "SUB", disc.sub_address(disc.sub_begin), disc.sub_begin, disc.sub_end - disc.sub_begin,
                       disc.sector_size, skip);
    }
    image.entryPoint = disc.main_address(disc.main_begin);
    image.functions.push_back({image.entryPoint, "security", true});
    const std::uint32_t ipEntry = disc.header.ip.start + disc.header.ip.entry;
    if (ipEntry >= disc.main_begin && ipEntry < disc.main_end && ipEntry % 2 == 0) {
        image.functions.push_back({disc.main_address(ipEntry), "ip_entry", false});
    }
    const auto entries = disc.sub_entries();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i] != 0) {
            image.functions.push_back({entries[i], std::string(segacd::kSubEntryNames[i]), false});
        }
    }
    return image;
}

const ConsoleFormat Format{"SEGACD", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
