// Formats.Xbox.dll's tests: the made-up Xbox 360 title of formats/xex_test_image.hpp (a PowerPC image in an
// unencrypted XEX2), opened through Core: its image, sections, entry point, the xboxkrnl.exe import and the SPA
// resource; and a damaged copy.
#include "CbCore.h"
#include "CbFormatsXbox.h"

#include "formats/xex_test_image.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "XexTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

namespace test = cb::formats::xex_test;

void Write(const char* path, const cb::Bytes& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void TestTitle() {
    Write("XexTest.xex", test::xex());
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("XexTest.xex", 0, &module) == CB_STATUS_SUCCESS);
    CbImageInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryImage(module, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.format, "XEX") == 0 && std::strcmp(info.machine, "PowerPC") == 0 && info.addressBits == 32);
    EXPECT(info.imageBase == test::kBase && info.entryPoint == test::kEntry);
    EXPECT(std::strcmp(info.moduleName, "43420001") == 0);   // the title ID

    CbSectionInfo section{};
    section.size = sizeof section;
    EXPECT(CbCore_EnumerateSections(module, 0, &section) == CB_STATUS_SUCCESS);
    EXPECT(section.address >= test::kBase && section.memorySize > 0);

    std::uint8_t word[4] = {};
    std::size_t read = 0;
    EXPECT(CbCore_ReadImage(module, test::kEntry, word, 4, &read) == CB_STATUS_SUCCESS && read == 4);
    EXPECT(word[0] == 0x7D && word[1] == 0x88 && word[2] == 0x02 && word[3] == 0xA6);   // mflr r12, big-endian

    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(function.address == test::kEntry && (function.flags & CB_FUNCTION_ENTRY_POINT) != 0);

    CbImportInfo import{};
    import.size = sizeof import;
    EXPECT(CbCore_EnumerateImports(module, 0, &import) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(import.module, "xboxkrnl.exe") == 0 && import.ordinal == test::kOrdinal);
    EXPECT((import.flags & CB_IMPORT_BY_ORDINAL) != 0 && import.address == test::kSlot);

    CbResourceInfo resource{};
    resource.size = sizeof resource;
    EXPECT(CbCore_EnumerateResources(module, 0, &resource) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(resource.name, "43420001") == 0 && resource.address == test::kSpa);

    CbRelocationInfo relocation{};
    relocation.size = sizeof relocation;
    EXPECT(CbCore_EnumerateRelocations(module, 0, &relocation) == CB_STATUS_NOT_IMPLEMENTED);
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);

    cb::Bytes damaged = test::xex();
    damaged.resize(64);   // the header cut off
    Write("XexTest.damaged.xex", damaged);
    EXPECT(CbCore_OpenImage("XexTest.damaged.xex", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("XexTest.xex");
    std::remove("XexTest.damaged.xex");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsXbox_DriverEntry) == CB_STATUS_SUCCESS);
    TestTitle();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Xbox.dll: all tests passed\n");
    return 0;
}
