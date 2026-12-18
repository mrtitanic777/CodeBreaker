// The NE requests (CbDriver.h) of Formats.Windows.dll. An image is an NeImage; a malformed file is
// CB_STATUS_INVALID_IMAGE_FORMAT, and no exception leaves the DLL.
#include "WindowsDriver.hpp"
#include "NeImage.hpp"

#include <cstdio>
#include <new>

namespace FormatsNe {
namespace {

NeImage* ImageOf(CbDriverImage image) {
    return reinterpret_cast<NeImage*>(image);
}

void CopyName(char* target, std::size_t capacity, const std::string& name) {
    std::snprintf(target, capacity, "%s", name.c_str());
}

CbStatus CB_CALL Probe(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    if (bytes == nullptr || confidence == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *confidence = NeImage::IsNe(bytes, size) ? 100 : 0;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenImage(const std::uint8_t* bytes, std::size_t size, CbDriverImage* image) {
    if (bytes == nullptr || image == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    try {
        *image = reinterpret_cast<CbDriverImage>(new NeImage(bytes, size));
        return CB_STATUS_SUCCESS;
    } catch (const ImageFormatError&) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    }
}

CbStatus CB_CALL QueryImage(CbDriverImage image, CbImageInfo* info) {
    const NeImage& ne = *ImageOf(image);
    info->sectionCount = static_cast<std::uint32_t>(ne.Segments().size());
    info->functionCount = static_cast<std::uint32_t>(ne.Functions().size());
    info->addressBits = 16;
    info->imageBase = 0;
    info->entryPoint = ne.EntryPoint();
    CopyName(info->format, sizeof info->format, "NE");
    CopyName(info->machine, sizeof info->machine, "x86");
    CopyName(info->moduleName, sizeof info->moduleName, ne.ModuleName());
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListSections(CbDriverImage image, std::uint32_t index, CbSectionInfo* section) {
    const auto& segments = ImageOf(image)->Segments();
    if (index >= segments.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const NeSegment& segment = segments[index];
    bool isData = (segment.flags & SegmentIsData) != 0;
    section->flags = CB_SECTION_READABLE | (isData ? CB_SECTION_DATA | CB_SECTION_WRITABLE
                                                   : CB_SECTION_CODE | CB_SECTION_EXECUTABLE);
    section->address = std::uint64_t{segment.number} << 16;
    section->memorySize = segment.memorySize;
    section->fileOffset = segment.fileOffset;
    section->fileSize = segment.fileSize;
    std::snprintf(section->name, sizeof section->name, "Segment %u", unsigned{segment.number});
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
    const NeFunction& found = functions[index];
    function->flags = (found.isEntryPoint ? CB_FUNCTION_ENTRY_POINT : 0u) |
                      (found.ordinal != 0 ? CB_FUNCTION_EXPORTED : 0u);
    function->ordinal = found.ordinal;
    function->address = found.address;
    CopyName(function->name, sizeof function->name, found.name);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListImports(CbDriverImage image, std::uint32_t index, CbImportInfo* import) {
    return FormatsWindows::ListImport(ImageOf(image)->Tables(), index, import);
}

CbStatus CB_CALL ListRelocations(CbDriverImage image, std::uint32_t index, CbRelocationInfo* relocation) {
    return FormatsWindows::ListRelocation(ImageOf(image)->Tables(), index, relocation);
}

CbStatus CB_CALL ListResources(CbDriverImage image, std::uint32_t index, CbResourceInfo* resource) {
    return FormatsWindows::ListResource(ImageOf(image)->Tables(), index, resource);
}

CbStatus CB_CALL CloseImage(CbDriverImage image) {
    delete ImageOf(image);
    return CB_STATUS_SUCCESS;
}

}  // namespace
}  // namespace FormatsNe

// The NE requests, for the family's entry point (WindowsDriver.cpp).
CbStatus FormatsNe::FillDispatch(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Windows.dll");
    dispatch->Probe = FormatsNe::Probe;
    dispatch->OpenImage = FormatsNe::OpenImage;
    dispatch->QueryImage = FormatsNe::QueryImage;
    dispatch->ListSections = FormatsNe::ListSections;
    dispatch->ReadBytes = FormatsNe::ReadBytes;
    dispatch->ListFunctions = FormatsNe::ListFunctions;
    dispatch->CloseImage = FormatsNe::CloseImage;
    dispatch->ListImports = FormatsNe::ListImports;
    dispatch->ListRelocations = FormatsNe::ListRelocations;
    dispatch->ListResources = FormatsNe::ListResources;
    return CB_STATUS_SUCCESS;
}
