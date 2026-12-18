// Core.dll's driver tests: a test driver for a made-up format ("TEST" magic), registered in-process, opening a
// file as a module and answering the requests Core routes to it.
#include "CbCore.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {

int failures = 0;
int closedImages = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "DriverTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

struct TestImage {
    const uint8_t* bytes;
    size_t size;
};

CbStatus CB_CALL Probe(const uint8_t* bytes, size_t size, uint32_t* confidence) {
    *confidence = size >= 4 && std::memcmp(bytes, "TEST", 4) == 0 ? 100 : 0;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenImage(const uint8_t* bytes, size_t size, CbDriverImage* image) {
    *image = reinterpret_cast<CbDriverImage>(new TestImage{bytes, size});
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL QueryImage(CbDriverImage, CbImageInfo* info) {
    info->sectionCount = 1;
    info->functionCount = 1;
    info->addressBits = 32;
    info->entryPoint = 0x1004;
    std::snprintf(info->format, sizeof info->format, "TEST");
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListSections(CbDriverImage image, uint32_t index, CbSectionInfo* section) {
    if (index > 0) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    section->flags = CB_SECTION_CODE;
    section->address = 0x1000;
    section->fileSize = reinterpret_cast<TestImage*>(image)->size;
    std::snprintf(section->name, sizeof section->name, "all");
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ReadBytes(CbDriverImage image, uint64_t address, void* buffer, size_t size, size_t* bytesRead) {
    auto* test = reinterpret_cast<TestImage*>(image);
    if (address < 0x1000 || address - 0x1000 >= test->size) {
        *bytesRead = 0;
        return CB_STATUS_SUCCESS;
    }
    size_t offset = static_cast<size_t>(address - 0x1000);
    *bytesRead = size < test->size - offset ? size : test->size - offset;
    std::memcpy(buffer, test->bytes + offset, *bytesRead);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListFunctions(CbDriverImage, uint32_t index, CbFunctionInfo* function) {
    if (index > 0) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    function->flags = CB_FUNCTION_ENTRY_POINT;
    function->address = 0x1004;
    std::snprintf(function->name, sizeof function->name, "start");
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CloseImage(CbDriverImage image) {
    delete reinterpret_cast<TestImage*>(image);
    ++closedImages;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL TestDriverEntry(CbDriverDispatch* dispatch) {
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Test.Driver.dll");
    dispatch->Probe = Probe;
    dispatch->OpenImage = OpenImage;
    dispatch->QueryImage = QueryImage;
    dispatch->ListSections = ListSections;
    dispatch->ReadBytes = ReadBytes;
    dispatch->ListFunctions = ListFunctions;
    dispatch->CloseImage = CloseImage;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL WrongVersionEntry(CbDriverDispatch* dispatch) {
    TestDriverEntry(dispatch);
    dispatch->version = CB_DRIVER_VERSION + 1;
    return CB_STATUS_SUCCESS;
}

void WriteFile(const char* path, const char* text) {
    std::ofstream(path, std::ios::binary) << text;
}

void TestRegistration() {
    EXPECT(CbCore_RegisterDriver(TestDriverEntry) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(TestDriverEntry) == CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(CbCore_RegisterDriver(WrongVersionEntry) == CB_STATUS_REVISION_MISMATCH);
    CbObjectInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryObjectByPath("\\Drivers\\Test.Driver.dll", &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.typeName, CB_OBJECT_TYPE_DRIVER) == 0);
    // Platform.dll is a DLL but not a driver: it has no CbPlatform_DriverEntry.
    EXPECT(CbCore_LoadDriver("Platform.dll") == CB_STATUS_SYMBOL_NOT_FOUND);
    EXPECT(CbCore_LoadDriver("NoSuchDriver.dll") == CB_STATUS_FILE_NOT_FOUND);
}

void TestOpenImage() {
    WriteFile("DriverTest.image", "TEST-image-bytes");
    WriteFile("DriverTest.other", "not a known format");
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("DriverTest.other", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    EXPECT(CbCore_OpenImage("DriverTest.missing", 0, &module) == CB_STATUS_FILE_NOT_FOUND);
    EXPECT(CbCore_OpenImage("DriverTest.image", 0, &module) == CB_STATUS_SUCCESS);

    CbImageInfo image{};
    image.size = sizeof image;
    EXPECT(CbCore_QueryImage(module, &image) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(image.format, "TEST") == 0 && image.entryPoint == 0x1004);
    CbSectionInfo section{};
    section.size = sizeof section;
    EXPECT(CbCore_EnumerateSections(module, 0, &section) == CB_STATUS_SUCCESS && section.fileSize == 16);
    EXPECT(CbCore_EnumerateSections(module, 1, &section) == CB_STATUS_NO_MORE_ENTRIES);
    char bytes[8] = {};
    size_t read = 0;
    EXPECT(CbCore_ReadImage(module, 0x1005, bytes, 5, &read) == CB_STATUS_SUCCESS && read == 5);
    EXPECT(std::memcmp(bytes, "image", 5) == 0);
    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(function.name, "start") == 0 && function.address == 0x1004);
    CbImportInfo import{};   // a driver without the version-2 requests
    import.size = sizeof import;
    EXPECT(CbCore_EnumerateImports(module, 0, &import) == CB_STATUS_NOT_IMPLEMENTED);
    CbRelocationInfo relocation{};
    relocation.size = sizeof relocation;
    EXPECT(CbCore_EnumerateRelocations(module, 0, &relocation) == CB_STATUS_NOT_IMPLEMENTED);
    CbResourceInfo resource{};
    resource.size = sizeof resource;
    EXPECT(CbCore_EnumerateResources(module, 0, &resource) == CB_STATUS_NOT_IMPLEMENTED);

    CbObjectInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryObjectByPath("\\Modules\\DriverTest.image", &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.typeName, CB_OBJECT_TYPE_MODULE) == 0);
    CbHandle root = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenObject("\\", &root) == CB_STATUS_SUCCESS);
    EXPECT(CbCore_QueryImage(root, &image) == CB_STATUS_OBJECT_TYPE_MISMATCH);
    CbCore_CloseHandle(root);

    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    EXPECT(closedImages == 1);
    EXPECT(CbCore_QueryObjectByPath("\\Modules\\DriverTest.image", &info) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    std::remove("DriverTest.image");
    std::remove("DriverTest.other");
}

}  // namespace

int RunDriverTests() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    TestRegistration();
    TestOpenImage();
    // A permanent module stays until shutdown, which closes it in its driver.
    WriteFile("DriverTest.image", "TEST-kept");
    CbHandle kept = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("DriverTest.image", CB_OBJECT_PERMANENT, &kept) == CB_STATUS_SUCCESS);
    CbCore_CloseHandle(kept);
    EXPECT(closedImages == 1);
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    EXPECT(closedImages == 2);
    std::remove("DriverTest.image");
    return failures;
}
