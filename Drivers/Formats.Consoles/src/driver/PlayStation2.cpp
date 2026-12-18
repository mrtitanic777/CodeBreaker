// The PlayStation 2: an Emotion Engine ELF (formats/ps2.hpp): a 32-bit little-endian MIPS ELF whose flags say R5900. Each
// loadable segment is a section at its virtual address ($00100000 up), the ELF's entry point is the entry, and the
// function symbols a non-stripped file keeps are its functions. A disc image (SYSTEM.CNF's BOOT2 program) is not read here.
#include "ConsoleImage.hpp"

#include "formats/ps2.hpp"

#include <algorithm>
#include <string>

namespace FormatsConsoles {
namespace {

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPfExecute = 1, kPfWrite = 2;

std::uint32_t Flags(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[36]) | static_cast<std::uint32_t>(bytes[37]) << 8 |
           static_cast<std::uint32_t>(bytes[38]) << 16 | static_cast<std::uint32_t>(bytes[39]) << 24;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (size < 40 || !cb::formats::mips_elf::probe_header(cb::ByteView(bytes, size))) {
        return 0;
    }
    return cb::formats::mips_elf::machine_of(Flags(bytes)) == cb::formats::mips_elf::kMach5900 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::ps2::parse_elf(cb::ByteView(bytes, size));
    const auto& elf = program.elf;
    ConsoleImage image;
    image.format = "PS2-ELF";
    image.machine = "R5900";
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

const ConsoleFormat Format{"PS2-ELF", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
