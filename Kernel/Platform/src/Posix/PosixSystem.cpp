// Platform on POSIX: information and time are real; files and modules are stubbed until a POSIX build needs them
// (they report CB_STATUS_NOT_IMPLEMENTED).
#include <time.h>
#include <unistd.h>

#include "CbPlatform.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" CbStatus CB_CALL CbPlatform_GetInfo(CbPlatformInfo* info) {
    if (info == nullptr || info->size < CB_PLATFORM_INFO_SIZE_1) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    long processors = sysconf(_SC_NPROCESSORS_ONLN);
    CbPlatformInfo filled{};
    filled.size = info->size;
    filled.pointerBits = static_cast<uint32_t>(sizeof(void*) * 8);
    filled.processorCount = processors > 0 ? static_cast<uint32_t>(processors) : 1;
    std::snprintf(filled.operatingSystem, sizeof filled.operatingSystem, "%s", "POSIX");
    filled.nativeBits = filled.pointerBits;
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageBytes = sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageBytes > 0) {
        filled.memoryBytes = static_cast<uint64_t>(pages) * static_cast<uint64_t>(pageBytes);
    }
    std::memcpy(info, &filled, std::min<std::size_t>(info->size, sizeof filled));
    return CB_STATUS_SUCCESS;
}

extern "C" uint64_t CB_CALL CbPlatform_QuerySystemTime(void) {
    constexpr uint64_t SecondsFrom1601To1970 = 11'644'473'600ULL;
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    return (static_cast<uint64_t>(now.tv_sec) + SecondsFrom1601To1970) * 10'000'000ULL +
           static_cast<uint64_t>(now.tv_nsec) / 100;
}

extern "C" uint64_t CB_CALL CbPlatform_QueryMonotonicTime(void) {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 10'000'000ULL + static_cast<uint64_t>(now.tv_nsec) / 100;
}

extern "C" void CB_CALL CbPlatform_DebugPrint(const char* text) {
    if (text != nullptr) {
        std::fputs(text, stderr);
        std::fputc('\n', stderr);
    }
}

extern "C" CbStatus CB_CALL CbPlatform_OpenFile(const char*, CbPlatformFileHandle*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_GetFileSize(CbPlatformFileHandle, uint64_t*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_ReadFile(CbPlatformFileHandle, uint64_t, void*, size_t, size_t*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_CloseFile(CbPlatformFileHandle) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_LoadModule(const char*, CbPlatformModuleHandle*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_GetModuleSymbol(CbPlatformModuleHandle, const char*, void**) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_UnloadModule(CbPlatformModuleHandle) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_GetProgramFolder(char*, size_t, size_t*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_FindFiles(const char*, const char*, uint32_t, char*, size_t, size_t*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}

extern "C" CbStatus CB_CALL CbPlatform_RunProgram(const char*, const char*, uint32_t, uint32_t*) {
    return CB_STATUS_NOT_IMPLEMENTED;
}
