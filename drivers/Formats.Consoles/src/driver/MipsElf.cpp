// A 32-bit little-endian MIPS ELF that is no console's in particular (formats/mips_elf.hpp): the machine is MIPS, the flags
// name neither the PlayStation 2's R5900 nor the PSP's Allegrex (those are PlayStation2.cpp and PlayStationPortable.cpp).
// Sure enough to open it, not to say it is nothing else: 60.
#include "ConsoleImage.hpp"

#include "formats/mips_elf.hpp"

#include <algorithm>
#include <string>

namespace FormatsConsoles {
namespace {

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPfExecute = 1, kPfWrite = 2;

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (size < 40 || !cb::formats::mips_elf::probe_header(cb::ByteView(bytes, size))) {
        return 0;
    }
    const std::uint32_t flags = static_cast<std::uint32_t>(bytes[36]) | static_cast<std::uint32_t>(bytes[37]) << 8 |
                                static_cast<std::uint32_t>(bytes[38]) << 16 | static_cast<std::uint32_t>(bytes[39]) << 24;
    return cb::formats::mips_elf::machine_of(flags) == 0 ? 60 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto elf = cb::formats::mips_elf::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "MIPS-ELF";
    image.machine = "MIPS";
    image.addressBits = 32;
    std::size_t index = 0;
    for (const auto& header : elf.program_headers) {
        if (header.type != kPtLoad) {
            continue;
        }
        const bool code = (header.flags & kPfExecute) != 0;
        const std::uint32_t flags = code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                         : CB_SECTION_DATA | CB_SECTION_READABLE | ((header.flags & kPfWrite) != 0 ? CB_SECTION_WRITABLE : 0u);
        image.sections.push_back({(code ? "text " : "data ") + std::to_string(index++), header.vaddr, header.memsz, header.offset, header.filesz, flags});
    }
    image.entryPoint = elf.entry;
    image.functions.push_back({elf.entry, "entry", true});
    if (elf.shnum != 0) {
        for (const auto& symbol : elf.symbols()) {
            const bool known = std::any_of(image.functions.begin(), image.functions.end(),
                                           [&](const ConsoleFunction& f) { return f.address == symbol.value; });
            if (symbol.type == 2 && symbol.section != 0 && !known) {
                image.functions.push_back({symbol.value, symbol.name, false});
            }
        }
    }
    return image;
}

const ConsoleFormat Format{"MIPS-ELF", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
