// The Game Boy and Game Boy Color: a cartridge image (formats/gb.hpp). Bank 0 at $0000, bank 1 at $4000 (the bank
// the CPU sees at power-on); the entry at $0100, then the interrupt vectors that hold code.
#include "ConsoleImage.hpp"

#include "formats/gb.hpp"

#include <algorithm>
#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // Nintendo's logo at $0104 is what the boot ROM checks: nothing else has it.
    const auto& logo = cb::formats::gb::kLogo;
    return size >= cb::formats::gb::kHeaderEnd && std::memcmp(bytes + 0x104, logo.data(), logo.size()) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::gb::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = rom.color == cb::formats::gb::ColorSupport::None ? "GB" : "GBC";
    image.machine = "SM83";
    image.name = rom.title;
    const std::uint64_t bank = cb::formats::gb::kBank;
    image.sections.push_back({"ROM0", 0x0000, bank, 0, std::min<std::uint64_t>(size, bank)});
    if (size > bank) {
        image.sections.push_back({"ROMX (bank 1)", bank, bank, bank, std::min<std::uint64_t>(size - bank, bank)});
    }
    image.entryPoint = 0x100;
    image.functions.push_back({0x100, "entry", true});
    for (const auto& vector : cb::formats::gb::kInterruptVectors) {
        const std::uint8_t first = bytes[vector.address];
        if (first != 0xFF && first != 0xD9 && first != 0x00) {   // unused: $FF, a lone RETI, or nothing
            image.functions.push_back({vector.address, std::string(vector.name), false});
        }
    }
    return image;
}

const ConsoleFormat Format{"GB", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
