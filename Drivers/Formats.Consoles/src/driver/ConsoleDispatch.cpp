// Formats.Consoles.dll: its entry point, and Core's requests (CbDriver.h) for any console's program. Probe asks every
// registered console and answers the surest; an image is the ConsoleImage its adapter made, with the file's bytes,
// which Core keeps until CloseImage. No exception leaves the DLL.
#include "CbFormatsConsoles.h"
#include "ConsoleImage.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <new>

namespace FormatsConsoles {

namespace {

std::vector<const ConsoleFormat*>& Table() {
    static std::vector<const ConsoleFormat*> table;
    return table;
}

}  // namespace

const std::vector<const ConsoleFormat*>& Consoles() {
    return Table();
}

Registration::Registration(const ConsoleFormat& format) {
    Table().push_back(&format);
}

namespace {

struct Image {
    ConsoleImage console;
    const std::uint8_t* bytes;
    std::size_t size;
};

Image* ImageOf(CbDriverImage image) {
    return reinterpret_cast<Image*>(image);
}

void CopyText(char* target, std::size_t capacity, const std::string& text) {
    std::snprintf(target, capacity, "%s", text.c_str());
}

const ConsoleFormat* Surest(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    const ConsoleFormat* best = nullptr;
    *confidence = 0;
    for (const ConsoleFormat* format : Consoles()) {
        std::uint32_t mine = 0;
        try {
            mine = format->probe(bytes, size);
        } catch (const std::exception&) {
            mine = 0;
        }
        if (mine > *confidence) {
            *confidence = mine;
            best = format;
        }
    }
    return best;
}

CbStatus CB_CALL Probe(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    if (bytes == nullptr || confidence == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    Surest(bytes, size, confidence);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenImage(const std::uint8_t* bytes, std::size_t size, CbDriverImage* image) {
    if (bytes == nullptr || image == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::uint32_t confidence = 0;
    const ConsoleFormat* format = Surest(bytes, size, &confidence);
    if (format == nullptr) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
    try {
        *image = reinterpret_cast<CbDriverImage>(new Image{format->load(bytes, size), bytes, size});
        return CB_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception&) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
}

CbStatus CB_CALL QueryImage(CbDriverImage image, CbImageInfo* info) {
    const ConsoleImage& console = ImageOf(image)->console;
    info->sectionCount = static_cast<std::uint32_t>(console.sections.size());
    info->functionCount = static_cast<std::uint32_t>(console.functions.size());
    info->addressBits = console.addressBits;
    info->imageBase = console.sections.empty() ? 0 : console.sections.front().address;
    info->entryPoint = console.entryPoint;
    CopyText(info->format, sizeof info->format, console.format);
    CopyText(info->machine, sizeof info->machine, console.machine);
    CopyText(info->moduleName, sizeof info->moduleName, console.name);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListSections(CbDriverImage image, std::uint32_t index, CbSectionInfo* section) {
    const auto& sections = ImageOf(image)->console.sections;
    if (index >= sections.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const ConsoleSection& found = sections[index];
    section->flags = found.flags;
    section->address = found.address;
    section->memorySize = found.size;
    section->fileOffset = found.fileOffset;
    section->fileSize = found.fileSize;
    CopyText(section->name, sizeof section->name, found.name);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ReadBytes(CbDriverImage image, std::uint64_t address, void* buffer, std::size_t size,
                           std::size_t* bytesRead) {
    const Image& opened = *ImageOf(image);
    *bytesRead = 0;
    for (const ConsoleSection& section : opened.console.sections) {
        if (address >= section.address && address - section.address < section.fileSize) {
            const std::uint64_t offset = section.fileOffset + (address - section.address);
            if (offset >= opened.size) {
                break;
            }
            const std::uint64_t left = std::min<std::uint64_t>(section.fileSize - (address - section.address), opened.size - offset);
            *bytesRead = static_cast<std::size_t>(std::min<std::uint64_t>(size, left));
            std::memcpy(buffer, opened.bytes + offset, *bytesRead);
            break;
        }
    }
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListFunctions(CbDriverImage image, std::uint32_t index, CbFunctionInfo* function) {
    const auto& functions = ImageOf(image)->console.functions;
    if (index >= functions.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const ConsoleFunction& found = functions[index];
    function->flags = found.isEntryPoint ? CB_FUNCTION_ENTRY_POINT : 0u;
    function->ordinal = 0;
    function->address = found.address;
    CopyText(function->name, sizeof function->name, found.name);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CloseImage(CbDriverImage image) {
    delete ImageOf(image);
    return CB_STATUS_SUCCESS;
}

}  // namespace
}  // namespace FormatsConsoles

extern "C" CbStatus CB_CALL CbFormatsConsoles_DriverEntry(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Consoles.dll");
    dispatch->Probe = FormatsConsoles::Probe;
    dispatch->OpenImage = FormatsConsoles::OpenImage;
    dispatch->QueryImage = FormatsConsoles::QueryImage;
    dispatch->ListSections = FormatsConsoles::ListSections;
    dispatch->ReadBytes = FormatsConsoles::ReadBytes;
    dispatch->ListFunctions = FormatsConsoles::ListFunctions;
    dispatch->CloseImage = FormatsConsoles::CloseImage;
    dispatch->ListImports = nullptr;      // (a cartridge imports nothing and is not relocated; resources: none here yet)
    dispatch->ListRelocations = nullptr;
    dispatch->ListResources = nullptr;
    return CB_STATUS_SUCCESS;
}
