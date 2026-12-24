// Core.dll's tests: the namespace at start, create / open / close / query by path, handles and reference counts.
#include "CbCore.h"

#include <cstdio>
#include <cstring>
#include <string>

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
    return CbCore_QueryObjectByPath(path, &info) == CB_STATUS_SUCCESS;
}

void TestStartAndVersion() {
    CbHandle handle = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenObject("\\", &handle) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(CbCore_Shutdown() == CB_STATUS_NOT_INITIALIZED);
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    uint32_t version = 0;
    EXPECT(CbCore_GetVersion(&version) == CB_STATUS_SUCCESS && version == CB_CORE_VERSION);
}

void TestStandardNamespace() {
    CbHandle root = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenObject("\\", &root) == CB_STATUS_SUCCESS);
    const char* expected[] = {"Drivers", "Modules", "ObjectTypes", "Subsystems", "Volumes"};
    char name[64];
    size_t required = 0;
    for (uint32_t i = 0; i < 5; ++i) {
        EXPECT(CbCore_EnumerateDirectory(root, i, name, sizeof name, &required) == CB_STATUS_SUCCESS);
        EXPECT(std::strcmp(name, expected[i]) == 0 && required == std::strlen(expected[i]) + 1);
    }
    EXPECT(CbCore_EnumerateDirectory(root, 5, name, sizeof name, &required) == CB_STATUS_NO_MORE_ENTRIES);
    EXPECT(CbCore_EnumerateDirectory(root, 0, name, 3, &required) == CB_STATUS_BUFFER_TOO_SMALL && required == 8);
    CbObjectInfo info = Info();
    EXPECT(CbCore_QueryObject(root, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.name, "\\") == 0 && std::strcmp(info.typeName, CB_OBJECT_TYPE_DIRECTORY) == 0);
    EXPECT(info.childCount == 5 && info.handleCount == 1 && info.creationTime != 0);
    EXPECT(Exists("\\ObjectTypes\\Directory") && Exists("\\ObjectTypes\\Module") && Exists("\\ObjectTypes\\Volume"));
    EXPECT(CbCore_QueryObjectByPath("\\ObjectTypes\\Driver", &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.typeName, CB_OBJECT_TYPE_OBJECT_TYPE) == 0);
    EXPECT(CbCore_CloseHandle(root) == CB_STATUS_SUCCESS);
}

void TestCreateOpenClose() {
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_CreateObject("\\Modules\\lz32.dll", CB_OBJECT_TYPE_MODULE, 0, &module) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_CreateObject("\\Modules\\lz32.dll", CB_OBJECT_TYPE_MODULE, 0, &module) ==
           CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(CbCore_CreateObject("\\Modules\\x\\y", CB_OBJECT_TYPE_MODULE, 0, &module) ==
           CB_STATUS_OBJECT_PATH_NOT_FOUND);
    EXPECT(CbCore_CreateObject("\\Modules\\y", "NoSuchType", 0, &module) == CB_STATUS_OBJECT_TYPE_MISMATCH);
    EXPECT(CbCore_CreateObject("Modules\\y", CB_OBJECT_TYPE_MODULE, 0, &module) == CB_STATUS_OBJECT_NAME_INVALID);
    EXPECT(CbCore_CreateObject("\\Modules\\", CB_OBJECT_TYPE_MODULE, 0, &module) == CB_STATUS_OBJECT_NAME_INVALID);

    CbHandle opened = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenObject("\\Modules\\lz32.dll", &opened) == CB_STATUS_SUCCESS && opened != module);
    CbHandle duplicate = CB_INVALID_HANDLE;
    EXPECT(CbCore_DuplicateHandle(opened, &duplicate) == CB_STATUS_SUCCESS);
    CbObjectInfo info = Info();
    EXPECT(CbCore_QueryObject(duplicate, &info) == CB_STATUS_SUCCESS);
    EXPECT(info.handleCount == 3 && info.referenceCount == 3 && std::strcmp(info.name, "lz32.dll") == 0);

    char path[64];
    size_t required = 0;
    EXPECT(CbCore_QueryObjectPath(module, path, sizeof path, &required) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(path, "\\Modules\\lz32.dll") == 0 && required == std::strlen(path) + 1);

    EXPECT(CbCore_CloseHandle(opened) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_CloseHandle(opened) == CB_STATUS_INVALID_HANDLE);
    EXPECT(CbCore_CloseHandle(duplicate) == CB_STATUS_SUCCESS);
    EXPECT(Exists("\\Modules\\lz32.dll"));
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    EXPECT(!Exists("\\Modules\\lz32.dll"));  // temporary, last handle closed
}

// A child keeps its temporary parent; the parent goes when the child does.
void TestReferenceChain() {
    CbHandle parent = CB_INVALID_HANDLE;
    CbHandle child = CB_INVALID_HANDLE;
    EXPECT(CbCore_CreateObject("\\Modules\\a", CB_OBJECT_TYPE_MODULE, 0, &parent) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_CreateObject("\\Modules\\a\\Functions", CB_OBJECT_TYPE_DIRECTORY, CB_OBJECT_PERMANENT, &child) ==
           CB_STATUS_SUCCESS);
    EXPECT(CbCore_CloseHandle(parent) == CB_STATUS_SUCCESS);
    EXPECT(Exists("\\Modules\\a"));
    EXPECT(CbCore_CloseHandle(child) == CB_STATUS_SUCCESS);
    EXPECT(Exists("\\Modules\\a\\Functions"));  // permanent
    EXPECT(CbCore_OpenObject("\\Modules\\a\\Functions", &child) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_MakeTemporary(child) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_CloseHandle(child) == CB_STATUS_SUCCESS);
    EXPECT(!Exists("\\Modules\\a\\Functions") && !Exists("\\Modules\\a"));
    CbObjectInfo info = Info();
    EXPECT(CbCore_QueryObjectByPath("\\Modules\\a", &info) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    EXPECT(CbCore_QueryObjectByPath("\\Nowhere\\a", &info) == CB_STATUS_OBJECT_PATH_NOT_FOUND);
}

void TestTypesAndShutdown() {
    EXPECT(CbCore_RegisterObjectType("TestType", "Core.Tests") == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterObjectType("TestType", "Core.Tests") == CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(Exists("\\ObjectTypes\\TestType"));
    CbHandle handle = CB_INVALID_HANDLE;
    EXPECT(CbCore_CreateObject("\\Modules\\t", "TestType", CB_OBJECT_PERMANENT, &handle) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);  // nested: the namespace stays
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS && Exists("\\Modules\\t"));
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_CloseHandle(handle) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(!Exists("\\Modules\\t") && !Exists("\\ObjectTypes\\TestType"));
    EXPECT(CbCore_CloseHandle(handle) == CB_STATUS_INVALID_HANDLE);
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
}

}  // namespace

int RunDriverTests();  // DriverTest.cpp

int main() {
    TestStartAndVersion();
    TestStandardNamespace();
    TestCreateOpenClose();
    TestReferenceChain();
    TestTypesAndShutdown();
    failures += RunDriverTests();
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("Core tests passed\n");
    return 0;
}
