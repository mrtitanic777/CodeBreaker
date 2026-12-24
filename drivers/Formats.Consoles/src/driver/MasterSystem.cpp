// The Sega Master System, Game Gear and SG-1000: a cartridge image (formats/sms.hpp). The Z80 sees pages 0-2 of the
// ROM at $0000-$BFFF at power-on (the pages above are switched in by the program through Sega's mapper, so their
// addresses are not known here); the reset vector, RST $38 and the NMI vector ($66) that hold code are the entry
// points. A 512-byte copier header in front of the ROM is not part of it. A cartridge is claimed by its "TMR SEGA"
// header: an SG-1000 / SC-3000 ROM has none, and is told only by its extension.
#include "ConsoleImage.hpp"

#include "formats/sms.hpp"

#include <algorithm>
#include <cstring>

namespace FormatsConsoles {
namespace {

constexpr std::size_t kCopierHeader = 512;
constexpr std::size_t kSlotsSize = 0xC000;                       // pages 0-2; $C000 up is RAM
constexpr std::size_t kHeaderPlaces[] = {0x7FF0, 0x3FF0, 0x1FF0};

bool HasSignature(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    return size >= at + 16 && std::memcmp(bytes + at, "TMR SEGA", 8) == 0;
}

std::size_t CopierHeaderOf(std::size_t size) {
    return size % cb::formats::sms::kPage == kCopierHeader ? kCopierHeader : 0;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    const std::size_t copier = CopierHeaderOf(size);
    for (const std::size_t place : kHeaderPlaces) {
        if (HasSignature(bytes, size, copier + place)) {
            return 100;
        }
    }
    return 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace sms = cb::formats::sms;
    const auto rom = sms::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = rom.system == sms::System::GameGear ? "GG" : rom.system == sms::System::Sg1000 ? "SG1000" : "SMS";
    image.machine = "Z80";
    image.addressBits = 16;
    const std::uint64_t length = std::min(rom.data.size(), kSlotsSize);
    image.sections.push_back({"ROM (pages 0-2)", 0, length, CopierHeaderOf(size), length});
    image.entryPoint = sms::kResetVector;
    image.functions.push_back({sms::kResetVector, "reset", true});
    // An interrupt vector the program does not use is often filled with $FF (RST $38).
    const std::pair<std::uint32_t, const char*> vectors[] = {{sms::kIrqVector, "irq"}, {sms::kNmiVector, "nmi"}};
    for (const auto& [address, name] : vectors) {
        if (address < length && rom.data[address] != 0xFF) {
            image.functions.push_back({address, name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"SMS", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
