// The starter's rule: every Windows from 2000 to 11, on each processor.
#include "ProgramChoice.h"

#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

struct Case {
    const char* name;
    uint32_t major, minor, build, bits;
    const char* processor;
    const char* folder;
    int window;
};

constexpr Case Cases[] = {
    {"Windows 2000", 5, 0, 2195, 32, "x86", nullptr, 0},
    {"Windows XP", 5, 1, 2600, 32, "x86", "win32", 0},
    {"Windows XP x64 or Server 2003", 5, 2, 3790, 64, "x64", "win32", 0},
    {"Windows Vista", 6, 0, 6002, 32, "x86", "win32", 0},
    {"Windows 7", 6, 1, 7601, 32, "x86", "win32", 0},
    {"Windows 7", 6, 1, 7601, 64, "x64", "win32", 0},
    {"Windows 8.1", 6, 3, 9600, 64, "x64", "win32", 0},
    {"Windows 10", 10, 0, 19045, 32, "x86", "win32", 1},
    {"Windows 10", 10, 0, 19045, 64, "x64", "win64", 1},
    {"Windows 10", 10, 0, 19045, 64, "arm64", "win32", 1},
    {"Windows 11", 10, 0, 26100, 64, "x64", "win64", 1},
    {"Windows 11", 10, 0, 26100, 64, "arm64", "win64", 1},
    {"a newer Windows", 11, 0, 30000, 64, "x64", "win64", 1},
    {"an older Windows", 4, 0, 1381, 32, "x86", nullptr, 0},
};

bool IsSame(const char* a, const char* b) {
    return a == b || (a != nullptr && b != nullptr && std::strcmp(a, b) == 0);
}

}  // namespace

int main() {
    int failures = 0;
    for (const Case& test : Cases) {
        CbPlatformInfo computer{};
        computer.systemMajor = test.major;
        computer.systemMinor = test.minor;
        computer.systemBuild = test.build;
        computer.nativeBits = test.bits;
        std::snprintf(computer.processor, sizeof computer.processor, "%s", test.processor);
        const CbProgramChoice choice = ChooseProgram(&computer);
        if (!IsSame(choice.folder, test.folder) || choice.window != test.window ||
            !IsSame(GetWindowsName(&computer), test.name)) {
            std::fprintf(stderr, "%s %s: got %s, %s, window %d\n", test.name, test.processor, GetWindowsName(&computer),
                         choice.folder == nullptr ? "nothing" : choice.folder, choice.window);
            ++failures;
        }
    }
    std::printf("%d of %d computers failed\n", failures, static_cast<int>(std::size(Cases)));
    return failures == 0 ? 0 : 1;
}
