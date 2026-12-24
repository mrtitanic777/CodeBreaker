// Platform on Windows: information, time and debug output.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "CbPlatform.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

// A function of a system DLL every program has loaded, or null where this Windows does not have it yet.
template <typename Function>
Function FindSystemFunction(const wchar_t* module, const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(module), name)));
}

// The computer's own processor. IsWow64Process2 (Windows 10) sees through emulation: GetNativeSystemInfo tells an
// emulated program on ARM64 that the computer is the one being emulated.
WORD FindNativeMachine() {
    using IsWow64Process2Function = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    USHORT process = 0;
    USHORT native = 0;
    const auto isWow64Process2 = FindSystemFunction<IsWow64Process2Function>(L"kernel32.dll", "IsWow64Process2");
    if (isWow64Process2 != nullptr && isWow64Process2(GetCurrentProcess(), &process, &native)) {
        return native;
    }
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    return system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? IMAGE_FILE_MACHINE_AMD64
                                                                         : IMAGE_FILE_MACHINE_I386;
}

void FillVersion(CbPlatformInfo& info) {
    // RtlGetVersion: GetVersionEx tells a program without a manifest that every newer Windows is Windows 8.
    using RtlGetVersionFunction = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof version;
    const auto rtlGetVersion = FindSystemFunction<RtlGetVersionFunction>(L"ntdll.dll", "RtlGetVersion");
    if (rtlGetVersion != nullptr && rtlGetVersion(&version) == 0) {
        info.systemMajor = version.dwMajorVersion;
        info.systemMinor = version.dwMinorVersion;
        info.systemBuild = version.dwBuildNumber;
    }
}

}  // namespace

extern "C" CbStatus CB_CALL CbPlatform_GetInfo(CbPlatformInfo* info) {
    if (info == nullptr || info->size < CB_PLATFORM_INFO_SIZE_1) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    CbPlatformInfo filled{};
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    filled.size = info->size;
    filled.pointerBits = static_cast<uint32_t>(sizeof(void*) * 8);
    filled.processorCount = system.dwNumberOfProcessors;
    std::snprintf(filled.operatingSystem, sizeof filled.operatingSystem, "%s", "Windows");

    const WORD machine = FindNativeMachine();
    const bool arm64 = machine == 0xAA64;  // IMAGE_FILE_MACHINE_ARM64
    filled.nativeBits = arm64 || machine == IMAGE_FILE_MACHINE_AMD64 ? 64 : 32;
    std::snprintf(filled.processor, sizeof filled.processor, "%s",
                  arm64 ? "arm64" : machine == IMAGE_FILE_MACHINE_AMD64 ? "x64" : "x86");
    FillVersion(filled);
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof memory;
    if (GlobalMemoryStatusEx(&memory)) {
        filled.memoryBytes = memory.ullTotalPhys;
    }
    DWORD processes[2]{};
    filled.ownsConsole = GetConsoleProcessList(processes, 2) == 1 ? 1 : 0;
    std::memcpy(info, &filled, std::min<std::size_t>(info->size, sizeof filled));
    return CB_STATUS_SUCCESS;
}

extern "C" uint64_t CB_CALL CbPlatform_QuerySystemTime(void) {
    using GetTimeFunction = void(WINAPI*)(FILETIME*);
    static const auto getPreciseTime =
        FindSystemFunction<GetTimeFunction>(L"kernel32.dll", "GetSystemTimePreciseAsFileTime");  // Windows 8 and later
    FILETIME now{};
    if (getPreciseTime != nullptr) {
        getPreciseTime(&now);
    } else {
        GetSystemTimeAsFileTime(&now);
    }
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
