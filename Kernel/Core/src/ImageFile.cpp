// ReadImageFile: open, size, read, close.
#include "ImageFile.hpp"

#include "CbPlatform.h"

namespace Core {

CbStatus ReadImageFile(const char* path, std::vector<std::uint8_t>& bytes) {
    CbPlatformFileHandle file = nullptr;
    CbStatus status = CbPlatform_OpenFile(path, &file);
    if (CB_FAILED(status)) {
        return status;
    }
    std::uint64_t size = 0;
    status = CbPlatform_GetFileSize(file, &size);
    if (CB_SUCCEEDED(status) && size > MaximumImageSize) {
        status = CB_STATUS_FILE_TOO_LARGE;
    }
    std::size_t read = 0;
    if (CB_SUCCEEDED(status)) {
        bytes.resize(static_cast<std::size_t>(size));
        status = CbPlatform_ReadFile(file, 0, bytes.data(), bytes.size(), &read);
    }
    if (CB_SUCCEEDED(status) && read != bytes.size()) {
        status = CB_STATUS_IO_ERROR;
    }
    CbPlatform_CloseFile(file);
    return status;
}

CbStatus ReadFileHead(const char* path, std::size_t limit, std::vector<std::uint8_t>& head, std::uint64_t& fileSize) {
    CbPlatformFileHandle file = nullptr;
    CbStatus status = CbPlatform_OpenFile(path, &file);
    if (CB_FAILED(status)) {
        return status;
    }
    status = CbPlatform_GetFileSize(file, &fileSize);
    std::size_t read = 0;
    if (CB_SUCCEEDED(status)) {
        head.resize(static_cast<std::size_t>(fileSize < limit ? fileSize : limit));
        status = CbPlatform_ReadFile(file, 0, head.data(), head.size(), &read);
    }
    if (CB_SUCCEEDED(status) && read != head.size()) {
        status = CB_STATUS_IO_ERROR;
    }
    CbPlatform_CloseFile(file);
    return status;
}

}  // namespace Core
