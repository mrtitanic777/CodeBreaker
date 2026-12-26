// Core.dll's driver tests: a test driver for a made-up format ("TEST" magic), registered in-process, opening a
// file as a module and answering the requests Core routes to it.
#include "CbCore.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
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

// A volume driver: a file that starts "TESTVOL" holds two volumes, each with a folder "DIR" and a file "DIR/A.TXT"
// holding the volume's number and the rest of the file's first line.
struct TestVolume {
    uint32_t number;
    std::string text;
};

CbStatus CB_CALL ProbeVolume(const char*, const uint8_t* head, size_t headSize, uint64_t, uint32_t* confidence) {
    *confidence = headSize >= 7 && std::memcmp(head, "TESTVOL", 7) == 0 ? 100 : 0;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL OpenVolume(const char* path, uint32_t index, CbDriverVolume* volume) {
    if (index >= 2) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    std::ifstream file(path, std::ios::binary);
    std::string line;
    std::getline(file, line);
    *volume = reinterpret_cast<CbDriverVolume>(new TestVolume{index, std::to_string(index) + line.substr(7)});
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL QueryVolume(CbDriverVolume volume, CbVolumeInfo* info) {
    info->entryCount = 2;
    std::snprintf(info->kind, sizeof info->kind, "test");
    std::snprintf(info->label, sizeof info->label, "VOLUME%u", static_cast<unsigned>(reinterpret_cast<TestVolume*>(volume)->number));
    info->where[0] = '\0';
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ListEntries(CbDriverVolume volume, uint32_t index, CbEntryInfo* entry) {
    if (index >= 2) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    entry->flags = index == 0 ? CB_ENTRY_DIRECTORY : 0;
    entry->fileSize = index == 0 ? 0 : reinterpret_cast<TestVolume*>(volume)->text.size();
    std::snprintf(entry->path, sizeof entry->path, index == 0 ? "DIR" : "DIR/A.TXT");
    entry->when[0] = '\0';
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL ReadEntry(CbDriverVolume volume, uint32_t index, uint64_t offset, void* buffer, size_t size,
                           size_t* bytesRead) {
    const std::string& text = reinterpret_cast<TestVolume*>(volume)->text;
    if (index != 1 || offset >= text.size()) {
        *bytesRead = 0;
        return index < 2 ? CB_STATUS_SUCCESS : CB_STATUS_NO_MORE_ENTRIES;
    }
    *bytesRead = std::min<size_t>(size, text.size() - static_cast<size_t>(offset));
    std::memcpy(buffer, text.data() + offset, *bytesRead);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CloseVolume(CbDriverVolume volume) {
    delete reinterpret_cast<TestVolume*>(volume);
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL VolumeDriverEntry(CbDriverDispatch* dispatch) {
    dispatch->version = CB_DRIVER_VERSION;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Test.Volumes.dll");
    dispatch->ProbeVolume = ProbeVolume;
    dispatch->OpenVolume = OpenVolume;
    dispatch->QueryVolume = QueryVolume;
    dispatch->ListEntries = ListEntries;
    dispatch->ReadEntry = ReadEntry;
    dispatch->CloseVolume = CloseVolume;
    return CB_STATUS_SUCCESS;
}

// Half of the volume requests: refused.
CbStatus CB_CALL HalfVolumeEntry(CbDriverDispatch* dispatch) {
    VolumeDriverEntry(dispatch);
    std::snprintf(dispatch->name, sizeof dispatch->name, "Test.Half.dll");
    dispatch->ReadEntry = nullptr;
    return CB_STATUS_SUCCESS;
}

// A version-2 driver (images only) is still loaded; whatever it left past its table is not taken as volume requests.
CbStatus CB_CALL VersionTwoEntry(CbDriverDispatch* dispatch) {
    TestDriverEntry(dispatch);
    dispatch->version = 2;
    std::snprintf(dispatch->name, sizeof dispatch->name, "Test.Old.dll");
    dispatch->ProbeVolume = ProbeVolume;   // (a stray pointer an old driver could never have meant)
    return CB_STATUS_SUCCESS;
}

void WriteFile(const char* path, const char* text) {
    std::ofstream(path, std::ios::binary) << text;
}

void TestVolumes() {
    EXPECT(IoRegisterDriver(VolumeDriverEntry) == CB_STATUS_SUCCESS);
    EXPECT(IoRegisterDriver(HalfVolumeEntry) == CB_STATUS_INVALID_PARAMETER);
    // (registered at all only because its stray ProbeVolume was dropped: half a set of volume requests is refused)
    EXPECT(IoRegisterDriver(VersionTwoEntry) == CB_STATUS_SUCCESS);
    WriteFile("DriverTest.volume", "TESTVOL-text\nmore");
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(IoOpenVolume("DriverTest.volume", 0, 0, &volume) == CB_STATUS_SUCCESS);
    CbVolumeInfo info{};
    info.size = sizeof info;
    EXPECT(IoQueryVolume(volume, &info) == CB_STATUS_SUCCESS);
    EXPECT(info.entryCount == 2 && std::strcmp(info.kind, "test") == 0 && std::strcmp(info.label, "VOLUME0") == 0);
    CbEntryInfo entry{};
    entry.size = sizeof entry;
    EXPECT(IoEnumerateEntries(volume, 0, &entry) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(entry.path, "DIR") == 0 && (entry.flags & CB_ENTRY_DIRECTORY) != 0);
    EXPECT(IoEnumerateEntries(volume, 1, &entry) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(entry.path, "DIR/A.TXT") == 0 && entry.fileSize == 6);
    EXPECT(IoEnumerateEntries(volume, 2, &entry) == CB_STATUS_NO_MORE_ENTRIES);
    char text[16] = {};
    size_t read = 0;
    EXPECT(IoReadEntry(volume, 1, 1, text, sizeof text, &read) == CB_STATUS_SUCCESS && read == 5);
    EXPECT(std::memcmp(text, "-text", 5) == 0);
    CbObjectInfo object{};
    object.size = sizeof object;
    EXPECT(ObQueryObjectByPath("\\Volumes\\DriverTest.volume", &object) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(object.typeName, CB_OBJECT_TYPE_VOLUME) == 0);
    // a volume handle is not a module's, nor a module's a volume's
    CbImageInfo image{};
    image.size = sizeof image;
    EXPECT(IoQueryImage(volume, &image) == CB_STATUS_OBJECT_TYPE_MISMATCH);

    char driver[64] = {};
    size_t required = 0;
    EXPECT(IoQueryDriverName(volume, driver, sizeof driver, &required) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(driver, "Test.Volumes.dll") == 0);

    CbHandle second = CB_INVALID_HANDLE;
    EXPECT(IoOpenVolume("DriverTest.volume", 1, 0, &second) == CB_STATUS_SUCCESS);
    EXPECT(IoQueryVolume(second, &info) == CB_STATUS_SUCCESS && std::strcmp(info.label, "VOLUME1") == 0);
    EXPECT(ObQueryObjectByPath("\\Volumes\\DriverTest.volume:1", &object) == CB_STATUS_SUCCESS);
    CbHandle third = CB_INVALID_HANDLE;
    EXPECT(IoOpenVolume("DriverTest.volume", 2, 0, &third) == CB_STATUS_NO_MORE_ENTRIES);
    EXPECT(ObCloseHandle(second) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(volume) == CB_STATUS_SUCCESS);
    // closed: gone from the namespace
    EXPECT(ObQueryObjectByPath("\\Volumes\\DriverTest.volume", &object) == CB_STATUS_OBJECT_NAME_NOT_FOUND);

    // a file no volume driver claims (an image driver's file is not a volume)
    WriteFile("DriverTest.novolume", "TEST-image-bytes");
    EXPECT(IoOpenVolume("DriverTest.novolume", 0, 0, &volume) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("DriverTest.volume");
    std::remove("DriverTest.novolume");
}

void TestRegistration() {
    EXPECT(IoRegisterDriver(TestDriverEntry) == CB_STATUS_SUCCESS);
    EXPECT(IoRegisterDriver(TestDriverEntry) == CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(IoRegisterDriver(WrongVersionEntry) == CB_STATUS_REVISION_MISMATCH);
    CbObjectInfo info{};
    info.size = sizeof info;
    EXPECT(ObQueryObjectByPath("\\Drivers\\Test.Driver.dll", &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.typeName, CB_OBJECT_TYPE_DRIVER) == 0);
    // Platform.dll is a DLL but not a driver: it has no CbPlatform_DriverEntry.
    const bool windows = std::filesystem::path::preferred_separator == '\\';
    EXPECT(IoLoadDriver(windows ? "Platform.dll" : "Platform.so") == CB_STATUS_SYMBOL_NOT_FOUND);
    EXPECT(IoLoadDriver("NoSuchDriver.dll") == CB_STATUS_FILE_NOT_FOUND);
}

void TestOpenImage() {
    WriteFile("DriverTest.image", "TEST-image-bytes");
    WriteFile("DriverTest.other", "not a known format");
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(IoOpenImage("DriverTest.other", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    EXPECT(IoOpenImage("DriverTest.missing", 0, &module) == CB_STATUS_FILE_NOT_FOUND);
    EXPECT(IoOpenImage("DriverTest.image", 0, &module) == CB_STATUS_SUCCESS);

    CbImageInfo image{};
    image.size = sizeof image;
    EXPECT(IoQueryImage(module, &image) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(image.format, "TEST") == 0 && image.entryPoint == 0x1004);
    CbSectionInfo section{};
    section.size = sizeof section;
    EXPECT(IoEnumerateSections(module, 0, &section) == CB_STATUS_SUCCESS && section.fileSize == 16);
    EXPECT(IoEnumerateSections(module, 1, &section) == CB_STATUS_NO_MORE_ENTRIES);
    char bytes[8] = {};
    size_t read = 0;
    EXPECT(IoReadImage(module, 0x1005, bytes, 5, &read) == CB_STATUS_SUCCESS && read == 5);
    EXPECT(std::memcmp(bytes, "image", 5) == 0);
    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(IoEnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(function.name, "start") == 0 && function.address == 0x1004);
    CbImportInfo import{};   // a driver without the version-2 requests
    import.size = sizeof import;
    EXPECT(IoEnumerateImports(module, 0, &import) == CB_STATUS_NOT_IMPLEMENTED);
    CbRelocationInfo relocation{};
    relocation.size = sizeof relocation;
    EXPECT(IoEnumerateRelocations(module, 0, &relocation) == CB_STATUS_NOT_IMPLEMENTED);
    CbResourceInfo resource{};
    resource.size = sizeof resource;
    EXPECT(IoEnumerateResources(module, 0, &resource) == CB_STATUS_NOT_IMPLEMENTED);

    CbObjectInfo info{};
    info.size = sizeof info;
    EXPECT(ObQueryObjectByPath("\\Modules\\DriverTest.image", &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.typeName, CB_OBJECT_TYPE_MODULE) == 0);
    CbHandle root = CB_INVALID_HANDLE;
    EXPECT(ObOpenObject("\\", &root) == CB_STATUS_SUCCESS);
    EXPECT(IoQueryImage(root, &image) == CB_STATUS_OBJECT_TYPE_MISMATCH);
    ObCloseHandle(root);

    char driver[64] = {};
    size_t required = 0;
    EXPECT(IoQueryDriverName(module, driver, 4, &required) == CB_STATUS_BUFFER_TOO_SMALL && required == 16);
    EXPECT(IoQueryDriverName(module, driver, sizeof driver, &required) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(driver, "Test.Driver.dll") == 0);
    // a second file of that name: refused, or given a name of its own; the same from memory
    CbHandle twin = CB_INVALID_HANDLE;
    EXPECT(IoOpenImage("DriverTest.image", 0, &twin) == CB_STATUS_OBJECT_NAME_COLLISION);
    EXPECT(IoOpenImage("DriverTest.image", CB_OBJECT_UNIQUE_NAME, &twin) == CB_STATUS_SUCCESS);
    CbHandle fromMemory = CB_INVALID_HANDLE;
    EXPECT(IoOpenImageBytes("folder/DriverTest.image", "TEST-memory", 11, CB_OBJECT_UNIQUE_NAME, &fromMemory) == CB_STATUS_SUCCESS);
    EXPECT(ObQueryObjectByPath("\\Modules\\DriverTest.image~2", &info) == CB_STATUS_SUCCESS);
    EXPECT(ObQueryObjectByPath("\\Modules\\DriverTest.image~3", &info) == CB_STATUS_SUCCESS);
    EXPECT(IoEnumerateSections(fromMemory, 0, &section) == CB_STATUS_SUCCESS && section.fileSize == 11);
    EXPECT(IoOpenImageBytes("empty", nullptr, 0, 0, &fromMemory) == CB_STATUS_INVALID_IMAGE_FORMAT);
    EXPECT(IoOpenImageBytes("empty", nullptr, 4, 0, &fromMemory) == CB_STATUS_INVALID_PARAMETER);
    closedImages = 0;
    EXPECT(ObCloseHandle(twin) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(fromMemory) == CB_STATUS_SUCCESS);
    EXPECT(closedImages == 2);
    closedImages = 0;

    EXPECT(ObCloseHandle(module) == CB_STATUS_SUCCESS);
    EXPECT(closedImages == 1);
    EXPECT(ObQueryObjectByPath("\\Modules\\DriverTest.image", &info) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    std::remove("DriverTest.image");
    std::remove("DriverTest.other");
}

}  // namespace

int RunDriverTests() {
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    TestRegistration();
    TestOpenImage();
    TestVolumes();
    // A permanent module stays until shutdown, which closes it in its driver.
    WriteFile("DriverTest.image", "TEST-kept");
    CbHandle kept = CB_INVALID_HANDLE;
    EXPECT(IoOpenImage("DriverTest.image", CB_OBJECT_PERMANENT, &kept) == CB_STATUS_SUCCESS);
    ObCloseHandle(kept);
    EXPECT(closedImages == 1);
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    EXPECT(closedImages == 2);
    std::remove("DriverTest.image");
    return failures;
}
