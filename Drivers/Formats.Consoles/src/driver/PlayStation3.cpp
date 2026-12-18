// The PlayStation 3: homebrew for the Cell's PPU (formats/ps3.hpp): the ELF64 big-endian PowerPC PSL1GHT links, and the
// unencrypted SELF (magic "SCE\0", version 2) that wraps one. Each loadable segment is a section at its virtual address;
// the entry is the code the ELF's entry descriptor names (the reader's entry_code).
//
// A plain ELF's segments are file bytes, so each section says where in the file (the program header's p_offset, which the
// reader does not keep: read here for the segments it took, in its order, and checked against the segment it gave). A SELF's
// segments are the reader's inflated copy (zlib-compressed in the file, or at offsets the reader does not keep), so its
// sections have no file bytes (fileSize 0) rather than offsets that would be wrong.
#include "ConsoleImage.hpp"

#include "formats/ps3.hpp"

#include <cstring>
#include <string>

namespace FormatsConsoles {
namespace {

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPfExecute = 1, kPfWrite = 2;
constexpr std::uint8_t kLv2Abi = 0x66;   // OS ABI of the PS3's ELF files (the reader's default)

std::uint64_t Be(const std::uint8_t* at, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i) {
        value = value << 8 | at[i];
    }
    return value;
}

bool IsSelf(const std::uint8_t* bytes, std::size_t size) {
    return size >= 0x60 && std::memcmp(bytes, "SCE\0", 4) == 0 && Be(bytes + 4, 4) == 2;
}

bool IsPpc64Elf(const std::uint8_t* bytes, std::size_t size) {
    return size >= 64 && std::memcmp(bytes, "\x7F" "ELF", 4) == 0 && bytes[4] == 2 && bytes[5] == 2 &&
           Be(bytes + 18, 2) == cb::formats::ps3::kMachinePpc64;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (IsSelf(bytes, size)) {
        return 100;
    }
    if (!IsPpc64Elf(bytes, size)) {
        return 0;
    }
    return bytes[7] == kLv2Abi ? 100 : 40;   // another ABI could be any PowerPC64 program: opened, not claimed
}

// The file offsets of a plain ELF's PT_LOAD segments, in the program header table's order: {offset, filesz, vaddr}.
struct FileSegment {
    std::uint64_t offset, size, address;
};

std::vector<FileSegment> FileSegments(const std::uint8_t* bytes, std::size_t size) {
    std::vector<FileSegment> out;
    const std::uint64_t phoff = Be(bytes + 32, 8);
    const std::uint64_t entry = Be(bytes + 54, 2), count = Be(bytes + 56, 2);
    if (entry < 56 || phoff + entry * count > size) {
        return out;
    }
    for (std::uint64_t k = 0; k < count; ++k) {
        const std::uint8_t* header = bytes + phoff + k * entry;
        if (Be(header, 4) == kPtLoad) {
            out.push_back({Be(header + 8, 8), Be(header + 32, 8), Be(header + 16, 8)});
        }
    }
    return out;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto program = cb::formats::ps3::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = program.self ? "PS3-SELF" : "PS3-ELF";
    image.machine = "Cell PPU";
    image.addressBits = 64;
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
    image.entryPoint = program.entry_code != 0 ? program.entry_code : program.entry;
    image.functions.push_back({image.entryPoint, "entry", true});
    return image;
}

const ConsoleFormat Format{"PS3", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
