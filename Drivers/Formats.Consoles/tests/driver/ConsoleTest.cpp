// Formats.Consoles.dll's tests: an NROM NES cartridge and a Game Boy cartridge made here, opened through Core, and a
// file that is neither.
#include "CbCore.h"
#include "CbFormatsConsoles.h"

#include "formats/gb.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "ConsoleTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

void Write(const char* path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// 16 KB of PRG (seen at $8000 and $C000), no CHR: LDA #$2A at $C000, the vectors at $FFFA (NMI $C010, reset $C000,
// IRQ $C020).
std::vector<std::uint8_t> MakeNes() {
    std::vector<std::uint8_t> file(16 + 0x4000, 0);
    std::memcpy(file.data(), "NES\x1A", 4);
    file[4] = 1;   // one 16 KB PRG unit
    file[16] = 0xA9;
    file[17] = 0x2A;
    const std::size_t vectors = 16 + 0x3FFA;
    const std::uint16_t words[3] = {0xC010, 0xC000, 0xC020};
    for (int i = 0; i < 3; ++i) {
        file[vectors + 2 * i] = static_cast<std::uint8_t>(words[i]);
        file[vectors + 2 * i + 1] = static_cast<std::uint8_t>(words[i] >> 8);
    }
    return file;
}

// 32 KB, Nintendo's logo, title "CBTEST", NOP; JP $0150 at the entry, code at the VBlank vector.
std::vector<std::uint8_t> MakeGameBoy() {
    std::vector<std::uint8_t> file(0x8000, 0xFF);
    std::memcpy(&file[0x104], cb::formats::gb::kLogo.data(), cb::formats::gb::kLogo.size());
    std::memset(&file[0x134], 0, 0x1C);
    std::memcpy(&file[0x134], "CBTEST", 6);
    const std::uint8_t entry[] = {0x00, 0xC3, 0x50, 0x01};
    std::memcpy(&file[0x100], entry, sizeof entry);
    file[0x40] = 0xC9;   // RET at the VBlank vector: code
    std::uint8_t sum = 0;
    for (int i = 0x134; i <= 0x14C; ++i) {
        sum = static_cast<std::uint8_t>(sum - file[i] - 1);
    }
    file[0x14D] = sum;
    return file;
}

void TestNes() {
    Write("ConsoleTest.nes", MakeNes());
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("ConsoleTest.nes", 0, &module) == CB_STATUS_SUCCESS);
    CbImageInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryImage(module, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.format, "NES") == 0 && std::strcmp(info.machine, "6502") == 0 && info.addressBits == 16);
    EXPECT(info.entryPoint == 0xC000 && info.sectionCount == 2 && info.functionCount == 3);
    std::uint8_t bytes[2] = {};
    std::size_t read = 0;
    EXPECT(CbCore_ReadImage(module, 0xC000, bytes, 2, &read) == CB_STATUS_SUCCESS && read == 2);
    EXPECT(bytes[0] == 0xA9 && bytes[1] == 0x2A);
    EXPECT(CbCore_ReadImage(module, 0x8000, bytes, 2, &read) == CB_STATUS_SUCCESS && read == 2 && bytes[0] == 0xA9);   // the mirror
    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(function.name, "reset") == 0 && function.address == 0xC000 && (function.flags & CB_FUNCTION_ENTRY_POINT) != 0);
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("ConsoleTest.nes");
}

void TestGameBoy() {
    Write("ConsoleTest.gb", MakeGameBoy());
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("ConsoleTest.gb", 0, &module) == CB_STATUS_SUCCESS);
    CbImageInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryImage(module, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.format, "GB") == 0 && std::strcmp(info.machine, "SM83") == 0);
    EXPECT(std::strcmp(info.moduleName, "CBTEST") == 0 && info.entryPoint == 0x100 && info.sectionCount == 2);
    EXPECT(info.functionCount == 2);   // the entry and the VBlank vector (the others are $FF)
    std::uint8_t bytes[4] = {};
    std::size_t read = 0;
    EXPECT(CbCore_ReadImage(module, 0x101, bytes, 3, &read) == CB_STATUS_SUCCESS && read == 3 && bytes[0] == 0xC3);
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("ConsoleTest.gb");
}

void TestNeither() {
    Write("ConsoleTest.bin", std::vector<std::uint8_t>(0x1000, 0x55));
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("ConsoleTest.bin", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("ConsoleTest.bin");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsConsoles_DriverEntry) == CB_STATUS_SUCCESS);
    TestNes();
    TestGameBoy();
    TestNeither();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Consoles.dll: all tests passed\n");
    return 0;
}
