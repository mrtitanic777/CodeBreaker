// Formats.Xbox.dll: the requests (CbDriver.h) for an XEX, and the entry point. An image is an XexImage; a file it
// cannot decode is CB_STATUS_INVALID_IMAGE_FORMAT, and no exception leaves the DLL.
#include "CbFormatsXbox.h"
#include "XexImage.hpp"

#include <cstdio>
#include <new>

namespace FormatsXbox {
namespace {

constexpr std::uint32_t SectionCode = 0x00000020;
constexpr std::uint32_t SectionData = 0x000000C0;
constexpr std::uint32_t SectionExecute = 0x20000000;
constexpr std::uint32_t SectionRead = 0x40000000;
constexpr std::uint32_t SectionWrite = 0x80000000;

XexImage* ImageOf(CbDriverImage image) {
    return reinterpret_cast<XexImage*>(image);
}

void CopyText(char* target, std::size_t capacity, const std::string& text) {
    std::snprintf(target, capacity, "%s", text.c_str());
}

CbStatus CB_CALL Probe(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    if (bytes == nullptr || confidence == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *confidence = XexImage::IsXex(bytes, size) ? 100 : 0;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenImage(const std::uint8_t* bytes, std::size_t size, CbDriverImage* image) {
    if (bytes == nullptr || image == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    try {
        *image = reinterpret_cast<CbDriverImage>(new XexImage(bytes, size));
        return CB_STATUS_SUCCESS;
    } catch (const XexFormatError&) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    }
}

CbStatus CB_CALL QueryImage(CbDriverImage image, CbImageInfo* info) {
    const XexImage& xex = *ImageOf(image);
    info->sectionCount = static_cast<std::uint32_t>(xex.Sections().size());
    info->functionCount = static_cast<std::uint32_t>(xex.Functions().size());
    info->addressBits = 32;
    info->imageBase = xex.ImageBase();
    info->entryPoint = xex.EntryPoint();
    CopyText(info->format, sizeof info->format, "XEX");
    CopyText(info->machine, sizeof info->machine, "PowerPC");
    char title[16];
    std::snprintf(title, sizeof title, "%08X", xex.TitleId());
    CopyText(info->moduleName, sizeof info->moduleName, xex.TitleId() != 0 ? title : "");
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListSections(CbDriverImage image, std::uint32_t index, CbSectionInfo* section) {
    const auto& sections = ImageOf(image)->Sections();
    if (index >= sections.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const XexSection& found = sections[index];
    const std::uint32_t c = found.characteristics;
    section->flags = ((c & SectionCode) != 0 ? CB_SECTION_CODE : 0u) | ((c & SectionData) != 0 ? CB_SECTION_DATA : 0u) |
                     ((c & SectionRead) != 0 ? CB_SECTION_READABLE : 0u) |
                     ((c & SectionWrite) != 0 ? CB_SECTION_WRITABLE : 0u) |
                     ((c & SectionExecute) != 0 ? CB_SECTION_EXECUTABLE : 0u);
    section->address = found.address;
    section->memorySize = found.size;
    section->fileOffset = 0;  // (the bytes are the decoded image's, not the file's)
    section->fileSize = 0;
    CopyText(section->name, sizeof section->name, found.name);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ReadBytes(CbDriverImage image, std::uint64_t address, void* buffer, std::size_t size,
                           std::size_t* bytesRead) {
    *bytesRead = ImageOf(image)->Read(address, buffer, size);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListFunctions(CbDriverImage image, std::uint32_t index, CbFunctionInfo* function) {
    const auto& functions = ImageOf(image)->Functions();
    if (index >= functions.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const XexFunction& found = functions[index];
    function->flags = (found.isEntryPoint ? CB_FUNCTION_ENTRY_POINT : 0u) | (found.ordinal != 0 ? CB_FUNCTION_EXPORTED : 0u);
    function->ordinal = found.ordinal;
    function->address = found.address;
    function->name[0] = '\0';
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListImports(CbDriverImage image, std::uint32_t index, CbImportInfo* import) {
    const auto& imports = ImageOf(image)->Imports();
    if (index >= imports.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const XexImport& found = imports[index];
    import->flags = CB_IMPORT_BY_ORDINAL;
    import->ordinal = found.ordinal;
    import->address = found.address;
    CopyText(import->module, sizeof import->module, found.library);
    import->name[0] = '\0';
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListResources(CbDriverImage image, std::uint32_t index, CbResourceInfo* resource) {
    const auto& resources = ImageOf(image)->Resources();
    if (index >= resources.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const XexResource& found = resources[index];
    resource->typeId = 0;
    resource->nameId = 0;
    resource->language = 0;
    resource->fileOffset = 0;
    resource->fileSize = found.size;
    resource->address = found.address;
    resource->type[0] = '\0';
    CopyText(resource->name, sizeof resource->name, found.name);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CloseImage(CbDriverImage image) {
    delete ImageOf(image);
    return CB_STATUS_SUCCESS;
}

}  // namespace
}  // namespace FormatsXbox

extern "C" CbStatus CB_CALL CbFormatsXbox_DriverEntry(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Xbox.dll");
    dispatch->Probe = FormatsXbox::Probe;
    dispatch->OpenImage = FormatsXbox::OpenImage;
    dispatch->QueryImage = FormatsXbox::QueryImage;
    dispatch->ListSections = FormatsXbox::ListSections;
    dispatch->ReadBytes = FormatsXbox::ReadBytes;
    dispatch->ListFunctions = FormatsXbox::ListFunctions;
    dispatch->CloseImage = FormatsXbox::CloseImage;
    dispatch->ListImports = FormatsXbox::ListImports;
    dispatch->ListRelocations = nullptr;  // (an XEX's image is loaded at its base: nothing to relocate)
    dispatch->ListResources = FormatsXbox::ListResources;
    return CB_STATUS_SUCCESS;
}
