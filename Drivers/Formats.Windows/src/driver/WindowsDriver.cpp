// Formats.Windows.dll's entry point: one driver for the Windows family's formats (PE, NE). Probe asks each format
// and answers the surest; OpenImage opens the image in that format, and every later request goes to it. No exception
// leaves the DLL: each format's requests catch their own.
#include "CbFormatsWindows.h"
#include "WindowsDriver.hpp"

#include <cstdio>
#include <new>

namespace FormatsWindows {
namespace {

using FillRoutine = CbStatus (*)(CbDriverDispatch*);
constexpr FillRoutine Formats[] = {FormatsPe::FillDispatch, FormatsNe::FillDispatch};
constexpr unsigned FormatCount = sizeof Formats / sizeof Formats[0];
CbDriverDispatch Tables[FormatCount];

// An open image: the format that holds it, and that format's own image.
struct Image {
    const CbDriverDispatch* format;
    CbDriverImage inner;
};

Image* ImageOf(CbDriverImage image) {
    return reinterpret_cast<Image*>(image);
}

// The format surest that `bytes` are its own, with its confidence; nullptr when none claims them.
const CbDriverDispatch* Surest(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    const CbDriverDispatch* best = nullptr;
    *confidence = 0;
    for (const CbDriverDispatch& format : Tables) {
        std::uint32_t mine = 0;
        if (format.Probe(bytes, size, &mine) == CB_STATUS_SUCCESS && mine > *confidence) {
            *confidence = mine;
            best = &format;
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
    const CbDriverDispatch* format = Surest(bytes, size, &confidence);
    if (format == nullptr) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
    Image* opened = new (std::nothrow) Image{format, nullptr};
    if (opened == nullptr) {
        return CB_STATUS_NO_MEMORY;
    }
    CbStatus status = format->OpenImage(bytes, size, &opened->inner);
    if (status != CB_STATUS_SUCCESS) {
        delete opened;
        return status;
    }
    *image = reinterpret_cast<CbDriverImage>(opened);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL QueryImage(CbDriverImage image, CbImageInfo* info) {
    return ImageOf(image)->format->QueryImage(ImageOf(image)->inner, info);
}

CbStatus CB_CALL ListSections(CbDriverImage image, std::uint32_t index, CbSectionInfo* section) {
    return ImageOf(image)->format->ListSections(ImageOf(image)->inner, index, section);
}

CbStatus CB_CALL ReadBytes(CbDriverImage image, std::uint64_t address, void* buffer, std::size_t size,
                           std::size_t* bytesRead) {
    return ImageOf(image)->format->ReadBytes(ImageOf(image)->inner, address, buffer, size, bytesRead);
}

CbStatus CB_CALL ListFunctions(CbDriverImage image, std::uint32_t index, CbFunctionInfo* function) {
    return ImageOf(image)->format->ListFunctions(ImageOf(image)->inner, index, function);
}

CbStatus CB_CALL CloseImage(CbDriverImage image) {
    Image* opened = ImageOf(image);
    CbStatus status = opened->format->CloseImage(opened->inner);
    delete opened;
    return status;
}

}  // namespace
}  // namespace FormatsWindows

extern "C" CbStatus CB_CALL CbFormatsWindows_DriverEntry(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    for (unsigned i = 0; i < FormatsWindows::FormatCount; ++i) {
        FormatsWindows::Tables[i] = CbDriverDispatch{};
        FormatsWindows::Tables[i].size = sizeof(CbDriverDispatch);
        CbStatus status = FormatsWindows::Formats[i](&FormatsWindows::Tables[i]);
        if (status != CB_STATUS_SUCCESS) {
            return status;
        }
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Windows.dll");
    dispatch->Probe = FormatsWindows::Probe;
    dispatch->OpenImage = FormatsWindows::OpenImage;
    dispatch->QueryImage = FormatsWindows::QueryImage;
    dispatch->ListSections = FormatsWindows::ListSections;
    dispatch->ReadBytes = FormatsWindows::ReadBytes;
    dispatch->ListFunctions = FormatsWindows::ListFunctions;
    dispatch->CloseImage = FormatsWindows::CloseImage;
    return CB_STATUS_SUCCESS;
}
