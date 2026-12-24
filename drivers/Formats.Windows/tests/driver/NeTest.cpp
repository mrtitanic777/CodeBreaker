// Formats.Windows.dll's NE tests: a small NE file made here (two segments, two exports, one named in each name table),
// opened through Core, and damaged copies of it.
#include "CbCore.h"
#include "CbFormatsWindows.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "NeTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

struct FileBuilder {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x130, 0);
    void Put8(std::size_t at, unsigned value) { bytes[at] = static_cast<std::uint8_t>(value); }
    void Put16(std::size_t at, unsigned value) {
        Put8(at, value & 0xFF);
        Put8(at + 1, value >> 8);
    }
    void Put32(std::size_t at, unsigned long value) {
        Put16(at, value & 0xFFFF);
        Put16(at + 2, value >> 16);
    }
    void PutText(std::size_t at, const char* text) { std::memcpy(&bytes[at], text, std::strlen(text)); }
};

// MZ stub; NE header at 0x40; segment table, resident names, entry table after it; non-resident names at 0xC0;
// segment 1 (code, 0x30 bytes) at 0x100; segment 2 (data, no bytes in the file, 0x100 in memory).
std::vector<std::uint8_t> MakeNeFile() {
    FileBuilder file;
    file.PutText(0, "MZ");
    file.Put32(0x3C, 0x40);
    const std::size_t ne = 0x40;
    file.PutText(ne, "NE");
    file.Put16(ne + 0x04, 0x60);        // entry table
    file.Put16(ne + 0x06, 14);
    file.Put32(ne + 0x14, 0x00010010);  // CS:IP = 1:0010
    file.Put16(ne + 0x1C, 2);           // segments
    file.Put16(ne + 0x20, 17);          // non-resident names' size
    file.Put16(ne + 0x22, 0x40);        // segment table
    file.Put16(ne + 0x26, 0x50);        // resident names
    file.Put16(ne + 0x28, 0x5F);        // module references (none)
    file.Put16(ne + 0x2A, 0x5F);        // imported names
    file.Put32(ne + 0x2C, 0xC0);        // non-resident names, from the file's start
    file.Put16(ne + 0x32, 4);           // alignment: 16 bytes
    file.Put8(ne + 0x36, 2);            // Windows
    file.Put16(ne + 0x40, 0x10);        // segment 1: at 0x100, 0x30 bytes, code
    file.Put16(ne + 0x42, 0x30);
    file.Put16(ne + 0x46, 0x30);
    file.Put16(ne + 0x4C, 0x0001);      // segment 2: data, no bytes, 0x100 in memory
    file.Put16(ne + 0x4E, 0x100);
    file.Put8(ne + 0x50, 4);            // resident: TEST (the module), Main @1
    file.PutText(ne + 0x51, "TEST");
    file.Put8(ne + 0x57, 4);
    file.PutText(ne + 0x58, "Main");
    file.Put16(ne + 0x5C, 1);
    file.Put8(ne + 0x60, 1);            // entry table: @1 fixed in segment 1 at 0010
    file.Put8(ne + 0x61, 1);
    file.Put16(ne + 0x63, 0x0010);
    file.Put8(ne + 0x65, 1);            // @2 moveable, segment 1 at 0020
    file.Put8(ne + 0x66, 0xFF);
    file.Put16(ne + 0x68, 0x3FCD);
    file.Put8(ne + 0x6A, 1);
    file.Put16(ne + 0x6B, 0x0020);
    file.Put8(0xC0, 4);                 // non-resident: the description, Second @2
    file.PutText(0xC1, "desc");
    file.Put8(0xC7, 6);
    file.PutText(0xC8, "Second");
    file.Put16(0xCE, 2);
    for (unsigned i = 0; i < 0x30; ++i) {
        file.Put8(0x100 + i, 0x90 + (i & 7));
    }
    return file.bytes;
}

void WriteFile(const char* path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                static_cast<std::streamsize>(bytes.size()));
}

void TestEntry() {
    CbDriverDispatch dispatch{};
    EXPECT(CbFormatsWindows_DriverEntry(&dispatch) == CB_STATUS_INVALID_PARAMETER);  // size not set
    dispatch.size = sizeof dispatch;
    EXPECT(CbFormatsWindows_DriverEntry(&dispatch) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(dispatch.name, "Formats.Windows.dll") == 0 && dispatch.version == CB_DRIVER_VERSION);
    std::vector<std::uint8_t> file = MakeNeFile();
    uint32_t confidence = 0;
    EXPECT(dispatch.Probe(file.data(), file.size(), &confidence) == CB_STATUS_SUCCESS && confidence == 100);
    EXPECT(dispatch.Probe(file.data(), 0x30, &confidence) == CB_STATUS_SUCCESS && confidence == 0);
}

void TestImage(CbHandle module) {
    CbImageInfo image{};
    image.size = sizeof image;
    EXPECT(CbCore_QueryImage(module, &image) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(image.format, "NE") == 0 && std::strcmp(image.moduleName, "TEST") == 0);
    EXPECT(image.addressBits == 16 && image.entryPoint == 0x10010);
    EXPECT(image.sectionCount == 2 && image.functionCount == 2);

    CbSectionInfo section{};
    section.size = sizeof section;
    EXPECT(CbCore_EnumerateSections(module, 0, &section) == CB_STATUS_SUCCESS);
    EXPECT(section.address == 0x10000 && section.fileOffset == 0x100 && section.fileSize == 0x30);
    EXPECT((section.flags & CB_SECTION_CODE) != 0 && std::strcmp(section.name, "Segment 1") == 0);
    EXPECT(CbCore_EnumerateSections(module, 1, &section) == CB_STATUS_SUCCESS);
    EXPECT((section.flags & CB_SECTION_DATA) != 0 && section.fileSize == 0 && section.memorySize == 0x100);
    EXPECT(CbCore_EnumerateSections(module, 2, &section) == CB_STATUS_NO_MORE_ENTRIES);

    std::uint8_t bytes[8] = {};
    size_t read = 0;
    EXPECT(CbCore_ReadImage(module, 0x10010, bytes, sizeof bytes, &read) == CB_STATUS_SUCCESS && read == 8);
    EXPECT(bytes[0] == 0x90 && bytes[7] == 0x97);
    EXPECT(CbCore_ReadImage(module, 0x1002C, bytes, sizeof bytes, &read) == CB_STATUS_SUCCESS && read == 4);
    EXPECT(CbCore_ReadImage(module, 0x20000, bytes, sizeof bytes, &read) == CB_STATUS_SUCCESS && read == 0);

    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(function.address == 0x10010 && function.ordinal == 1 && std::strcmp(function.name, "Main") == 0);
    EXPECT(function.flags == (CB_FUNCTION_ENTRY_POINT | CB_FUNCTION_EXPORTED));
    EXPECT(CbCore_EnumerateFunctions(module, 1, &function) == CB_STATUS_SUCCESS);
    EXPECT(function.address == 0x10020 && function.ordinal == 2 && std::strcmp(function.name, "Second") == 0);
    EXPECT(CbCore_EnumerateFunctions(module, 2, &function) == CB_STATUS_NO_MORE_ENTRIES);
}

void TestThroughCore() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsWindows_DriverEntry) == CB_STATUS_SUCCESS);
    std::vector<std::uint8_t> file = MakeNeFile();
    WriteFile("NeTest.exe", file);
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("NeTest.exe", 0, &module) == CB_STATUS_SUCCESS);
    TestImage(module);
    CbCore_CloseHandle(module);

    std::vector<std::uint8_t> truncated(file.begin(), file.begin() + 0x110);  // segment 1 cut short
    WriteFile("NeTest.exe", truncated);
    EXPECT(CbCore_OpenImage("NeTest.exe", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    file[0x40 + 0x32] = 30;  // an alignment shift no file has
    WriteFile("NeTest.exe", file);
    EXPECT(CbCore_OpenImage("NeTest.exe", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("NeTest.exe");
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
}

}  // namespace

int main() {
    TestEntry();
    TestThroughCore();
    if (failures != 0) {
        std::fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    std::printf("Formats.Windows.dll (NE): all tests passed\n");
    return 0;
}
