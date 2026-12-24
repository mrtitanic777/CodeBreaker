// The Nintendo 3DS: homebrew, a .3dsx executable or the ARM ELF it is linked from (formats/n3ds.hpp). The loader puts
// the image at $00100000: code, read-only data and data (with its bss) follow each other, each rounded up to a page.
// The section bytes are the file's as stored: a 3DSX's absolute pointers are offsets the loader relocates by adding the
// base, so they read here as the image-relative values. An encrypted .cia or .3ds is refused by the reader.
#include "ConsoleImage.hpp"

#include "formats/n3ds.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (size >= 32 && bytes[0] == '3' && bytes[1] == 'D' && bytes[2] == 'S' && bytes[3] == 'X') {
        return 100;
    }
    // An ARM ELF is the 3DS's only when its first loadable segment is at the base devkitARM links the homebrew for: not
    // a signature, so a weaker answer (another ARM ELF may claim the same bytes).
    if (size < 4 || bytes[0] != 0x7F || bytes[1] != 'E' || bytes[2] != 'L' || bytes[3] != 'F') {
        return 0;
    }
    try {
        const auto program = cb::formats::n3ds::parse(cb::ByteView(bytes, size));
        return program.kind == cb::formats::n3ds::Kind::Elf && !program.segments.empty() &&
                       program.segments.front().address == cb::formats::n3ds::kBase
                   ? 60
                   : 0;
    } catch (...) {
        return 0;
    }
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::n3ds::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "3DS";
    image.machine = "ARM11";
    image.addressBits = 32;
    for (const auto& segment : program.segments) {
        const std::uint32_t flags = segment.code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                    : segment.name == "rodata" ? CB_SECTION_DATA | CB_SECTION_READABLE
                                                               : CB_SECTION_DATA | CB_SECTION_READABLE | CB_SECTION_WRITABLE;
        image.sections.push_back({segment.name, segment.address, segment.memory_size, segment.file_offset, segment.file_size, flags});
    }
    const std::uint64_t entry = program.address_of(program.entry).value_or(cb::formats::n3ds::kBase);
    image.entryPoint = entry;
    image.functions.push_back({entry, "entry", true});
    for (const auto& [offset, name] : program.names) {   // an ELF's function symbols
        const auto address = program.address_of(offset);
        if (address && *address != entry) {
            image.functions.push_back({*address, name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"3DS", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
