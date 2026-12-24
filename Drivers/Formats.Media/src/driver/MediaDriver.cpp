// Formats.Media.dll: Core's volume requests (CbDriver.h) over CodeBreaker's media reader (formats/media.hpp), which
// finds every volume in an image -- a disc's ISO 9660 tree and its boot floppy, a disk's FAT partitions, a module
// bundle, the Xbox containers -- and lists and reads their files. A volume is opened by its index among them. Reading
// an entry reads the whole file once and keeps it until another is read. No exception leaves the DLL.
#include "CbFormatsMedia.h"

#include "formats/media.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace FormatsMedia {
namespace {

struct OpenedVolume {
    std::vector<std::unique_ptr<cb::formats::media::Volume>> all;   // the image's volumes (they share the open file)
    cb::formats::media::Volume* volume = nullptr;
    std::uint32_t readIndex = UINT32_MAX;                           // the entry whose bytes `read` holds
    cb::Bytes read;
};

OpenedVolume* VolumeOf(CbDriverVolume volume) {
    return reinterpret_cast<OpenedVolume*>(volume);
}

std::filesystem::path PathOf(const char* utf8) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8)));
}

void CopyText(char* target, std::size_t capacity, const std::string& text) {
    std::snprintf(target, capacity, "%s", text.c_str());
}

// What a volume of this kind is told by: a disc's descriptor or an Xbox container's magic is certain; a FAT boot sector,
// a partition table or a bundle's module headers less so (an image driver's file could pass as one).
std::uint32_t ConfidenceOf(cb::formats::media::VolumeKind kind) {
    using cb::formats::media::VolumeKind;
    switch (kind) {
    case VolumeKind::Fat12:
    case VolumeKind::Fat16:
    case VolumeKind::Fat32:
        return 80;
    case VolumeKind::Bundle:
        return 60;
    default:
        return 100;
    }
}

// A DOS 1.x floppy's size (160, 180, 320 or 360 KB), with less than a sector after it: some imaging programs add a few bytes.
bool IsOldFloppySize(std::uint64_t fileSize) {
    for (const std::uint64_t kilobytes : {160, 180, 320, 360}) {
        if (fileSize >= kilobytes * 1024 && fileSize < kilobytes * 1024 + 512) {
            return true;
        }
    }
    return false;
}

// A whole-file FAT volume as its first bytes show it. The reader takes a boot sector with a plausible parameter block,
// or none at all (DOS 1.x floppies) when the FAT's media word follows it -- enough to read a disk known to be one, too
// little to tell one among other files (a WAV's samples passed). A volume claimed here also has its FAT begin with the
// media byte and two $FF bytes, as every FAT12/16/32 does, and one without a parameter block is a DOS 1.x floppy's size.
bool LooksLikeWholeFat(const std::uint8_t* head, std::size_t headSize, std::uint64_t fileSize) {
    if (headSize < 512 + 3) {
        return false;
    }
    const auto u16 = [&](std::size_t at) { return static_cast<std::uint32_t>(head[at] | (head[at + 1] << 8)); };
    const std::uint32_t bytesPerSector = u16(11);
    const bool parameterBlock = (head[0] == 0xEB || head[0] == 0xE9 || head[0] == 0x69) &&
                                (bytesPerSector == 512 || bytesPerSector == 1024 || bytesPerSector == 2048 ||
                                 bytesPerSector == 4096) &&
                                u16(14) != 0 && head[21] >= 0xF0;
    std::uint64_t fatAt = 512;
    std::uint8_t media = head[512];
    if (parameterBlock) {
        fatAt = static_cast<std::uint64_t>(u16(14)) * bytesPerSector;
        media = head[21];
    } else if (!IsOldFloppySize(fileSize)) {
        return false;
    }
    return fatAt + 3 <= headSize && head[fatAt] == media && head[fatAt + 1] == 0xFF && head[fatAt + 2] == 0xFF;
}

CbStatus CB_CALL ProbeVolume(const char* path, const std::uint8_t* head, std::size_t headSize, std::uint64_t fileSize,
                             std::uint32_t* confidence) {
    if (path == nullptr || head == nullptr || confidence == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *confidence = 0;
    try {
        const auto volumes = cb::formats::media::volumes(PathOf(path));
        if (volumes.empty()) {
            return CB_STATUS_SUCCESS;
        }
        const cb::formats::media::Volume& first = *volumes.front();
        const auto kind = first.kind();
        const bool fat = kind == cb::formats::media::VolumeKind::Fat12 || kind == cb::formats::media::VolumeKind::Fat16 ||
                         kind == cb::formats::media::VolumeKind::Fat32;
        if (fat && first.where().empty() && !LooksLikeWholeFat(head, headSize, fileSize)) {
            return CB_STATUS_SUCCESS;
        }
        *confidence = ConfidenceOf(kind);
    } catch (const std::exception&) {
        *confidence = 0;
    }
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenVolume(const char* path, std::uint32_t index, CbDriverVolume* volume) {
    if (path == nullptr || volume == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    try {
        auto opened = std::make_unique<OpenedVolume>();
        opened->all = cb::formats::media::volumes(PathOf(path));
        if (index >= opened->all.size()) {
            return CB_STATUS_NO_MORE_ENTRIES;
        }
        opened->volume = opened->all[index].get();
        opened->volume->files();   // (read the tree now: a damaged one fails the open, not a later request)
        *volume = reinterpret_cast<CbDriverVolume>(opened.release());
        return CB_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception&) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
}

CbStatus CB_CALL QueryVolume(CbDriverVolume volume, CbVolumeInfo* info) {
    cb::formats::media::Volume& opened = *VolumeOf(volume)->volume;
    try {
        info->entryCount = static_cast<std::uint32_t>(opened.files().size());
        CopyText(info->kind, sizeof info->kind, std::string(cb::formats::media::kind_name(opened.kind())));
        CopyText(info->label, sizeof info->label, opened.label());
        CopyText(info->where, sizeof info->where, opened.where());
        return CB_STATUS_SUCCESS;
    } catch (const std::exception&) {
        return CB_STATUS_IO_ERROR;
    }
}

CbStatus CB_CALL ListEntries(CbDriverVolume volume, std::uint32_t index, CbEntryInfo* entry) {
    const auto& files = VolumeOf(volume)->volume->files();
    if (index >= files.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const cb::formats::media::Entry& found = files[index];
    if (found.path.size() > CB_ENTRY_PATH_LIMIT) {
        return CB_STATUS_BUFFER_TOO_SMALL;
    }
    entry->flags = found.is_dir ? CB_ENTRY_DIRECTORY : 0u;
    entry->fileSize = found.is_dir ? 0 : found.size;
    CopyText(entry->path, sizeof entry->path, found.path);
    CopyText(entry->when, sizeof entry->when, found.when);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ReadEntry(CbDriverVolume volume, std::uint32_t index, std::uint64_t offset, void* buffer,
                           std::size_t size, std::size_t* bytesRead) {
    OpenedVolume& opened = *VolumeOf(volume);
    const auto& files = opened.volume->files();
    *bytesRead = 0;
    if (index >= files.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    if (files[index].is_dir) {
        return CB_STATUS_SUCCESS;
    }
    try {
        if (opened.readIndex != index) {
            opened.read = opened.volume->read(files[index]);
            opened.readIndex = index;
        }
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception&) {
        opened.readIndex = UINT32_MAX;
        return CB_STATUS_IO_ERROR;
    }
    if (offset < opened.read.size()) {
        *bytesRead = static_cast<std::size_t>(std::min<std::uint64_t>(size, opened.read.size() - offset));
        std::memcpy(buffer, opened.read.data() + offset, *bytesRead);
    }
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CloseVolume(CbDriverVolume volume) {
    delete VolumeOf(volume);
    return CB_STATUS_SUCCESS;
}

}  // namespace
}  // namespace FormatsMedia

extern "C" CbStatus CB_CALL CbFormatsMedia_DriverEntry(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Media.dll");
    dispatch->ProbeVolume = FormatsMedia::ProbeVolume;
    dispatch->OpenVolume = FormatsMedia::OpenVolume;
    dispatch->QueryVolume = FormatsMedia::QueryVolume;
    dispatch->ListEntries = FormatsMedia::ListEntries;
    dispatch->ReadEntry = FormatsMedia::ReadEntry;
    dispatch->CloseVolume = FormatsMedia::CloseVolume;
    return CB_STATUS_SUCCESS;
}
