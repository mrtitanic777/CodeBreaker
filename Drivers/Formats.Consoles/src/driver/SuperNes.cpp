// The Super Nintendo: a cartridge image, with or without a copier header (formats/snes.hpp). There is no magic: the
// internal header's checksum pair (complement + checksum = $FFFF) is the signature, so the answer is a 60. LoROM puts
// each 32 KB of the ROM at $8000-$FFFF of its own bank (one section per bank, from bank $00); HiROM puts it contiguous
// from $C00000 (and bank $00's upper half is the same bytes, where the vectors point). The CPU starts in emulation mode
// at the RESET vector in bank $00; the vectors that hold an address into the ROM are the other entry points.
#include "ConsoleImage.hpp"

#include "formats/snes.hpp"

#include <algorithm>
#include <cstdio>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (size < 0x8000) {
        return 0;
    }
    // No magic: the internal header must look like one in every field the reader reads -- the checksum pair, a map
    // mode of the $2x family that agrees with where the header is, a title of printable characters, and a RESET
    // vector into the ROM's half of bank 0 -- since the pair alone also turns up in other files (a WAV of zeros
    // and $FF words held one).
    try {
        const auto rom = cb::formats::snes::parse(cb::ByteView(bytes, size));
        const bool hiRom = rom.mapping == cb::formats::snes::Mapping::HiRom;
        // ($20/$30 LoROM and $21/$31 HiROM must agree with the place; the others -- $23 SA-1, $25 ExHiROM, $2A SPC7110 --
        // are their own maps.)
        const std::uint8_t low = rom.map_mode & 0x0F;
        const bool mapModeAgrees = (rom.map_mode & 0xE0) == 0x20 && (low > 1 || (low == 1) == hiRom);
        const bool titlePrintable = !rom.title.empty() && std::all_of(rom.title.begin(), rom.title.end(), [](char c) {
            return static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7F;
        });
        const bool resetInRom = rom.emulation.reset >= 0x8000;
        return rom.checksum_ok && mapModeAgrees && titlePrintable && resetInRom ? 60 : 0;
    } catch (...) {
        return 0;
    }
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::snes::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "SNES";
    image.machine = "65816";
    image.name = rom.title;
    image.addressBits = 24;
    const std::uint64_t length = rom.data.size();
    const std::uint64_t copier = size - length;   // the copier header is in the file, not in the ROM
    if (rom.mapping == cb::formats::snes::Mapping::LoRom) {
        const std::uint64_t bank = cb::formats::snes::kLoRomBank;
        const std::uint64_t banks = std::min<std::uint64_t>(rom.bank_count(), 0x7E);   // banks $00-$7D
        for (std::uint64_t n = 0; n < banks; ++n) {
            char name[32];
            std::snprintf(name, sizeof name, "ROM bank $%02X", static_cast<unsigned>(n));
            image.sections.push_back({name, rom.address_of(static_cast<std::uint32_t>(n * bank), false), bank, copier + n * bank,
                                      std::min<std::uint64_t>(length - n * bank, bank)});
        }
    } else {
        const std::uint64_t mapped = std::min<std::uint64_t>(length, 0x400000);   // banks $C0-$FF
        image.sections.push_back({"ROM", 0xC00000, mapped, copier, mapped});
        if (length > 0x8000) {
            image.sections.push_back({"ROM (bank $00 mirror)", 0x008000, 0x8000, copier + 0x8000, 0x8000});
        }
    }
    const auto& emulation = rom.emulation;
    const auto& native = rom.native;
    image.entryPoint = emulation.reset;
    image.functions.push_back({emulation.reset, "reset", true});
    const struct {
        std::uint16_t address;
        const char* name;
    } vectors[] = {{native.nmi, "nmi"},          {native.irq, "irq"},          {native.cop, "cop"},
                   {native.brk, "brk"},          {native.abort, "abort"},      {emulation.nmi, "emu_nmi"},
                   {emulation.irq, "emu_irq"},   {emulation.cop, "emu_cop"},   {emulation.abort, "emu_abort"}};
    for (const auto& vector : vectors) {
        const bool known = std::any_of(image.functions.begin(), image.functions.end(),
                                       [&](const ConsoleFunction& function) { return function.address == vector.address; });
        if (!known && vector.address != 0xFFFF && rom.offset(vector.address).has_value()) {   // $FFFF: an unset slot
            image.functions.push_back({vector.address, vector.name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"SNES", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
