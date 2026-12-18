// The PlayStation Vita: homebrew (formats/vita.hpp): the ARM ELF of a Sony type ($FE00 to $FE04: `.velf`) and the
// unencrypted SELF (magic "SCE\0", version 3) that wraps one. Each loadable segment is a section at its virtual address. The
// ELF's e_entry is a segment number and an offset where the module information is, not code: the entry is the module's start
// function the reader reads from it (Thumb bit cleared: the bit is the mode, not the address), the stop function the other.
//
// A plain ELF's segments are file bytes, so each section says where in the file (the program header's p_offset, which the
// reader does not keep: read here for the segments it took, in its order, and checked against the segment it gave). A SELF's
// segments are the reader's inflated copy (zlib-compressed in the file), so its sections have no file bytes (fileSize 0).
#include "ConsoleImage.hpp"

#include "formats/vita.hpp"

#include <cstring>
#include <string>

namespace FormatsConsoles {
namespace {

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPfExecute = 1, kPfWrite = 2;

std::uint64_t Le(const std::uint8_t* at, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = width; i > 0; --i) {
        value = value << 8 | at[i - 1];
    }
    return value;
}

bool IsSelf(const std::uint8_t* bytes, std::size_t size) {
    return size >= 0x60 && std::memcmp(bytes, "SCE\0", 4) == 0 && Le(bytes + 4, 4) == 3;
}

bool IsSonyArmElf(const std::uint8_t* bytes, std::size_t size) {
    if (size < 52 || std::memcmp(bytes, "\x7F" "ELF", 4) != 0 || bytes[4] != 1 || bytes[5] != 1 ||
        Le(bytes + 18, 2) != cb::formats::vita::kMachineArm) {
        return false;
    }
    const std::uint64_t type = Le(bytes + 16, 2);
    return type >= 0xFE00 && type <= 0xFE04;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    return IsSelf(bytes, size) || IsSonyArmElf(bytes, size) ? 100 : 0;
}

struct FileSegment {
    std::uint64_t offset, size, address;
};

// The file offsets of a plain ELF's PT_LOAD segments, in the program header table's order.
std::vector<FileSegment> FileSegments(const std::uint8_t* bytes, std::size_t size) {
    std::vector<FileSegment> out;
    const std::uint64_t phoff = Le(bytes + 28, 4);
    const std::uint64_t entry = Le(bytes + 42, 2), count = Le(bytes + 44, 2);
    if (entry < 32 || phoff + entry * count > size) {
        return out;
    }
    for (std::uint64_t k = 0; k < count; ++k) {
        const std::uint8_t* header = bytes + phoff + k * entry;
        if (Le(header, 4) == kPtLoad) {
            out.push_back({Le(header + 4, 4), Le(header + 16, 4), Le(header + 8, 4)});
        }
    }
    return out;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::vita::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "VITA";
    image.machine = "ARMv7";
    image.name = program.module_name;
    image.addressBits = 32;
    const std::vector<FileSegment> inFile = program.self ? std::vector<FileSegment>() : FileSegments(bytes, size);
    std::size_t index = 0;
    for (const auto& segment : program.segments) {
        const bool code = (segment.flags & kPfExecute) != 0;
        const std::uint32_t flags = code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                         : CB_SECTION_DATA | CB_SECTION_READABLE | ((segment.flags & kPfWrite) != 0 ? CB_SECTION_WRITABLE : 0u);
        std::uint64_t fileOffset = 0, fileSize = 0;
        if (index < inFile.size() && inFile[index].address == segment.address && inFile[index].size == segment.size) {
            fileOffset = inFile[index].offset;
            fileSize = inFile[index].size;
        }
        image.sections.push_back({(code ? "text " : "data ") + std::to_string(index), segment.address, segment.memory_size, fileOffset, fileSize, flags});
        ++index;
    }
    // (the module's start is the first of the reader's entries when it has both: its names are the module information's fields)
    for (std::size_t k = 0; k < program.entries.size(); ++k) {
        const std::uint64_t address = program.entries[k] & ~1u;
        const char* name = program.entries.size() == 2 ? (k == 0 ? "module_start" : "module_stop") : "";
        image.functions.push_back({address, name, k == 0});
    }
    image.entryPoint = image.functions.empty() ? 0 : image.functions.front().address;
    return image;
}

const ConsoleFormat Format{"VITA", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
