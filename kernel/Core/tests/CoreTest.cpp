// Core.dll's tests: the namespace at start, create / open / close / query by path, handles and reference counts.
#include "CbCore.h"
#include "CbVerify.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "CoreTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

CbObjectInfo Info() {
    CbObjectInfo info{};
    info.size = sizeof info;
    return info;
}

bool Exists(const char* path) {
    CbObjectInfo info = Info();
    return ObQueryObjectByPath(path, &info) == CB_STATUS_SUCCESS;
}

void TestStartAndVersion() {
    CbHandle handle = CB_INVALID_HANDLE;
    EXPECT(ObOpenObject("\\", &handle) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(KeShutdown() == CB_STATUS_NOT_INITIALIZED);
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    uint32_t version = 0;
    EXPECT(KeGetVersion(&version) == CB_STATUS_SUCCESS && version == CB_CORE_VERSION);
}

void TestStandardNamespace() {
    CbHandle root = CB_INVALID_HANDLE;
    EXPECT(ObOpenObject("\\", &root) == CB_STATUS_SUCCESS);
    const char* expected[] = {"Caches", "Drivers", "Knowledge", "Machines", "Modules", "ObjectTypes", "Programs", "Subsystems", "Volumes"};
    char name[64];
    size_t required = 0;
    for (uint32_t i = 0; i < 8; ++i) {
        EXPECT(ObEnumerateDirectory(root, i, name, sizeof name, &required) == CB_STATUS_SUCCESS);
        EXPECT(std::strcmp(name, expected[i]) == 0 && required == std::strlen(expected[i]) + 1);
    }
    EXPECT(ObEnumerateDirectory(root, 9, name, sizeof name, &required) == CB_STATUS_NO_MORE_ENTRIES);
    EXPECT(ObEnumerateDirectory(root, 0, name, 3, &required) == CB_STATUS_BUFFER_TOO_SMALL && required == 7);
    CbObjectInfo info = Info();
    EXPECT(ObQueryObject(root, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.name, "\\") == 0 && std::strcmp(info.typeName, CB_OBJECT_TYPE_DIRECTORY) == 0);
    EXPECT(info.childCount == 9 && info.handleCount == 1 && info.creationTime != 0);
    EXPECT(Exists("\\ObjectTypes\\Directory") && Exists("\\ObjectTypes\\Module") && Exists("\\ObjectTypes\\Volume"));
    EXPECT(ObQueryObjectByPath("\\ObjectTypes\\Driver", &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.typeName, CB_OBJECT_TYPE_OBJECT_TYPE) == 0);
    EXPECT(ObCloseHandle(root) == CB_STATUS_SUCCESS);
}

void TestCreateOpenClose() {
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(ObCreateObject("\\Modules\\lz32.dll", CB_OBJECT_TYPE_MODULE, 0, &module) == CB_STATUS_SUCCESS);
    EXPECT(ObCreateObject("\\Modules\\lz32.dll", CB_OBJECT_TYPE_MODULE, 0, &module) ==
           CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(ObCreateObject("\\Modules\\x\\y", CB_OBJECT_TYPE_MODULE, 0, &module) ==
           CB_STATUS_OBJECT_PATH_NOT_FOUND);
    EXPECT(ObCreateObject("\\Modules\\y", "NoSuchType", 0, &module) == CB_STATUS_OBJECT_TYPE_MISMATCH);
    EXPECT(ObCreateObject("Modules\\y", CB_OBJECT_TYPE_MODULE, 0, &module) == CB_STATUS_OBJECT_NAME_INVALID);
    EXPECT(ObCreateObject("\\Modules\\", CB_OBJECT_TYPE_MODULE, 0, &module) == CB_STATUS_OBJECT_NAME_INVALID);

    CbHandle opened = CB_INVALID_HANDLE;
    EXPECT(ObOpenObject("\\Modules\\lz32.dll", &opened) == CB_STATUS_SUCCESS && opened != module);
    CbHandle duplicate = CB_INVALID_HANDLE;
    EXPECT(ObDuplicateHandle(opened, &duplicate) == CB_STATUS_SUCCESS);
    CbObjectInfo info = Info();
    EXPECT(ObQueryObject(duplicate, &info) == CB_STATUS_SUCCESS);
    EXPECT(info.handleCount == 3 && info.referenceCount == 3 && std::strcmp(info.name, "lz32.dll") == 0);

    char path[64];
    size_t required = 0;
    EXPECT(ObQueryObjectPath(module, path, sizeof path, &required) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(path, "\\Modules\\lz32.dll") == 0 && required == std::strlen(path) + 1);

    EXPECT(ObCloseHandle(opened) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(opened) == CB_STATUS_INVALID_HANDLE);
    EXPECT(ObCloseHandle(duplicate) == CB_STATUS_SUCCESS);
    EXPECT(Exists("\\Modules\\lz32.dll"));
    EXPECT(ObCloseHandle(module) == CB_STATUS_SUCCESS);
    EXPECT(!Exists("\\Modules\\lz32.dll"));  // temporary, last handle closed
}

// A child keeps its temporary parent; the parent goes when the child does.
void TestReferenceChain() {
    CbHandle parent = CB_INVALID_HANDLE;
    CbHandle child = CB_INVALID_HANDLE;
    EXPECT(ObCreateObject("\\Modules\\a", CB_OBJECT_TYPE_MODULE, 0, &parent) == CB_STATUS_SUCCESS);
    EXPECT(ObCreateObject("\\Modules\\a\\Functions", CB_OBJECT_TYPE_DIRECTORY, CB_OBJECT_PERMANENT, &child) ==
           CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(parent) == CB_STATUS_SUCCESS);
    EXPECT(Exists("\\Modules\\a"));
    EXPECT(ObCloseHandle(child) == CB_STATUS_SUCCESS);
    EXPECT(Exists("\\Modules\\a\\Functions"));  // permanent
    EXPECT(ObOpenObject("\\Modules\\a\\Functions", &child) == CB_STATUS_SUCCESS);
    EXPECT(ObMakeTemporary(child) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(child) == CB_STATUS_SUCCESS);
    EXPECT(!Exists("\\Modules\\a\\Functions") && !Exists("\\Modules\\a"));
    CbObjectInfo info = Info();
    EXPECT(ObQueryObjectByPath("\\Modules\\a", &info) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    EXPECT(ObQueryObjectByPath("\\Nowhere\\a", &info) == CB_STATUS_OBJECT_PATH_NOT_FOUND);
}

void TestTypesAndShutdown() {
    EXPECT(ObRegisterObjectType("TestType", "Core.Tests") == CB_STATUS_SUCCESS);
    EXPECT(ObRegisterObjectType("TestType", "Core.Tests") == CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(Exists("\\ObjectTypes\\TestType"));
    CbHandle handle = CB_INVALID_HANDLE;
    EXPECT(ObCreateObject("\\Modules\\t", "TestType", CB_OBJECT_PERMANENT, &handle) == CB_STATUS_SUCCESS);
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);  // nested: the namespace stays
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS && Exists("\\Modules\\t"));
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(handle) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    EXPECT(!Exists("\\Modules\\t") && !Exists("\\ObjectTypes\\TestType"));
    EXPECT(ObCloseHandle(handle) == CB_STATUS_INVALID_HANDLE);
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
}

}  // namespace

int RunDriverTests();  // DriverTest.cpp
int RunDecompilerTests();  // DecompilerTest.cpp
int RunCacheTests();       // CacheTest.cpp
int RunKnowledgeTests();   // KnowledgeTest.cpp
int RunBuildTests();       // BuildTest.cpp
int RunEmulatorTests();    // EmulatorTest.cpp
int RunVerifyTests(const char* judge);                          // VerifyTest.cpp
int PretendJudge(const char* work, const char* folder);

int main(int count, char** arguments) {
    if (count == 4 && std::string_view(arguments[1]) == CB_JUDGE_FLAG) {
        return PretendJudge(arguments[2], arguments[3]);  // (started by VfAskJudge)
    }
    TestStartAndVersion();
    TestStandardNamespace();
    TestCreateOpenClose();
    TestReferenceChain();
    TestTypesAndShutdown();
    failures += RunDriverTests();
    failures += RunDecompilerTests();
    failures += RunCacheTests();
    failures += RunKnowledgeTests();
    failures += RunBuildTests();
    failures += RunEmulatorTests();
    failures += RunVerifyTests(arguments[0]);
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("Core tests passed\n");
    return 0;
}
