// Formats.Consoles.dll's 8-bit and 16-bit-address console tests: a minimal cartridge or program of each console with a
// signature (Atari 7800, ColecoVision, MSX, Vectrex, Channel F, Intellivision, Amstrad CPC) made here, opened through Core.
#include "CbCore.h"
#include "CbFormatsConsoles.h"

#include "formats/intv.hpp"
#include "formats/vectrex_test_image.hpp"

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
        std::fprintf(stderr, "EightBitTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

using File = std::vector<std::uint8_t>;

void Write(const char* path, const File& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// Opens `bytes` through Core, checks the identity every console answers, and returns the handle (left open).
CbHandle Open(const char* path, const File& bytes, const char* format, const char* machine, std::uint64_t entry, CbImageInfo* info) {
    Write(path, bytes);
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage(path, 0, &module) == CB_STATUS_SUCCESS);
    *info = CbImageInfo{};
    info->size = sizeof *info;
    EXPECT(CbCore_QueryImage(module, info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info->format, format) == 0 && std::strcmp(info->machine, machine) == 0 && info->addressBits == 16);
    EXPECT(info->entryPoint == entry);
    return module;
}

// ReadImage at `address` returns `expected`.
void ExpectBytes(CbHandle module, std::uint64_t address, const File& expected) {
    File bytes(expected.size(), 0);
    std::size_t read = 0;
    EXPECT(CbCore_ReadImage(module, address, bytes.data(), bytes.size(), &read) == CB_STATUS_SUCCESS && read == expected.size());
    EXPECT(bytes == expected);
}

void ExpectFirstFunction(CbHandle module, const char* name, std::uint64_t address) {
    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(function.name, name) == 0 && function.address == address && (function.flags & CB_FUNCTION_ENTRY_POINT) != 0);
}

void Finish(CbHandle module, const char* path) {
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove(path);
}

// A header (version 3, "Test Game"), 16 KB of ROM filled $10, the vectors NMI $C010, RESET $C000, IRQ $C020 at its end.
void TestAtari7800() {
    File file(128, 0);
    file[0] = 3;
    std::memcpy(&file[1], "ATARI7800", 9);
    std::memcpy(&file[17], "Test Game", 9);
    file[51] = 0x40;   // the declared size, $4000
    file.resize(128 + 0x4000, 0x10);
    const std::size_t end = file.size();
    const std::uint16_t vectors[3] = {0xC010, 0xC000, 0xC020};
    for (int i = 0; i < 3; ++i) {
        file[end - 6 + 2 * i] = static_cast<std::uint8_t>(vectors[i]);
        file[end - 5 + 2 * i] = static_cast<std::uint8_t>(vectors[i] >> 8);
    }
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.a78", file, "A7800", "6502", 0xC000, &info);
    EXPECT(std::strcmp(info.moduleName, "Test Game") == 0 && info.sectionCount == 1 && info.functionCount == 3);
    ExpectBytes(module, 0xC000, {0x10, 0x10});
    ExpectBytes(module, 0xFFFA, {0x10, 0xC0});   // the NMI vector, where the CPU reads it
    ExpectFirstFunction(module, "reset", 0xC000);
    Finish(module, "EightBitTest.a78");
}

// 16 KB: $55 $AA, the start at $8040, a JP in the RST $10 vector, RETN as the NMI, a title.
void TestColecoVision() {
    File file(0x4000, 0);
    file[0] = 0x55;
    file[1] = 0xAA;
    file[0x0A] = 0x40;
    file[0x0B] = 0x80;
    file[0x0F] = 0xC3;
    file[0x10] = 0x00;
    file[0x11] = 0x90;
    file[0x21] = 0xED;
    file[0x22] = 0x45;
    std::memcpy(&file[0x24], "DEMO/TEST/2026", 14);
    file[0x40] = 0xC9;
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.col", file, "COLECO", "Z80", 0x8040, &info);
    EXPECT(std::strcmp(info.moduleName, "DEMO/TEST/2026") == 0 && info.sectionCount == 1 && info.functionCount == 3);
    ExpectBytes(module, 0x8000, {0x55, 0xAA});
    ExpectBytes(module, 0x8040, {0xC9});
    ExpectFirstFunction(module, "start", 0x8040);
    Finish(module, "EightBitTest.col");
}

// 16 KB at $4000: "AB", INIT $4010, STATEMENT $4020.
void TestMsx() {
    File file(0x4000, 0);
    file[0] = 'A';
    file[1] = 'B';
    file[2] = 0x10;
    file[3] = 0x40;
    file[4] = 0x20;
    file[5] = 0x40;
    file[0x10] = 0xC9;
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.rom", file, "MSX", "Z80", 0x4010, &info);
    EXPECT(info.sectionCount == 1 && info.functionCount == 2);
    ExpectBytes(module, 0x4000, {'A', 'B'});
    ExpectBytes(module, 0x4010, {0xC9});
    ExpectFirstFunction(module, "init", 0x4010);
    Finish(module, "EightBitTest.rom");
}

// The test cartridge of the Vectrex reader: `g GCE 1982`, the title TEST, the program at $17.
void TestVectrex() {
    const File file = cb::formats::vectrex::test_image::cartridge();
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.vec", file, "VECTREX", "6809", 0x17, &info);
    EXPECT(std::strcmp(info.moduleName, "TEST") == 0 && info.sectionCount == 1 && info.functionCount == 1);
    ExpectBytes(module, 0x0000, {'g', ' ', 'G', 'C', 'E'});
    ExpectBytes(module, 0x17, {0xBD, 0xF1, 0x92});
    ExpectFirstFunction(module, "start", 0x17);
    Finish(module, "EightBitTest.vec");
}

// 1 KB at $0800 starting `LR 5,A` `NOP`.
void TestChannelF() {
    File file(0x400, 0xFF);
    file[0] = 0x55;
    file[1] = 0x2B;
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.chf", file, "CHF", "F8", 0x800, &info);
    EXPECT(info.sectionCount == 1 && info.functionCount == 1);
    ExpectBytes(module, 0x800, {0x55, 0x2B});
    ExpectFirstFunction(module, "start", 0x800);
    Finish(module, "EightBitTest.chf");
}

// One segment of one page at $5000: the header's third pointer is $5020, its title "TEST".
void TestIntellivision() {
    cb::formats::intv::Rom rom;
    cb::formats::intv::Segment segment;
    segment.start = 0x5000;
    segment.words.assign(256, 0);
    const std::uint16_t header[] = {0x0D, 0x50, 0x0D, 0x50, 0x20, 0x50, 0x0D, 0x50, 0x0D, 0x50, 0x12, 0x50, 0x03C0};
    std::copy(std::begin(header), std::end(header), segment.words.begin());
    const std::uint16_t title[] = {0x0F, 'T', 'E', 'S', 'T', 0};
    std::copy(std::begin(title), std::end(title), segment.words.begin() + 0x12);
    rom.segments.push_back(std::move(segment));
    const cb::Bytes serialized = rom.serialize(true);
    const File file(serialized.begin(), serialized.end());
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.int.rom", file, "INTV", "CP1610", 0x5020, &info);
    EXPECT(std::strcmp(info.moduleName, "TEST") == 0 && info.sectionCount == 1 && info.functionCount == 1);
    ExpectBytes(module, 0x5000, {0x00, 0x0D});   // the first word, high byte first
    ExpectFirstFunction(module, "start", 0x5020);
    Finish(module, "EightBitTest.int.rom");
}

// An AMSDOS binary of $20 bytes loaded at $4000, started at $4010; and a version 2 snapshot stopped at PC $4000.
void TestAmstradCpc() {
    File binary(128 + 0x20, 0);
    binary[1] = 'T';
    binary[2] = 'E';
    binary[3] = 'S';
    binary[4] = 'T';
    binary[18] = 2;       // a binary
    binary[22] = 0x40;    // load $4000
    binary[24] = 0x20;    // length $0020
    binary[26] = 0x10;    // execution address $4010
    binary[27] = 0x40;
    unsigned sum = 0;
    for (int i = 0; i < 67; ++i) {
        sum += binary[i];
    }
    binary[67] = static_cast<std::uint8_t>(sum);
    binary[68] = static_cast<std::uint8_t>(sum >> 8);
    binary[128 + 0x10] = 0xC9;
    CbImageInfo info;
    CbHandle module = Open("EightBitTest.bin", binary, "CPC", "Z80", 0x4010, &info);
    EXPECT(std::strcmp(info.moduleName, "TEST") == 0 && info.sectionCount == 1);
    ExpectBytes(module, 0x4010, {0xC9});
    ExpectFirstFunction(module, "start", 0x4010);
    Finish(module, "EightBitTest.bin");

    File snapshot(0x100 + 0x10000, 0);
    std::memcpy(snapshot.data(), "MV - SNA", 8);
    snapshot[0x10] = 2;    // version 2
    snapshot[0x23] = 0x00;
    snapshot[0x24] = 0x40;
    snapshot[0x6B] = 2;    // (the chunked version has 0 here)
    snapshot[0x100 + 0x4000] = 0xC9;
    module = Open("EightBitTest.sna", snapshot, "CPC", "Z80", 0x4000, &info);
    EXPECT(info.sectionCount == 1);
    ExpectBytes(module, 0x4000, {0xC9});
    Finish(module, "EightBitTest.sna");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsConsoles_DriverEntry) == CB_STATUS_SUCCESS);
    TestAtari7800();
    TestColecoVision();
    TestMsx();
    TestVectrex();
    TestChannelF();
    TestIntellivision();
    TestAmstradCpc();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Consoles.dll (8-bit): all tests passed\n");
    return 0;
}
