// Formats.Windows.dll's PE tests: small PE32 and PE32+ files made here (.text and .rdata, three exports: one at the entry
// point, one named, one forwarded), opened through Core, and damaged copies of them.
#include "CbCore.h"
#include "CbFormatsWindows.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "PeTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

struct FileBuilder {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x600, 0);
    void Put(std::size_t at, std::uint64_t value, int width) {
        for (int i = 0; i < width; ++i) {
            bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }
    }
    void PutText(std::size_t at, const char* text) { std::memcpy(&bytes[at], text, std::strlen(text)); }
};

constexpr std::uint64_t ImageBase = 0x140000000;

// .text (RVA 1000h, file 200h) and .rdata (RVA 2000h, file 400h), which holds the export directory.
std::vector<std::uint8_t> MakePeFile(bool is64Bit) {
    FileBuilder file;
    file.PutText(0, "MZ");
    file.Put(0x3C, 0x40, 4);
    file.PutText(0x40, "PE");
    file.Put(0x44, is64Bit ? 0x8664 : 0x14C, 2);
    file.Put(0x46, 2, 2);                                 // sections
    std::size_t optionalSize = is64Bit ? 0xF0 : 0xE0;
    file.Put(0x54, optionalSize, 2);
    const std::size_t optional = 0x58;
    file.Put(optional, is64Bit ? 0x20B : 0x10B, 2);
    file.Put(optional + 16, 0x1010, 4);                   // entry point
    file.Put(optional + (is64Bit ? 24 : 28), is64Bit ? ImageBase : 0x400000, is64Bit ? 8 : 4);
    std::size_t directories = optional + (is64Bit ? 112 : 96);
    file.Put(directories - 4, 16, 4);
    file.Put(directories, 0x2000, 4);                     // exports
    file.Put(directories + 4, 0x100, 4);
    std::size_t sections = optional + optionalSize;
    file.PutText(sections, ".text");
    file.Put(sections + 8, 0x100, 4);
    file.Put(sections + 12, 0x1000, 4);
    file.Put(sections + 16, 0x200, 4);
    file.Put(sections + 20, 0x200, 4);
    file.Put(sections + 36, 0x60000020, 4);
    file.PutText(sections + 40, ".rdata");
    file.Put(sections + 48, 0x100, 4);
    file.Put(sections + 52, 0x2000, 4);
    file.Put(sections + 56, 0x200, 4);
    file.Put(sections + 60, 0x400, 4);
    file.Put(sections + 76, 0x40000040, 4);
    const std::size_t exports = 0x400;                    // RVA 2000h
    file.Put(exports + 12, 0x2050, 4);                    // the DLL's name
    file.Put(exports + 16, 5, 4);                         // ordinal base
    file.Put(exports + 20, 3, 4);
    file.Put(exports + 24, 1, 4);
    file.Put(exports + 28, 0x2028, 4);
    file.Put(exports + 32, 0x2034, 4);
    file.Put(exports + 36, 0x2038, 4);
    file.Put(0x428, 0x1010, 4);                           // @5: the entry point
    file.Put(0x42C, 0x1020, 4);                           // @6: "Exported"
    file.Put(0x430, 0x2060, 4);                           // @7: forwarded to OTHER.Fn
    file.Put(0x434, 0x2070, 4);
    file.Put(0x438, 1, 2);
    file.PutText(0x450, "TEST.dll");
    file.PutText(0x460, "OTHER.Fn");
    file.PutText(0x470, "Exported");
    for (unsigned i = 0; i < 0x100; ++i) {
        file.bytes[0x200 + i] = static_cast<std::uint8_t>(i);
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
    std::vector<std::uint8_t> file = MakePeFile(false);
    uint32_t confidence = 0;
    EXPECT(dispatch.Probe(file.data(), file.size(), &confidence) == CB_STATUS_SUCCESS && confidence == 100);
    file[0x40] = 'N';   // an NE header where the PE one was: the family's other format claims it
    file[0x41] = 'E';
    EXPECT(dispatch.Probe(file.data(), file.size(), &confidence) == CB_STATUS_SUCCESS && confidence == 100);
    file[0x40] = 'X';   // neither
    EXPECT(dispatch.Probe(file.data(), file.size(), &confidence) == CB_STATUS_SUCCESS && confidence == 0);
}

void TestImage(CbHandle module, bool is64Bit) {
    const std::uint64_t base = is64Bit ? ImageBase : 0x400000;
    CbImageInfo image{};
    image.size = sizeof image;
    EXPECT(CbCore_QueryImage(module, &image) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(image.format, "PE") == 0 && std::strcmp(image.moduleName, "TEST.dll") == 0);
    EXPECT(std::strcmp(image.machine, is64Bit ? "x64" : "x86") == 0);
    EXPECT(image.addressBits == (is64Bit ? 64u : 32u) && image.imageBase == base);
    EXPECT(image.entryPoint == base + 0x1010 && image.sectionCount == 2 && image.functionCount == 2);

    CbSectionInfo section{};
    section.size = sizeof section;
    EXPECT(CbCore_EnumerateSections(module, 0, &section) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(section.name, ".text") == 0 && section.address == base + 0x1000);
    EXPECT(section.flags == (CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE));
    EXPECT(CbCore_EnumerateSections(module, 1, &section) == CB_STATUS_SUCCESS);
    EXPECT(section.flags == (CB_SECTION_DATA | CB_SECTION_READABLE) && section.fileOffset == 0x400);
    EXPECT(CbCore_EnumerateSections(module, 2, &section) == CB_STATUS_NO_MORE_ENTRIES);

    std::uint8_t bytes[4] = {};
    size_t read = 0;
    EXPECT(CbCore_ReadImage(module, base + 0x1010, bytes, 4, &read) == CB_STATUS_SUCCESS && read == 4);
    EXPECT(bytes[0] == 0x10 && bytes[3] == 0x13);
    EXPECT(CbCore_ReadImage(module, base + 0x11FE, bytes, 4, &read) == CB_STATUS_SUCCESS && read == 2);
    EXPECT(CbCore_ReadImage(module, base + 0x5000, bytes, 4, &read) == CB_STATUS_SUCCESS && read == 0);

    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(function.address == base + 0x1010 && function.ordinal == 5 && function.name[0] == '\0');
    EXPECT(function.flags == (CB_FUNCTION_ENTRY_POINT | CB_FUNCTION_EXPORTED));
    EXPECT(CbCore_EnumerateFunctions(module, 1, &function) == CB_STATUS_SUCCESS);
    EXPECT(function.address == base + 0x1020 && function.ordinal == 6 && std::strcmp(function.name, "Exported") == 0);
    EXPECT(CbCore_EnumerateFunctions(module, 2, &function) == CB_STATUS_NO_MORE_ENTRIES);
}

void TestThroughCore() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsWindows_DriverEntry) == CB_STATUS_SUCCESS);
    for (bool is64Bit : {false, true}) {
        WriteFile("PeTest.dll", MakePeFile(is64Bit));
        CbHandle module = CB_INVALID_HANDLE;
        EXPECT(CbCore_OpenImage("PeTest.dll", 0, &module) == CB_STATUS_SUCCESS);
        TestImage(module, is64Bit);
        CbCore_CloseHandle(module);
    }
    std::vector<std::uint8_t> file = MakePeFile(false);
    file[0x46] = 200;  // more sections than a PE file may have
    WriteFile("PeTest.dll", file);
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("PeTest.dll", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::vector<std::uint8_t> truncated(file.begin(), file.begin() + 0x150);  // the section table cut short
    truncated[0x46] = 2;
    WriteFile("PeTest.dll", truncated);
    EXPECT(CbCore_OpenImage("PeTest.dll", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("PeTest.dll");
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
    std::printf("Formats.Windows.dll (PE): all tests passed\n");
    return 0;
}
