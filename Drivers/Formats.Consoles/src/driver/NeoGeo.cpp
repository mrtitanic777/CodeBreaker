// The Neo Geo (AES / MVS): the P-ROM, the 68000's program (formats/neogeo.hpp), as a plain P-ROM file, one with each
// pair of bytes swapped, or a .neo container (a 4 KB header, then the P-ROM first). The 68000 sees the P-ROM's first
// megabyte at $000000 and, in a window at $200000, one megabyte of the rest (switched by a write to $2FFFF0); the
// window shown at power-on is the second megabyte. The reset vector is the entry; the vectors that point into the
// P-ROM and the four callbacks the header jumps to (user, player_start, demo_end, coin_sound) are the other entry
// points. A word-swapped file is turned round by the reader, so its sections have no file bytes pointed at.
#include "ConsoleImage.hpp"

#include "formats/neogeo.hpp"

#include <algorithm>
#include <cstring>

namespace FormatsConsoles {
namespace {

constexpr std::uint8_t kNeoMagic[4] = {'N', 'E', 'O', 1};

bool HasPlain(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 8 && std::memcmp(bytes + at, "NEO-GEO", 7) == 0;
}

// "NEO-GEO\0" with each pair of bytes reversed.
bool HasSwapped(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 8 && std::memcmp(bytes + at, "EN-OEG", 6) == 0 && bytes[at + 6] == 0 && bytes[at + 7] == 'O';
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    namespace neogeo = cb::formats::neogeo;
    if (HasPlain(bytes, size, neogeo::kHeaderAt) || HasSwapped(bytes, size, neogeo::kHeaderAt)) {
        return 100;
    }
    // A .neo container: its magic, and the P-ROM's header behind its 4 KB header.
    if (size >= neogeo::kNeoHeader && std::memcmp(bytes, kNeoMagic, 4) == 0) {
        const std::size_t at = neogeo::kNeoHeader + neogeo::kHeaderAt;
        return HasPlain(bytes, size, at) || HasSwapped(bytes, size, at) ? 100 : 60;
    }
    return 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace neogeo = cb::formats::neogeo;
    const auto rom = neogeo::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "NEOGEO";
    image.machine = "68000";
    image.name = rom.neo ? rom.neo->name : "";
    image.addressBits = 24;
    // The P-ROM is in the file as is (after the .neo header, in that container), unless its words were swapped.
    const std::uint64_t at = rom.layout == neogeo::Layout::Neo ? neogeo::kNeoHeader : 0;
    const bool inFile = (rom.layout == neogeo::Layout::Plain || rom.layout == neogeo::Layout::Neo) &&
                        !HasSwapped(bytes, size, at + neogeo::kHeaderAt);   // (a .neo container may hold a swapped P-ROM)
    const std::uint64_t window = neogeo::kRomWindow;
    const std::uint64_t first = std::min<std::uint64_t>(rom.data.size(), window);
    image.sections.push_back({"P-ROM", 0, first, at, inFile ? first : 0});
    if (rom.data.size() > window) {
        const std::uint64_t next = std::min<std::uint64_t>(rom.data.size() - window, window);
        image.sections.push_back({"P-ROM (bank at $200000)", neogeo::kBankAt, next, at + window, inFile ? next : 0});
    }
    image.entryPoint = rom.reset;
    image.functions.push_back({rom.reset, "reset", true});
    for (const auto& vector : rom.vectors) {
        image.functions.push_back({vector.address, vector.name, false});
    }
    // Where the header's four JMPs go and the security routine, when they are in the P-ROM.
    const auto inProm = [&](std::uint32_t address) {
        return address >= neogeo::kFirstCode && address < first && address % 2 == 0;
    };
    for (std::size_t i = 0; i < rom.header.callbacks.size(); ++i) {
        if (inProm(rom.header.callbacks[i])) {
            image.functions.push_back({rom.header.callbacks[i], std::string(neogeo::kCallbackNames[i]), false});
        }
    }
    if (inProm(rom.header.security)) {
        image.functions.push_back({rom.header.security, "security", false});
    }
    return image;
}

const ConsoleFormat Format{"NEOGEO", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
