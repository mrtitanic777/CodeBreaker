// Platform on Windows: information, time and debug output.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "CbPlatform.h"

#include <cstdio>

extern "C" CbStatus CB_CALL CbPlatform_GetInfo(CbPlatformInfo* info) {
    if (info == nullptr || info->size < sizeof(CbPlatformInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    info->pointerBits = static_cast<uint32_t>(sizeof(void*) * 8);
    info->processorCount = system.dwNumberOfProcessors;
    std::snprintf(info->operatingSystem, sizeof info->operatingSystem, "%s", "Windows");
    return CB_STATUS_SUCCESS;
}

extern "C" uint64_t CB_CALL CbPlatform_QuerySystemTime(void) {
    FILETIME now{};
    GetSystemTimePreciseAsFileTime(&now);
    return (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
}

extern "C" uint64_t CB_CALL CbPlatform_QueryMonotonicTime(void) {
    LARGE_INTEGER frequency{};
    LARGE_INTEGER counter{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    const uint64_t ticks = static_cast<uint64_t>(counter.QuadPart);
    const uint64_t perSecond = static_cast<uint64_t>(frequency.QuadPart);
    return (ticks / perSecond) * 10'000'000ULL + (ticks % perSecond) * 10'000'000ULL / perSecond;
}

extern "C" void CB_CALL CbPlatform_DebugPrint(const char* text) {
    if (text == nullptr) {
        return;
    }
    OutputDebugStringA(text);
    OutputDebugStringA("\n");
    std::fputs(text, stderr);
    std::fputc('\n', stderr);
}
