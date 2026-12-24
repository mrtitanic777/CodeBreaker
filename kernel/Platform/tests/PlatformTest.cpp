// Platform.dll's tests: every export, through the DLL's own import library.
#include "CbPlatform.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "PlatformTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

void TestInformation() {
    CbPlatformInfo info{};
    EXPECT(CbPlatform_GetInfo(&info) == CB_STATUS_INVALID_PARAMETER);
    info.size = sizeof info;
    EXPECT(CbPlatform_GetInfo(&info) == CB_STATUS_SUCCESS);
    EXPECT(info.pointerBits == sizeof(void*) * 8);
    EXPECT(info.processorCount >= 1);
    EXPECT(std::strlen(info.operatingSystem) > 0);
    EXPECT(info.nativeBits >= info.pointerBits);
    EXPECT(info.memoryBytes > (1u << 24));
#if defined(_WIN32)
    EXPECT(info.systemMajor >= 5 && info.systemBuild >= 2600);
    EXPECT(std::strlen(info.processor) > 0);
#endif
    // a caller built before the newer fields: only its own are written
    CbPlatformInfo older{};
    older.size = CB_PLATFORM_INFO_SIZE_1;
    EXPECT(CbPlatform_GetInfo(&older) == CB_STATUS_SUCCESS);
    EXPECT(older.processorCount >= 1 && older.nativeBits == 0 && older.memoryBytes == 0);
    EXPECT(std::strcmp(CbPlatform_GetStatusName(CB_STATUS_OBJECT_NAME_NOT_FOUND), "CB_STATUS_OBJECT_NAME_NOT_FOUND") == 0);
    EXPECT(std::strcmp(CbPlatform_GetStatusName(0x12345), "CB_STATUS_UNKNOWN") == 0);
    CbPlatform_DebugPrint("PlatformTest: CbPlatform_DebugPrint");
}

void TestTime() {
    // 2026-01-01 in 100 ns units since 1601 is about 1.34e17.
    EXPECT(CbPlatform_QuerySystemTime() > 134'000'000'000'000'000ULL);
    uint64_t first = CbPlatform_QueryMonotonicTime();
    uint64_t second = CbPlatform_QueryMonotonicTime();
    EXPECT(second >= first);
}

#if defined(_WIN32)
void TestFile() {
    const std::string path = std::string(CB_TEST_SOURCE_DIR) + "/tests/PlatformTest.cpp";
    CbPlatformFileHandle file = nullptr;
    EXPECT(CbPlatform_OpenFile((path + ".missing").c_str(), &file) == CB_STATUS_FILE_NOT_FOUND);
    EXPECT(CbPlatform_OpenFile(path.c_str(), &file) == CB_STATUS_SUCCESS);
    uint64_t size = 0;
    EXPECT(CbPlatform_GetFileSize(file, &size) == CB_STATUS_SUCCESS && size > 100);
    char buffer[9] = {};
    size_t read = 0;
    EXPECT(CbPlatform_ReadFile(file, 3, buffer, 8, &read) == CB_STATUS_SUCCESS && read == 8);
    EXPECT(std::strcmp(buffer, "Platform") == 0);
    EXPECT(CbPlatform_ReadFile(file, size + 10, buffer, 8, &read) == CB_STATUS_SUCCESS && read == 0);
    EXPECT(CbPlatform_CloseFile(file) == CB_STATUS_SUCCESS);
}

void TestModule() {
    CbPlatformModuleHandle module = nullptr;
    EXPECT(CbPlatform_LoadModule("Platform.dll", &module) == CB_STATUS_SUCCESS);
    void* address = nullptr;
    EXPECT(CbPlatform_GetModuleSymbol(module, "CbPlatform_GetInfo", &address) == CB_STATUS_SUCCESS);
    auto getInfo = reinterpret_cast<CbStatus(CB_CALL*)(CbPlatformInfo*)>(address);
    CbPlatformInfo info{};
    info.size = sizeof info;
    EXPECT(getInfo != nullptr && getInfo(&info) == CB_STATUS_SUCCESS && info.processorCount >= 1);
    EXPECT(CbPlatform_GetModuleSymbol(module, "NoSuchExport", &address) == CB_STATUS_SYMBOL_NOT_FOUND);
    EXPECT(CbPlatform_UnloadModule(module) == CB_STATUS_SUCCESS);
}

void TestFolders() {
    char folder[1024];
    size_t required = 0;
    EXPECT(CbPlatform_GetProgramFolder(folder, sizeof folder, &required) == CB_STATUS_SUCCESS);
    EXPECT(required == std::strlen(folder) + 1 && required > 3);
    EXPECT(CbPlatform_GetProgramFolder(folder, 2, &required) == CB_STATUS_BUFFER_TOO_SMALL);
    char name[256];
    EXPECT(CbPlatform_FindFiles(folder, "Platform.*", 0, name, sizeof name, &required) == CB_STATUS_SUCCESS);
    EXPECT(std::strncmp(name, "Platform.", 9) == 0);
    EXPECT(CbPlatform_FindFiles(folder, "NoSuchFile*.dll", 0, name, sizeof name, &required) ==
           CB_STATUS_NO_MORE_ENTRIES);
    const std::string tests = std::string(CB_TEST_SOURCE_DIR) + "/tests";
    EXPECT(CbPlatform_FindFiles(tests.c_str(), "*.cpp", 0, name, sizeof name, &required) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(name, "PlatformTest.cpp") == 0);
    EXPECT(CbPlatform_FindFiles(tests.c_str(), "*.cpp", 1, name, sizeof name, &required) == CB_STATUS_NO_MORE_ENTRIES);
}

void TestProgram() {
    uint32_t code = 0;
    EXPECT(CbPlatform_RunProgram("cmd.exe", "/c exit 7", 0, &code) == CB_STATUS_SUCCESS && code == 7);
    EXPECT(CbPlatform_RunProgram("CbNoSuchProgram.exe", nullptr, 0, &code) == CB_STATUS_FILE_NOT_FOUND);
    EXPECT(CbPlatform_RunProgram(nullptr, nullptr, 0, &code) == CB_STATUS_INVALID_PARAMETER);
}
#else
void TestProgram() {
    uint32_t code = 0;
    EXPECT(CbPlatform_RunProgram("x", nullptr, 0, &code) == CB_STATUS_NOT_IMPLEMENTED);
}

void TestFile() {
    CbPlatformFileHandle file = nullptr;
    uint64_t size = 0;
    size_t read = 0;
    EXPECT(CbPlatform_OpenFile("x", &file) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbPlatform_GetFileSize(file, &size) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbPlatform_ReadFile(file, 0, nullptr, 0, &read) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbPlatform_CloseFile(file) == CB_STATUS_NOT_IMPLEMENTED);
}

void TestModule() {
    CbPlatformModuleHandle module = nullptr;
    void* address = nullptr;
    EXPECT(CbPlatform_LoadModule("x", &module) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbPlatform_GetModuleSymbol(module, "x", &address) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbPlatform_UnloadModule(module) == CB_STATUS_NOT_IMPLEMENTED);
}

void TestFolders() {
    char text[8];
    size_t required = 0;
    EXPECT(CbPlatform_GetProgramFolder(text, sizeof text, &required) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbPlatform_FindFiles(".", "*", 0, text, sizeof text, &required) == CB_STATUS_NOT_IMPLEMENTED);
}
#endif

}  // namespace

int main() {
    TestInformation();
    TestTime();
    TestFile();
    TestModule();
    TestFolders();
    TestProgram();
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("Platform tests passed\n");
    return 0;
}
