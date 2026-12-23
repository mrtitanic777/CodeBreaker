// Which build of CodeBreaker a computer runs.
#include "ProgramChoice.h"

#include <cstring>

namespace {

constexpr uint32_t FirstWindows11Build = 22000;

bool IsAtLeast(const CbPlatformInfo& computer, uint32_t major, uint32_t minor) {
    return computer.systemMajor > major || (computer.systemMajor == major && computer.systemMinor >= minor);
}

// The 64-bit build uses functions of Windows 10. Windows on ARM runs x64 programs from Windows 11 on.
bool Runs64BitBuild(const CbPlatformInfo& computer) {
    if (computer.nativeBits != 64 || !IsAtLeast(computer, 10, 0)) {
        return false;
    }
    return std::strcmp(computer.processor, "arm64") != 0 || computer.systemBuild >= FirstWindows11Build;
}

}  // namespace

extern "C" CbProgramChoice ChooseProgram(const CbPlatformInfo* computer) {
    if (Runs64BitBuild(*computer)) {
        return {"win64", "win32", 1};
    }
    if (IsAtLeast(*computer, 5, 1)) {
        return {"win32", nullptr, IsAtLeast(*computer, 10, 0) ? 1 : 0};  // the window needs Windows 10
    }
    return {nullptr, nullptr, 0};
}

extern "C" const char* GetWindowsName(const CbPlatformInfo* computer) {
    struct KnownWindows {
        uint32_t major;
        uint32_t minor;
        const char* name;
    };
    static constexpr KnownWindows Known[] = {{5, 0, "Windows 2000"}, {5, 1, "Windows XP"},  {5, 2, "Windows XP x64 or Server 2003"},
                                             {6, 0, "Windows Vista"}, {6, 1, "Windows 7"},  {6, 2, "Windows 8"},
                                             {6, 3, "Windows 8.1"}};
    for (const KnownWindows& windows : Known) {
        if (computer->systemMajor == windows.major && computer->systemMinor == windows.minor) {
            return windows.name;
        }
    }
    if (computer->systemMajor == 10) {
        return computer->systemBuild >= FirstWindows11Build ? "Windows 11" : "Windows 10";
    }
    return computer->systemMajor > 10 ? "a newer Windows" : "an older Windows";
}
