// NeImage over CodeBreaker's NE reader (cb::formats::ne::Module): the segment table, the entry table and the
// resident and non-resident names, kept as Core asks for them. Core keeps the file's bytes alive until the image
// closes.
#include "NeImage.hpp"

#include "formats/ne.hpp"

#include <algorithm>
#include <cstring>
#include <exception>
#include <map>

namespace FormatsNe {
namespace {

constexpr std::uint64_t MzNewHeaderOffset = 0x3C;  // e_lfanew
constexpr std::uint64_t NeHeaderSize = 0x40;

std::uint32_t U32(const std::uint8_t* bytes, std::uint64_t at) {
    return bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (std::uint32_t{bytes[at + 3]} << 24);
}

// NE relocation source types (the low nibble of a record's first byte).
std::uint32_t RelocationKind(std::uint8_t source) {
    switch (source) {
        case 2: return CB_RELOCATION_SEGMENT;
        case 3: return CB_RELOCATION_FAR_POINTER;
        case 5: return CB_RELOCATION_OFFSET;
        default: return CB_RELOCATION_OTHER;
    }
}

}  // namespace

void NeImage::ReadTables(const cb::formats::ne::Module& module) {
    const auto refs = module.module_refs();
    for (const auto& segment : module.segments()) {
        for (const auto& record : module.relocations(segment)) {
            const std::uint64_t address = (std::uint64_t{segment.index} << 16) | record.offset;
            tables_.relocations.push_back({RelocationKind(record.source), address});
            FormatsWindows::ImportEntry entry;
            entry.address = address;
            std::uint16_t moduleIndex = 0;
            if (const auto* byOrdinal = std::get_if<cb::formats::ne::ImportOrdinalRef>(&record.target)) {
                moduleIndex = byOrdinal->module;
                entry.flags = CB_IMPORT_BY_ORDINAL;
                entry.ordinal = byOrdinal->ordinal;
            } else if (const auto* byName = std::get_if<cb::formats::ne::ImportNameRef>(&record.target)) {
                moduleIndex = byName->module;
                entry.name = module.imported_name(byName->name_offset);
            } else {
                continue;
            }
            entry.module = moduleIndex >= 1 && moduleIndex <= refs.size() ? refs[moduleIndex - 1] : "";
            tables_.imports.push_back(std::move(entry));
        }
    }
    for (const auto& resource : module.resources()) {
        FormatsWindows::ResourceEntry entry;
        entry.typeId = resource.type_number.value_or(0);
        entry.nameId = resource.id_number.value_or(0);
        entry.type = resource.type_number ? "" : resource.type;
        entry.name = resource.id_number ? "" : resource.id;
        entry.fileOffset = resource.file_offset;
        entry.fileSize = resource.length;
        tables_.resources.push_back(std::move(entry));
    }
}

bool NeImage::IsNe(const std::uint8_t* bytes, std::size_t size) {
    if (size < MzNewHeaderOffset + 4 || std::memcmp(bytes, "MZ", 2) != 0) {
        return false;
    }
    const std::uint64_t header = U32(bytes, MzNewHeaderOffset);
    return header != 0 && header + NeHeaderSize <= size && std::memcmp(bytes + header, "NE", 2) == 0;
}

NeImage::NeImage(const std::uint8_t* bytes, std::size_t size) : bytes_(bytes), size_(size) {
    if (!IsNe(bytes, size)) {
        throw ImageFormatError("no NE header");
    }
    try {
        const auto module = cb::formats::ne::Module::open(cb::Bytes(bytes, bytes + size));
        for (const auto& segment : module.segments()) {
            NeSegment found;
            found.number = segment.index;
            found.fileOffset = segment.file_offset;
            found.fileSize = segment.file_offset == 0 ? 0 : segment.length;
            found.flags = segment.flags;
            found.memorySize = std::max<std::uint32_t>(segment.min_alloc, found.fileSize);
            if (found.fileOffset != 0 && (found.fileOffset > size || found.fileSize > size - found.fileOffset)) {
                throw ImageFormatError("segment past the end of the file");
            }
            segments_.push_back(found);
        }
        std::map<std::uint32_t, std::string> names;   // (the first name of each table is the module's, not an export's)
        const auto resident = module.resident_names();
        const auto nonResident = module.nonresident_names();
        for (const auto* table : {&resident, &nonResident}) {
            for (std::size_t i = 1; i < table->size(); ++i) {
                names.emplace((*table)[i].ordinal, (*table)[i].name);
            }
        }
        moduleName_ = resident.empty() ? "" : resident.front().name;
        for (const auto& entry : module.entries()) {
            if (entry.kind == cb::formats::ne::Entry::Kind::Unused || entry.segment == 0 || entry.segment == 0xFE ||
                entry.segment > segments_.size()) {
                continue;
            }
            const auto name = names.find(entry.ordinal);
            functions_.push_back({(std::uint64_t{entry.segment} << 16) | entry.offset, entry.ordinal, false,
                                  name == names.end() ? "" : name->second});
        }
        ReadTables(module);
        const std::uint32_t csIp = module.header().cs_ip;
        const auto cs = static_cast<std::uint16_t>(csIp >> 16);
        if (cs != 0 && cs <= segments_.size()) {
            entryPoint_ = (std::uint64_t{cs} << 16) | (csIp & 0xFFFF);
        }
    } catch (const ImageFormatError&) {
        throw;
    } catch (const std::exception& error) {
        throw ImageFormatError(error.what());
    }
    if (entryPoint_ != 0) {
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

std::size_t NeImage::Read(std::uint64_t address, void* buffer, std::size_t size) const {
    const std::uint64_t number = address >> 16;
    const std::uint64_t offset = address & 0xFFFF;
    if (number == 0 || number > segments_.size() || (address >> 32) != 0) {
        return 0;
    }
    const NeSegment& segment = segments_[number - 1];
    if (offset >= segment.fileSize) {
        return 0;
    }
    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(size, segment.fileSize - offset));
    std::memcpy(buffer, bytes_ + segment.fileOffset + offset, count);
    return count;
}

}  // namespace FormatsNe
