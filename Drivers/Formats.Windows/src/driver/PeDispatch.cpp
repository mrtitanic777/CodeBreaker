// The PE requests (CbDriver.h) of Formats.Windows.dll. An image is a PeImage; a malformed file is
// CB_STATUS_INVALID_IMAGE_FORMAT, and no exception leaves the DLL.
#include "WindowsDriver.hpp"
#include "PeImage.hpp"

#include <cstdio>
#include <new>

namespace FormatsPe {
namespace {

constexpr std::uint32_t SectionCode = 0x00000020;
constexpr std::uint32_t SectionInitializedData = 0x00000040;
constexpr std::uint32_t SectionUninitializedData = 0x00000080;
constexpr std::uint32_t SectionExecute = 0x20000000;
constexpr std::uint32_t SectionRead = 0x40000000;
constexpr std::uint32_t SectionWrite = 0x80000000;

PeImage* ImageOf(CbDriverImage image) {
    return reinterpret_cast<PeImage*>(image);
}

void CopyName(char* target, std::size_t capacity, const std::string& name) {
    std::snprintf(target, capacity, "%s", name.c_str());
}

const char* MachineName(std::uint16_t machine) {
    switch (machine) {
        case 0x014C: return "x86";
        case 0x8664: return "x64";
        case 0x01C0: return "ARM";
        case 0x01C4: return "ARMv7";
        case 0xAA64: return "ARM64";
        case 0x01F2: return "PowerPC";
        case 0x0200: return "IA64";
        default: return "unknown";
    }
}

CbStatus CB_CALL Probe(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    if (bytes == nullptr || confidence == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *confidence = PeImage::IsPe(bytes, size) ? 100 : 0;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenImage(const std::uint8_t* bytes, std::size_t size, CbDriverImage* image) {
    if (bytes == nullptr || image == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    try {
        *image = reinterpret_cast<CbDriverImage>(new PeImage(bytes, size));
        return CB_STATUS_SUCCESS;
    } catch (const PeFormatError&) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    }
}

CbStatus CB_CALL QueryImage(CbDriverImage image, CbImageInfo* info) {
    const PeImage& pe = *ImageOf(image);
    info->sectionCount = static_cast<std::uint32_t>(pe.Sections().size());
    info->functionCount = static_cast<std::uint32_t>(pe.Functions().size());
    info->addressBits = pe.Is64Bit() ? 64 : 32;
    info->imageBase = pe.ImageBase();
    info->entryPoint = pe.EntryPoint();
    CopyName(info->format, sizeof info->format, "PE");
    CopyName(info->machine, sizeof info->machine, MachineName(pe.Machine()));
    CopyName(info->moduleName, sizeof info->moduleName, pe.ModuleName());
    return CB_STATUS_SUCCESS;
}

std::uint32_t SectionFlags(std::uint32_t characteristics) {
    std::uint32_t flags = 0;
    flags |= (characteristics & SectionCode) != 0 ? CB_SECTION_CODE : 0u;
    flags |= (characteristics & (SectionInitializedData | SectionUninitializedData)) != 0 ? CB_SECTION_DATA : 0u;
    flags |= (characteristics & SectionRead) != 0 ? CB_SECTION_READABLE : 0u;
    flags |= (characteristics & SectionWrite) != 0 ? CB_SECTION_WRITABLE : 0u;
    flags |= (characteristics & SectionExecute) != 0 ? CB_SECTION_EXECUTABLE : 0u;
    return flags;
}

CbStatus CB_CALL ListSections(CbDriverImage image, std::uint32_t index, CbSectionInfo* section) {
    const PeImage& pe = *ImageOf(image);
    if (index >= pe.Sections().size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const PeSection& found = pe.Sections()[index];
    section->flags = SectionFlags(found.characteristics);
    section->address = pe.ImageBase() + found.virtualAddress;
    section->memorySize = found.virtualSize;
    section->fileOffset = found.fileOffset;
    section->fileSize = found.fileSize;
    CopyName(section->name, sizeof section->name, found.name);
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
    const PeFunction& found = functions[index];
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
}  // namespace FormatsPe

// The PE requests, for the family's entry point (WindowsDriver.cpp).
CbStatus FormatsPe::FillDispatch(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Windows.dll");
    dispatch->Probe = FormatsPe::Probe;
    dispatch->OpenImage = FormatsPe::OpenImage;
    dispatch->QueryImage = FormatsPe::QueryImage;
    dispatch->ListSections = FormatsPe::ListSections;
    dispatch->ReadBytes = FormatsPe::ReadBytes;
    dispatch->ListFunctions = FormatsPe::ListFunctions;
    dispatch->CloseImage = FormatsPe::CloseImage;
    dispatch->ListImports = FormatsPe::ListImports;
    dispatch->ListRelocations = FormatsPe::ListRelocations;
    dispatch->ListResources = FormatsPe::ListResources;
    return CB_STATUS_SUCCESS;
}
