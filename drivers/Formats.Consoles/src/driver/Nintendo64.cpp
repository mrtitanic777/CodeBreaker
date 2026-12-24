// The Nintendo 64: a cartridge ROM in any of its three byte orders (formats/n64.hpp). The boot code (IPL3) copies the
// program -- up to 1 MB from ROM $1000 -- to the load address the header gives (a KSEG0 address) and jumps there. The
// program is one section at that address. Only a .z64 file holds the program's bytes as the CPU reads them (big-endian);
// in a .v64 or .n64 file they are swapped, so there the section has no file bytes (fileSize 0) rather than a wrong view.
#include "ConsoleImage.hpp"

#include "formats/n64.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // The PI bus configuration word $80371240 opens every ROM, in whichever byte order the file has.
    return size >= cb::formats::n64::kBootSize && cb::formats::n64::order_of(cb::ByteView(bytes, 4)).has_value() ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::n64::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "N64";
    image.machine = "MIPS R4300";
    image.name = rom.header.name;
    image.addressBits = 32;   // the program is linked at 32-bit (sign-extended) KSEG0 addresses
    const std::uint64_t load = rom.load_address();
    const std::uint64_t programSize = rom.program().size();
    if (programSize != 0) {
        const bool asRead = rom.order == cb::formats::n64::ByteOrder::Z64;
        image.sections.push_back({"Program", load, programSize, cb::formats::n64::kBootSize, asRead ? programSize : 0});
    }
    image.entryPoint = load;
    image.functions.push_back({load, "entry", true});
    return image;
}

const ConsoleFormat Format{"N64", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
