// The PlayStation 4 (and what shares its instruction set and libraries, the PS5's payloads; the file does not say which, so
// both are "PS4"): an x86-64 ELF a homebrew toolchain links, or the fake SELF OpenOrbis wraps one in (formats/orbis.hpp). A
// plain ELF is a PlayStation one only when it names the system's libraries (libkernel, libSce*, *.sprx), as the reader tests:
// a Linux x86-64 ELF is not. Each loaded segment is a section at its virtual address; the entry is the ELF's, then the
// functions its symbol tables define.
//
// A plain ELF's segments are file bytes at their program headers' offsets. A fake SELF's reader gives the ELF rebuilt from it,
// whose offsets are not the SELF's, so its sections have no file bytes (fileSize 0) rather than offsets that would be wrong.
// A retail or PS5 SELF and a package are refused by the reader (encrypted).
#include "ConsoleImage.hpp"

#include "formats/orbis.hpp"

#include <algorithm>
#include <string>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    const cb::ByteView file(bytes, size);
    switch (cb::formats::orbis::kind_of(file.first(std::min<std::size_t>(size, 64)))) {
        case cb::formats::orbis::Kind::Fself:
            return 100;
        case cb::formats::orbis::Kind::Elf:
            try {
                return cb::formats::orbis::is_playstation(cb::formats::orbis::parse(file)) ? 100 : 0;
            } catch (const std::exception&) {
                return 0;
            }
        default:
            return 0;   // retail and PS5 SELFs and packages: encrypted, not handled
    }
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::orbis::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "PS4";
    image.machine = "x86-64";
    image.addressBits = 64;
    std::size_t index = 0;
    for (const auto& segment : program.segments) {
        if (!segment.loaded()) {
            continue;
        }
        const bool code = segment.code();
        const std::uint32_t flags = code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                         : CB_SECTION_DATA | CB_SECTION_READABLE | ((segment.flags & 2) != 0 ? CB_SECTION_WRITABLE : 0u);
        const bool inFile = !program.self;
        image.sections.push_back({(code ? "text " : "data ") + std::to_string(index++), segment.address, segment.memory_size,
                                  inFile ? segment.offset : 0, inFile ? segment.file_size : 0, flags});
    }
    image.entryPoint = program.entry;
    image.functions.push_back({program.entry, "entry", true});
    for (const auto& function : program.functions) {
        const bool known = std::any_of(image.functions.begin(), image.functions.end(),
                                       [&](const ConsoleFunction& f) { return f.address == function.value; });
        if (function.defined() && !known) {
            image.functions.push_back({function.value, function.name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"PS4", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
