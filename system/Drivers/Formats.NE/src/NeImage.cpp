// NeImage: the NE header (offsets relative to it unless said), the segment table, the entry table and the name
// tables. The layout is Microsoft's "Executable-File Header Format" for Windows 3.x.
#include "NeImage.hpp"

#include <algorithm>
#include <cstring>
#include <map>

namespace FormatsNe {
namespace {

constexpr std::uint64_t MzNewHeaderOffset = 0x3C;  // e_lfanew
constexpr std::uint64_t NeHeaderSize = 0x40;

constexpr std::uint64_t EntryTableOffset = 0x04;
constexpr std::uint64_t EntryTableLength = 0x06;
constexpr std::uint64_t InitialCsIp = 0x14;
constexpr std::uint64_t SegmentCount = 0x1C;
constexpr std::uint64_t NonResidentNamesSize = 0x20;
constexpr std::uint64_t SegmentTableOffset = 0x22;
constexpr std::uint64_t ResidentNamesOffset = 0x26;
constexpr std::uint64_t ModuleReferencesOffset = 0x28;
constexpr std::uint64_t NonResidentNamesFileOffset = 0x2C;  // from the start of the file
constexpr std::uint64_t AlignmentShift = 0x32;

constexpr std::uint8_t BundleUnused = 0x00;
constexpr std::uint8_t BundleMoveable = 0xFF;
constexpr std::uint8_t BundleConstant = 0xFE;

}  // namespace

std::uint64_t NeImage::FindHeader(const ByteReader& file) {
    if (file.Has(0, 2) && std::memcmp(file.bytes, "MZ", 2) == 0 && file.Has(MzNewHeaderOffset, 4)) {
        std::uint64_t header = file.U32(MzNewHeaderOffset);
        if (header != 0 && file.Has(header, NeHeaderSize) && std::memcmp(file.bytes + header, "NE", 2) == 0) {
            return header;
        }
    }
    return 0;
}

NeImage::NeImage(const std::uint8_t* bytes, std::size_t size) : file_{bytes, size} {
    std::uint64_t header = FindHeader(file_);
    if (header == 0) {
        throw ImageFormatError("no NE header");
    }
    ReadSegments(header);
    ReadEntryTable(header);
    NameExports(header);
    std::uint32_t csIp = file_.U32(header + InitialCsIp);
    std::uint16_t cs = static_cast<std::uint16_t>(csIp >> 16);
    if (cs != 0 && cs <= segments_.size()) {
        entryPoint_ = (std::uint64_t{cs} << 16) | (csIp & 0xFFFF);
        auto found = std::find_if(functions_.begin(), functions_.end(),
                                  [&](const NeFunction& function) { return function.address == entryPoint_; });
        if (found == functions_.end()) {
            functions_.push_back({entryPoint_, 0, true, ""});
        } else {
            found->isEntryPoint = true;
        }
    }
    std::sort(functions_.begin(), functions_.end(),
              [](const NeFunction& a, const NeFunction& b) { return a.address < b.address; });
}

void NeImage::ReadSegments(std::uint64_t header) {
    std::uint16_t count = file_.U16(header + SegmentCount);
    std::uint64_t table = header + file_.U16(header + SegmentTableOffset);
    std::uint16_t shift = file_.U16(header + AlignmentShift);
    if (shift == 0) {
        shift = 9;
    }
    if (shift > 24) {
        throw ImageFormatError("alignment shift out of range");
    }
    for (std::uint16_t index = 0; index < count; ++index) {
        std::uint64_t entry = table + 8ull * index;
        NeSegment segment;
        segment.number = static_cast<std::uint16_t>(index + 1);
        segment.fileOffset = std::uint64_t{file_.U16(entry)} << shift;
        std::uint16_t length = file_.U16(entry + 2);
        segment.fileSize = segment.fileOffset == 0 ? 0 : (length == 0 ? 0x10000u : length);
        segment.flags = file_.U16(entry + 4);
        std::uint16_t minimum = file_.U16(entry + 6);
        segment.memorySize = std::max<std::uint32_t>(minimum == 0 ? 0x10000u : minimum, segment.fileSize);
        if (segment.fileOffset != 0 && !file_.Has(segment.fileOffset, segment.fileSize)) {
            throw ImageFormatError("segment past the end of the file");
        }
        segments_.push_back(segment);
    }
}

void NeImage::ReadEntryTable(std::uint64_t header) {
    std::uint64_t offset = header + file_.U16(header + EntryTableOffset);
    std::uint64_t end = offset + file_.U16(header + EntryTableLength);
    std::uint32_t ordinal = 1;
    while (offset < end) {
        std::uint8_t count = file_.U8(offset);
        if (count == 0) {
            break;
        }
        std::uint8_t kind = file_.U8(offset + 1);
        offset += 2;
        if (kind == BundleUnused) {
            ordinal += count;
            continue;
        }
        std::uint64_t entrySize = kind == BundleMoveable ? 6 : 3;
        for (std::uint8_t i = 0; i < count; ++i, ++ordinal, offset += entrySize) {
            std::uint8_t segment = kind == BundleMoveable ? file_.U8(offset + 3) : kind;
            std::uint16_t entryOffset = file_.U16(offset + (kind == BundleMoveable ? 4 : 1));
            if (kind != BundleConstant && segment != 0 && segment <= segments_.size()) {
                functions_.push_back({(std::uint64_t{segment} << 16) | entryOffset, ordinal, false, ""});
            }
        }
    }
}

std::vector<std::pair<std::uint16_t, std::string>> NeImage::ReadNames(std::uint64_t offset, std::uint64_t end) const {
    std::vector<std::pair<std::uint16_t, std::string>> names;
    while (offset < end) {
        std::uint8_t length = file_.U8(offset);
        if (length == 0) {
            break;
        }
        std::string name = file_.Latin1(offset + 1, length);
        names.emplace_back(file_.U16(offset + 1 + length), std::move(name));
        offset += 3ull + length;
    }
    return names;
}

void NeImage::NameExports(std::uint64_t header) {
    // The first name of each table is not an export: the module's name (resident) and its description.
    auto resident = ReadNames(header + file_.U16(header + ResidentNamesOffset),
                              header + file_.U16(header + ModuleReferencesOffset));
    std::uint64_t nonResidentAt = file_.U32(header + NonResidentNamesFileOffset);
    auto nonResident = nonResidentAt == 0
                           ? std::vector<std::pair<std::uint16_t, std::string>>{}
                           : ReadNames(nonResidentAt, nonResidentAt + file_.U16(header + NonResidentNamesSize));
    std::map<std::uint32_t, std::string> byOrdinal;
    for (const auto* names : {&resident, &nonResident}) {
        for (std::size_t i = 1; i < names->size(); ++i) {
            byOrdinal.emplace((*names)[i].first, (*names)[i].second);
        }
    }
    if (!resident.empty()) {
        moduleName_ = resident.front().second;
    }
    for (NeFunction& function : functions_) {
        auto name = byOrdinal.find(function.ordinal);
        if (name != byOrdinal.end()) {
            function.name = name->second;
        }
    }
}

std::size_t NeImage::Read(std::uint64_t address, void* buffer, std::size_t size) const {
    std::uint64_t number = address >> 16;
    std::uint64_t offset = address & 0xFFFF;
    if (number == 0 || number > segments_.size() || (address >> 32) != 0) {
        return 0;
    }
    const NeSegment& segment = segments_[number - 1];
    if (offset >= segment.fileSize) {
        return 0;
    }
    std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(size, segment.fileSize - offset));
    std::memcpy(buffer, file_.bytes + segment.fileOffset + offset, count);
    return count;
}

}  // namespace FormatsNe
