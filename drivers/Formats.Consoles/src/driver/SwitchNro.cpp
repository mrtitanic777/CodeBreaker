// The Nintendo Switch: a homebrew NRO (formats/nro.hpp). The file is its own image, linked at address 0 and relocated by
// the loader: text, read-only data and data sit at their file offsets (each a page multiple), the data section's bss
// follows it in memory with no bytes in the file, and the entry point is the header's first instruction at 0. The
// relocations are not applied, so stored pointers read as the offsets the loader adds the base to. NSO (LZ4-compressed
// segments) and ELF are not handled here; an NSO's sections would have no file bytes to point at.
#include "ConsoleImage.hpp"

#include "formats/nro.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // "NRO0" at $10, after the entry branch, the MOD0 offset and "HOMEBREW".
    return size >= 0x80 && bytes[0x10] == 'N' && bytes[0x11] == 'R' && bytes[0x12] == 'O' && bytes[0x13] == '0' ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::nro::parse(cb::ByteView(bytes, size));
    if (program.kind != cb::formats::nro::Kind::Nro) {
        throw ConsoleFormatError{};
    }
    ConsoleImage image;
    image.format = "NRO";
    image.machine = "ARM64";
    image.addressBits = 64;
    for (const auto& segment : program.segments) {
        const std::uint32_t flags = segment.code     ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                    : segment.writable ? CB_SECTION_DATA | CB_SECTION_READABLE | CB_SECTION_WRITABLE
                                                       : CB_SECTION_DATA | CB_SECTION_READABLE;
        image.sections.push_back({segment.name, segment.address, segment.memory_size, segment.file_offset, segment.size, flags});
    }
    image.entryPoint = program.entry;
    image.functions.push_back({program.entry, "entry", true});
    for (const auto& [address, name] : program.names) {   // the dynamic symbols the NRO defines, those in code
        if (address != program.entry && program.in_code(address)) {
            image.functions.push_back({address, name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"NRO", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
