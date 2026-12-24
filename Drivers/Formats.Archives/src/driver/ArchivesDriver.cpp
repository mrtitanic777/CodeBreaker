// Formats.Archives.dll: its entry point, and Core's volume requests (CbDriver.h) for any archive. ProbeVolume asks
// each format and the surest answers; a volume is the Archive its adapter opened (an archive is one volume). Reading an
// entry reads it whole once and keeps it for the reads that follow. No exception leaves the DLL.
#include "Archive.hpp"
#include "CbFormatsArchives.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <new>

namespace FormatsArchives {
namespace {

struct OpenedArchive {
    std::unique_ptr<Archive> archive;
    std::uint32_t readIndex = UINT32_MAX;
    std::vector<std::uint8_t> read;
};

OpenedArchive* ArchiveOf(CbDriverVolume volume) {
    return reinterpret_cast<OpenedArchive*>(volume);
}

std::filesystem::path PathOf(const char* utf8) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8)));
}

void CopyText(char* target, std::size_t capacity, const std::string& text) {
    std::snprintf(target, capacity, "%s", text.c_str());
}

CbStatus CB_CALL ProbeVolume(const char* path, const std::uint8_t* head, std::size_t headSize, std::uint64_t,
                             std::uint32_t* confidence) {
    if (path == nullptr || head == nullptr || confidence == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *confidence = std::max(ProbeCabinet(head, headSize), ProbeZip(PathOf(path), head, headSize));
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenVolume(const char* path, std::uint32_t index, CbDriverVolume* volume) {
    if (path == nullptr || volume == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    if (index != 0) {
        return CB_STATUS_NO_MORE_ENTRIES;   // an archive is one volume
    }
    try {
        const std::filesystem::path file = PathOf(path);
        std::uint8_t head[64] = {};
        std::ifstream stream(file, std::ios::binary);
        stream.read(reinterpret_cast<char*>(head), sizeof head);
        const auto headSize = static_cast<std::size_t>(stream.gcount());
        auto opened = std::make_unique<OpenedArchive>();
        opened->archive = ProbeCabinet(head, headSize) >= ProbeZip(file, head, headSize) ? OpenCabinet(file) : OpenZip(file);
        *volume = reinterpret_cast<CbDriverVolume>(opened.release());
        return CB_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception&) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
}

CbStatus CB_CALL QueryVolume(CbDriverVolume volume, CbVolumeInfo* info) {
    const Archive& archive = *ArchiveOf(volume)->archive;
    info->entryCount = static_cast<std::uint32_t>(archive.Entries().size());
    CopyText(info->kind, sizeof info->kind, archive.Kind());
    info->label[0] = '\0';
    info->where[0] = '\0';
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListEntries(CbDriverVolume volume, std::uint32_t index, CbEntryInfo* entry) {
    const auto& entries = ArchiveOf(volume)->archive->Entries();
    if (index >= entries.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const ArchiveEntry& found = entries[index];
    if (found.path.size() > CB_ENTRY_PATH_LIMIT) {
        return CB_STATUS_BUFFER_TOO_SMALL;
    }
    entry->flags = found.isDirectory ? CB_ENTRY_DIRECTORY : 0u;
    entry->fileSize = found.size;
    CopyText(entry->path, sizeof entry->path, found.path);
    CopyText(entry->when, sizeof entry->when, found.when);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ReadEntry(CbDriverVolume volume, std::uint32_t index, std::uint64_t offset, void* buffer,
                           std::size_t size, std::size_t* bytesRead) {
    OpenedArchive& opened = *ArchiveOf(volume);
    *bytesRead = 0;
    if (index >= opened.archive->Entries().size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    if (opened.archive->Entries()[index].isDirectory) {
        return CB_STATUS_SUCCESS;
    }
    try {
        if (opened.readIndex != index) {
            opened.readIndex = UINT32_MAX;
            opened.read = opened.archive->Read(index);
            opened.readIndex = index;
        }
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception&) {
        return CB_STATUS_IO_ERROR;
    }
    if (offset < opened.read.size()) {
        *bytesRead = static_cast<std::size_t>(std::min<std::uint64_t>(size, opened.read.size() - offset));
        std::memcpy(buffer, opened.read.data() + offset, *bytesRead);
    }
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CloseVolume(CbDriverVolume volume) {
    delete ArchiveOf(volume);
    return CB_STATUS_SUCCESS;
}

}  // namespace
}  // namespace FormatsArchives

extern "C" CbStatus CB_CALL CbFormatsArchives_DriverEntry(CbDriverDispatch* dispatch) {
    if (dispatch == nullptr || dispatch->size < sizeof(CbDriverDispatch)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Formats.Archives.dll");
    dispatch->ProbeVolume = FormatsArchives::ProbeVolume;
    dispatch->OpenVolume = FormatsArchives::OpenVolume;
    dispatch->QueryVolume = FormatsArchives::QueryVolume;
    dispatch->ListEntries = FormatsArchives::ListEntries;
    dispatch->ReadEntry = FormatsArchives::ReadEntry;
    dispatch->CloseVolume = FormatsArchives::CloseVolume;
    return CB_STATUS_SUCCESS;
}
