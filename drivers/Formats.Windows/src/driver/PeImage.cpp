// PeImage over CodeBreaker's PE reader (cb::formats::pe::Image): the headers, the section table and the export
// table, kept as Core asks for them. Core keeps the file's bytes alive until the image closes.
#include "PeImage.hpp"

#include "formats/pe.hpp"

#include <algorithm>
#include <cstring>
#include <exception>

namespace FormatsPe {
namespace {

constexpr std::uint16_t Pe32Magic = 0x10B;
constexpr std::uint16_t Pe32PlusMagic = 0x20B;

cb::ByteView View(const std::uint8_t* bytes, std::size_t size) {
    return cb::ByteView(bytes, size);
}

// A resource's type or name as the tree gives it: a number, or a string.
void Identify(const std::optional<std::string>& text, const std::optional<std::uint32_t>& number, std::uint32_t& id,
              std::string& name) {
    id = number.value_or(0);
    name = text.value_or("");
}

}  // namespace

void PeImage::ReadTables(const cb::formats::pe::Image& image) {
    for (const bool delayLoaded : {false, true}) {
        for (const auto& module : image.import_table(delayLoaded)) {
            for (const auto& symbol : module.symbols) {
                FormatsWindows::ImportEntry entry;
                entry.flags = (symbol.ordinal ? CB_IMPORT_BY_ORDINAL : 0u) | (delayLoaded ? CB_IMPORT_DELAY_LOADED : 0u);
                entry.ordinal = symbol.ordinal ? *symbol.ordinal : symbol.hint.value_or(0);
                entry.address = imageBase_ + symbol.slot_rva;
                entry.module = module.module;
                entry.name = symbol.name.value_or("");
                tables_.imports.push_back(std::move(entry));
            }
        }
    }
    for (const std::uint64_t rva : image.base_relocs()) {
        tables_.relocations.push_back({CB_RELOCATION_ABSOLUTE_32, imageBase_ + rva});
    }
    for (const auto& type : image.resource_tree()) {
        for (const auto& item : type.items) {
            FormatsWindows::ResourceEntry entry;
            Identify(type.name, type.id, entry.typeId, entry.type);
            Identify(item.name, item.id, entry.nameId, entry.name);
            entry.language = item.language;
            entry.fileOffset = item.file_offset.value_or(0);
            entry.fileSize = item.size;
            entry.address = imageBase_ + item.rva;
            tables_.resources.push_back(std::move(entry));
        }
    }
}

bool PeImage::IsPe(const std::uint8_t* bytes, std::size_t size) {
    const auto probe = cb::formats::pe::probe(View(bytes, size));
    return probe && (probe->magic == Pe32Magic || probe->magic == Pe32PlusMagic);
}

PeImage::PeImage(const std::uint8_t* bytes, std::size_t size) : bytes_(bytes), size_(size) {
    if (!IsPe(bytes, size)) {
        throw PeFormatError("no PE header");
    }
    try {
        const auto image = cb::formats::pe::Image::parse(View(bytes, size));
        const auto& header = image.header();
        machine_ = header.machine;
        is64Bit_ = header.is_plus;
        imageBase_ = header.image_base;
        for (const auto& section : image.sections()) {
            PeSection found;
            found.name = section.name;
            found.virtualAddress = section.virtual_address;
            found.virtualSize = section.virtual_size;
            found.fileOffset = section.raw_ptr;
            found.characteristics = section.characteristics;
            // A linker may round the last section's size up past the end of the file: keep what is there.
            found.fileSize = section.raw_ptr >= size ? 0
                             : static_cast<std::uint32_t>(std::min<std::uint64_t>(section.raw_size, size - section.raw_ptr));
            sections_.push_back(found);
        }
        if (header.entry_rva != 0) {
            entryPoint_ = imageBase_ + header.entry_rva;
        }
        ReadTables(image);
        const auto exports = image.export_table();
        moduleName_ = exports.module;
        for (const auto& symbol : exports.symbols) {
            if (symbol.rva != 0 && !symbol.forward) {
                functions_.push_back({imageBase_ + symbol.rva, static_cast<std::uint32_t>(symbol.ordinal), false,
                                      symbol.name.value_or("")});
            }
        }
    } catch (const PeFormatError&) {
        throw;
    } catch (const std::exception& error) {
        throw PeFormatError(error.what());
    }
    if (entryPoint_ != 0) {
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

std::size_t PeImage::Read(std::uint64_t address, void* buffer, std::size_t size) const {
    if (address < imageBase_) {
        return 0;
    }
    const std::uint64_t rva = address - imageBase_;
    for (const PeSection& section : sections_) {
        if (rva >= section.virtualAddress && rva - section.virtualAddress < section.fileSize) {
            const std::uint64_t offset = rva - section.virtualAddress;
            const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(size, section.fileSize - offset));
            std::memcpy(buffer, bytes_ + section.fileOffset + offset, count);
            return count;
        }
    }
    return 0;
}

}  // namespace FormatsPe
