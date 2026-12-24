// The exports for volumes: open a file's volume through the driver that claims it, and the requests Core routes to
// the volume's driver.
#include "CbCore.h"
#include "ExportGate.hpp"
#include "ImageFile.hpp"

#include <string_view>
#include <vector>

using Core::WithManager;

namespace {

std::string_view FileName(std::string_view path) {
    std::size_t slash = path.find_last_of("\\/");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

}  // namespace

extern "C" CbStatus CB_CALL CbCore_OpenVolume(const char* path, uint32_t index, uint32_t flags, CbHandle* volume) {
    if (path == nullptr || volume == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        std::vector<std::uint8_t> head;
        std::uint64_t fileSize = 0;
        CbStatus status = Core::ReadFileHead(path, CB_VOLUME_PROBE_SIZE, head, fileSize);
        return CB_FAILED(status) ? status
                                 : objects.OpenVolume(FileName(path), path, head, fileSize, index, flags, *volume);
    });
}

extern "C" CbStatus CB_CALL CbCore_QueryVolume(CbHandle volume, CbVolumeInfo* info) {
    if (info == nullptr || info->size < sizeof(CbVolumeInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithVolume(volume, [&](Core::VolumeBody& body) { return body.driver->QueryVolume(body.volume, info); });
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateEntries(CbHandle volume, uint32_t index, CbEntryInfo* entry) {
    if (entry == nullptr || entry->size < sizeof(CbEntryInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithVolume(volume, [&](Core::VolumeBody& body) {
            return body.driver->ListEntries(body.volume, index, entry);
        });
    });
}

extern "C" CbStatus CB_CALL CbCore_ReadEntry(CbHandle volume, uint32_t index, uint64_t offset, void* buffer, size_t size,
                                             size_t* bytesRead) {
    if ((buffer == nullptr && size != 0) || bytesRead == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *bytesRead = 0;
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithVolume(volume, [&](Core::VolumeBody& body) {
            return body.driver->ReadEntry(body.volume, index, offset, buffer, size, bytesRead);
        });
    });
}
