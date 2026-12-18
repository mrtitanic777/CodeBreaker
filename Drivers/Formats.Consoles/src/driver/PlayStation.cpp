// The PlayStation: a PS-X EXE (formats/psx.hpp). The program is the bytes after the 2048-byte header, which the BIOS copies
// to the header's t_addr (as the program writes it: KSEG0, $80010000 and up) and starts at pc0; the bss the header names is
// zeroed RAM there. A disc image (which boots a program from its ISO volume) is not a program file and is not read here.
#include "ConsoleImage.hpp"

#include "formats/psx.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    const std::string_view magic = cb::formats::psx::kMagic;
    return size >= cb::formats::psx::kHeaderSize && std::memcmp(bytes, magic.data(), magic.size()) == 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto exe = cb::formats::psx::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "PSX-EXE";
    image.machine = "R3000A";
    image.addressBits = 32;
    const std::uint64_t textSize = exe.text().size();
    image.sections.push_back({"text", exe.header.t_addr, textSize, cb::formats::psx::kHeaderSize, textSize,
                              CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE});
    if (exe.header.bss_size != 0) {
        image.sections.push_back({"bss", exe.header.bss_addr, exe.header.bss_size, 0, 0,
                                  CB_SECTION_DATA | CB_SECTION_READABLE | CB_SECTION_WRITABLE});
    }
    image.entryPoint = exe.header.pc0;
    image.functions.push_back({exe.header.pc0, "start", true});
    return image;
}

const ConsoleFormat Format{"PSX-EXE", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
