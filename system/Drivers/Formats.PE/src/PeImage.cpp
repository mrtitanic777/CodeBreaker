// PeImage: the COFF header, the optional header (PE32 or PE32+), the section table and the export directory, as
// Microsoft's "PE Format" specification lays them out.
#include "PeImage.hpp"

#include <algorithm>
#include <cstring>

namespace FormatsPe {
namespace {

constexpr std::uint64_t MzNewHeaderOffset = 0x3C;  // e_lfanew
constexpr std::uint64_t CoffHeaderSize = 20;
constexpr std::uint64_t SectionHeaderSize = 40;
constexpr std::uint16_t Pe32Magic = 0x10B;
constexpr std::uint16_t Pe32PlusMagic = 0x20B;
constexpr std::uint32_t MaximumSections = 96;
constexpr std::uint32_t MaximumExports = 0x10000;

// The optional header's fields, from its start: the entry point, the image base, the directory count, the
// directories.
struct OptionalLayout {
    std::uint64_t imageBase;
    std::uint64_t directoryCount;
    std::uint64_t directories;
};
constexpr OptionalLayout Pe32Layout{28, 92, 96};
constexpr OptionalLayout Pe32PlusLayout{24, 108, 112};
constexpr std::uint64_t EntryPointField = 16;

}  // namespace

std::uint64_t PeImage::FindHeader(const PeFile& file) {
    if (!file.Contains(0, 0x40) || std::memcmp(file.bytes, "MZ", 2) != 0) {
        return 0;
    }
    std::uint64_t header = file.Field<4>(MzNewHeaderOffset);
    if (!file.Contains(header, 4 + CoffHeaderSize + 2) || std::memcmp(file.bytes + header, "PE\0\0", 4) != 0) {
        return 0;
    }
    std::uint64_t magic = file.Field<2>(header + 4 + CoffHeaderSize);
    return magic == Pe32Magic || magic == Pe32PlusMagic ? header : 0;
}

PeImage::PeImage(const std::uint8_t* bytes, std::size_t size) : file_{bytes, size} {
    std::uint64_t header = FindHeader(file_);
    if (header == 0) {
        throw PeFormatError("no PE header");
    }
    std::uint64_t coff = header + 4;
    machine_ = static_cast<std::uint16_t>(file_.Field<2>(coff));
    auto sectionCount = static_cast<std::uint16_t>(file_.Field<2>(coff + 2));
    std::uint64_t optionalSize = file_.Field<2>(coff + 16);
    std::uint64_t optional = coff + CoffHeaderSize;
    is64Bit_ = file_.Field<2>(optional) == Pe32PlusMagic;
    const OptionalLayout& layout = is64Bit_ ? Pe32PlusLayout : Pe32Layout;
    imageBase_ = is64Bit_ ? file_.Field<8>(optional + layout.imageBase) : file_.Field<4>(optional + layout.imageBase);
    ReadSections(optional + optionalSize, sectionCount);

    std::uint64_t entryRva = file_.Field<4>(optional + EntryPointField);
    if (layout.directoryCount + 4 <= optionalSize && file_.Field<4>(optional + layout.directoryCount) > 0) {
        ReadExports(static_cast<std::uint32_t>(file_.Field<4>(optional + layout.directories)),
                    static_cast<std::uint32_t>(file_.Field<4>(optional + layout.directories + 4)));
    }
    if (entryRva != 0) {
        entryPoint_ = imageBase_ + entryRva;
        auto found = std::find_if(functions_.begin(), functions_.end(),
                                  [&](const PeFunction& function) { return function.address == entryPoint_; });
        if (found == functions_.end()) {
            functions_.push_back({entryPoint_, 0, true, ""});
        } else {
            found->isEntryPoint = true;
        }
    }
    std::stable_sort(functions_.begin(), functions_.end(),
                     [](const PeFunction& a, const PeFunction& b) { return a.address < b.address; });
}

void PeImage::ReadSections(std::uint64_t table, std::uint16_t count) {
    if (count > MaximumSections) {
        throw PeFormatError("too many sections");
    }
    for (std::uint16_t index = 0; index < count; ++index) {
        std::uint64_t entry = table + SectionHeaderSize * index;
        PeSection section;
        section.name = file_.Text(entry, 8);
        section.virtualSize = static_cast<std::uint32_t>(file_.Field<4>(entry + 8));
        section.virtualAddress = static_cast<std::uint32_t>(file_.Field<4>(entry + 12));
        section.fileSize = static_cast<std::uint32_t>(file_.Field<4>(entry + 16));
        section.fileOffset = static_cast<std::uint32_t>(file_.Field<4>(entry + 20));
        section.characteristics = static_cast<std::uint32_t>(file_.Field<4>(entry + 36));
        if (section.fileSize != 0 && !file_.Contains(section.fileOffset, section.fileSize)) {
            // A linker may round the last section's size up past the end of the file: keep what is there.
            section.fileSize = section.fileOffset < file_.size
                                   ? static_cast<std::uint32_t>(file_.size - section.fileOffset)
                                   : 0;
        }
        sections_.push_back(section);
    }
}

void PeImage::ReadExports(std::uint32_t directory, std::uint32_t directorySize) {
    std::uint64_t at = directory == 0 ? 0 : FileOffsetOf(directory);
    if (at == 0) {
        return;
    }
    std::uint64_t nameAt = FileOffsetOf(file_.Field<4>(at + 12));
    if (nameAt != 0) {
        moduleName_ = file_.Text(nameAt, 255);
    }
    auto base = static_cast<std::uint32_t>(file_.Field<4>(at + 16));
    std::uint64_t functionCount = file_.Field<4>(at + 20);
    std::uint64_t nameCount = file_.Field<4>(at + 24);
    if (functionCount > MaximumExports || nameCount > MaximumExports) {
        throw PeFormatError("export directory too large");
    }
    std::uint64_t addresses = FileOffsetOf(file_.Field<4>(at + 28));
    std::uint64_t names = FileOffsetOf(file_.Field<4>(at + 32));
    std::uint64_t ordinals = FileOffsetOf(file_.Field<4>(at + 36));
    std::vector<std::string> nameOf(functionCount);
    for (std::uint64_t i = 0; names != 0 && ordinals != 0 && i < nameCount; ++i) {
        std::uint64_t index = file_.Field<2>(ordinals + 2 * i);
        std::uint64_t text = FileOffsetOf(file_.Field<4>(names + 4 * i));
        if (index < functionCount && text != 0) {
            nameOf[index] = file_.Text(text, 255);
        }
    }
    for (std::uint64_t index = 0; addresses != 0 && index < functionCount; ++index) {
        std::uint64_t rva = file_.Field<4>(addresses + 4 * index);
        bool isForwarder = rva >= directory && rva < std::uint64_t{directory} + directorySize;
        if (rva != 0 && !isForwarder) {
            functions_.push_back({imageBase_ + rva, base + static_cast<std::uint32_t>(index), false, nameOf[index]});
        }
    }
}

std::uint64_t PeImage::FileOffsetOf(std::uint64_t rva) const {
    for (const PeSection& section : sections_) {
        if (rva >= section.virtualAddress && rva - section.virtualAddress < section.fileSize) {
            return section.fileOffset + (rva - section.virtualAddress);
        }
    }
    return 0;
}

std::size_t PeImage::Read(std::uint64_t address, void* buffer, std::size_t size) const {
    if (address < imageBase_) {
        return 0;
    }
    std::uint64_t rva = address - imageBase_;
    for (const PeSection& section : sections_) {
        if (rva >= section.virtualAddress && rva - section.virtualAddress < section.fileSize) {
            std::uint64_t offset = rva - section.virtualAddress;
            auto count = static_cast<std::size_t>(std::min<std::uint64_t>(size, section.fileSize - offset));
            std::memcpy(buffer, file_.bytes + section.fileOffset + offset, count);
            return count;
        }
    }
    return 0;
}

}  // namespace FormatsPe
