// Formats.Consoles.dll's Nintendo tests: a Game Boy Advance, Nintendo 64 (both byte orders), DS, 3DS, Super Nintendo
// (with and without a copier header), GameCube/Wii DOL and Switch NRO program, each made here in memory, opened through
// Core, and checked for its format, machine, entry point, sections and the bytes the CPU reads.
#include "CbCore.h"
#include "CbFormatsConsoles.h"

#include "formats/gba.hpp"
#include "formats/snes_test_image.hpp"

#include <algorithm>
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
        std::fprintf(stderr, "NintendoTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

using Image = std::vector<std::uint8_t>;

void Write(const char* path, const Image& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void PutLe32(Image& file, std::size_t at, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        file[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

void PutBe32(Image& file, std::size_t at, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        file[at + i] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
    }
}

void PutText(Image& file, std::size_t at, const char* text) {
    std::memcpy(&file[at], text, std::strlen(text));
}

// Opens `path` through Core and queries it; the caller closes the handle.
bool Open(const char* path, CbHandle* module, CbImageInfo* info) {
    *module = CB_INVALID_HANDLE;
    if (CbCore_OpenImage(path, 0, module) != CB_STATUS_SUCCESS) {
        return false;
    }
    *info = CbImageInfo{};
    info->size = sizeof *info;
    return CbCore_QueryImage(*module, info) == CB_STATUS_SUCCESS;
}

// The `count` bytes the CPU reads at `address` equal `expected`.
bool Reads(CbHandle module, std::uint64_t address, const std::vector<std::uint8_t>& expected) {
    std::vector<std::uint8_t> bytes(expected.size());
    std::size_t read = 0;
    return CbCore_ReadImage(module, address, bytes.data(), bytes.size(), &read) == CB_STATUS_SUCCESS && read == bytes.size() && bytes == expected;
}

// 512 bytes: a branch to $080000C0 at the entry, the logo, title "CBTEST", the fixed $96 and the header's complement;
// code (MOV R0,#7) at $C0.
Image MakeGba() {
    Image file(0x200, 0);
    PutLe32(file, 0, 0xEA00002E);
    std::copy(cb::formats::gba::kLogo.begin(), cb::formats::gba::kLogo.end(), file.begin() + 4);
    PutText(file, 0xA0, "CBTEST");
    file[0xB2] = 0x96;
    file[0xBD] = cb::formats::gba::header_complement(cb::ByteView(file.data(), file.size()));
    PutLe32(file, 0xC0, 0xE3A00007);
    return file;
}

void TestGba() {
    Write("NintendoTest.gba", MakeGba());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.gba", &module, &info));
    EXPECT(std::strcmp(info.format, "GBA") == 0 && std::strcmp(info.machine, "ARM7TDMI") == 0 && info.addressBits == 32);
    EXPECT(std::strcmp(info.moduleName, "CBTEST") == 0 && info.entryPoint == 0x08000000 && info.sectionCount == 1);
    EXPECT(info.functionCount == 2);   // the entry and the branch's target
    EXPECT(Reads(module, 0x080000C0, {0x07, 0x00, 0xA0, 0xE3}));
    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(CbCore_EnumerateFunctions(module, 0, &function) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(function.name, "entry") == 0 && function.address == 0x08000000 && (function.flags & CB_FUNCTION_ENTRY_POINT) != 0);
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.gba");
}

// 8 KB in .z64 order: the PI word, entry $80000400, name "CBTEST", and at $1000 (ROM) ADDIU V0,ZERO,7.
Image MakeN64() {
    Image file(0x2000, 0);
    PutBe32(file, 0x00, 0x80371240);
    PutBe32(file, 0x08, 0x80000400);
    std::fill(file.begin() + 0x20, file.begin() + 0x34, std::uint8_t{' '});
    PutText(file, 0x20, "CBTEST");
    file[0x3B] = 'N';
    file[0x3E] = 'E';
    PutBe32(file, 0x1000, 0x24020007);
    return file;
}

void TestN64() {
    Write("NintendoTest.z64", MakeN64());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.z64", &module, &info));
    EXPECT(std::strcmp(info.format, "N64") == 0 && std::strcmp(info.machine, "MIPS R4300") == 0 && info.addressBits == 32);
    EXPECT(std::strcmp(info.moduleName, "CBTEST") == 0 && info.entryPoint == 0x80000400 && info.sectionCount == 1 && info.functionCount == 1);
    EXPECT(Reads(module, 0x80000400, {0x24, 0x02, 0x00, 0x07}));
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.z64");

    // The same ROM as a .v64 (every pair of bytes swapped): still a Nintendo 64 ROM, with the same entry.
    Image swapped = MakeN64();
    for (std::size_t i = 0; i + 1 < swapped.size(); i += 2) {
        std::swap(swapped[i], swapped[i + 1]);
    }
    Write("NintendoTest.v64", swapped);
    EXPECT(Open("NintendoTest.v64", &module, &info));
    EXPECT(std::strcmp(info.format, "N64") == 0 && info.entryPoint == 0x80000400 && info.sectionCount == 1);
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.v64");
}

// 1.5 KB: title "CBTEST", the logo at $C0 and its checksum at $15C, an ARM9 program of 256 bytes at ROM $200 (loaded and
// started at $02000000) and an ARM7 one of 128 bytes at ROM $400 (loaded and started at $02380000).
Image MakeNds() {
    Image file(0x600, 0);
    PutText(file, 0x00, "CBTEST");
    PutLe32(file, 0x20, 0x200);
    PutLe32(file, 0x24, 0x02000000);
    PutLe32(file, 0x28, 0x02000000);
    PutLe32(file, 0x2C, 0x100);
    PutLe32(file, 0x30, 0x400);
    PutLe32(file, 0x34, 0x02380000);
    PutLe32(file, 0x38, 0x02380000);
    PutLe32(file, 0x3C, 0x80);
    std::copy(cb::formats::gba::kLogo.begin(), cb::formats::gba::kLogo.end(), file.begin() + 0xC0);
    file[0x15C] = 0x56;
    file[0x15D] = 0xCF;
    PutLe32(file, 0x200, 0xE3A00007);
    PutLe32(file, 0x400, 0x44332211);
    return file;
}

void TestNds() {
    Write("NintendoTest.nds", MakeNds());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.nds", &module, &info));
    EXPECT(std::strcmp(info.format, "NDS") == 0 && std::strcmp(info.machine, "ARM9") == 0 && info.addressBits == 32);
    EXPECT(std::strcmp(info.moduleName, "CBTEST") == 0 && info.entryPoint == 0x02000000 && info.sectionCount == 2 && info.functionCount == 2);
    EXPECT(Reads(module, 0x02000000, {0x07, 0x00, 0xA0, 0xE3}));
    EXPECT(Reads(module, 0x02380000, {0x11, 0x22, 0x33, 0x44}));
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.nds");
}

// A 3DSX: a 32-byte header, three relocation headers of 8 bytes (no relocations), 16 bytes of code (MOV R0,#7 first),
// 8 of read-only data, and 8 of data of which 4 are bss. 84 bytes.
Image Make3dsx() {
    Image file(84, 0);
    PutText(file, 0, "3DSX");
    file[4] = 32;
    file[6] = 8;
    PutLe32(file, 16, 16);
    PutLe32(file, 20, 8);
    PutLe32(file, 24, 8);
    PutLe32(file, 28, 4);
    PutLe32(file, 56, 0xE3A00007);
    PutLe32(file, 72, 0x55667788);   // the read-only data
    return file;
}

void Test3ds() {
    Write("NintendoTest.3dsx", Make3dsx());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.3dsx", &module, &info));
    EXPECT(std::strcmp(info.format, "3DS") == 0 && std::strcmp(info.machine, "ARM11") == 0 && info.addressBits == 32);
    EXPECT(info.entryPoint == 0x00100000 && info.sectionCount == 3 && info.functionCount == 1);
    EXPECT(Reads(module, 0x00100000, {0x07, 0x00, 0xA0, 0xE3}));
    EXPECT(Reads(module, 0x00101000, {0x88, 0x77, 0x66, 0x55}));   // the read-only data, a page on
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.3dsx");
}

void TestSnes() {
    Write("NintendoTest.sfc", cb::formats::snes_test_image::cartridge());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.sfc", &module, &info));
    EXPECT(std::strcmp(info.format, "SNES") == 0 && std::strcmp(info.machine, "65816") == 0 && info.addressBits == 24);
    EXPECT(std::strcmp(info.moduleName, "CODEBREAKER TEST") == 0 && info.entryPoint == 0x8000 && info.sectionCount == 1);
    EXPECT(info.functionCount == 5);   // reset, then the native NMI, IRQ, COP and BRK (the emulation ones repeat them)
    EXPECT(Reads(module, 0x8000, {0x78, 0x18, 0xFB}));   // SEI, CLC, XCE
    EXPECT(Reads(module, 0x8060, {0x40}));                // RTI
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.sfc");

    // Behind a 512-byte copier header the program is the same at the same addresses.
    Write("NintendoTest.smc", cb::formats::snes_test_image::cartridge(true));
    EXPECT(Open("NintendoTest.smc", &module, &info));
    EXPECT(std::strcmp(info.format, "SNES") == 0 && info.entryPoint == 0x8000);
    EXPECT(Reads(module, 0x8000, {0x78, 0x18, 0xFB}));
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.smc");
}

// A DOL: code (LI R3,1) at $80003100 from file offset $100, 16 bytes of data at $80004000, a bss area at $80005000.
Image MakeDol() {
    Image file(0x130, 0);
    PutBe32(file, 4 * 0, 0x100);          // text0: offset, address, size
    PutBe32(file, 0x48 + 4 * 0, 0x80003100);
    PutBe32(file, 0x90 + 4 * 0, 0x20);
    PutBe32(file, 4 * 7, 0x120);          // data0
    PutBe32(file, 0x48 + 4 * 7, 0x80004000);
    PutBe32(file, 0x90 + 4 * 7, 0x10);
    PutBe32(file, 0xD8, 0x80005000);
    PutBe32(file, 0xDC, 0x100);
    PutBe32(file, 0xE0, 0x80003100);
    PutBe32(file, 0x100, 0x38600001);
    std::fill(file.begin() + 0x120, file.begin() + 0x130, std::uint8_t{0xAA});
    return file;
}

void TestDol() {
    Write("NintendoTest.dol", MakeDol());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.dol", &module, &info));
    EXPECT(std::strcmp(info.format, "DOL") == 0 && std::strcmp(info.machine, "PowerPC") == 0 && info.addressBits == 32);
    EXPECT(info.entryPoint == 0x80003100 && info.sectionCount == 3 && info.functionCount == 1);   // text0, data0, bss
    EXPECT(Reads(module, 0x80003100, {0x38, 0x60, 0x00, 0x01}));
    EXPECT(Reads(module, 0x80004000, {0xAA, 0xAA}));
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.dol");
}

// A NRO of three 4 KB segments (the text holds the header, so the file begins with its code): MOV X0,#7 at $80, a
// 4 KB bss behind the data.
Image MakeNro() {
    Image file(0x3000, 0);
    PutText(file, 0x10, "NRO0");
    PutLe32(file, 0x18, 0x3000);
    PutLe32(file, 0x20, 0);        // text
    PutLe32(file, 0x24, 0x1000);
    PutLe32(file, 0x28, 0x1000);   // rodata
    PutLe32(file, 0x2C, 0x1000);
    PutLe32(file, 0x30, 0x2000);   // data
    PutLe32(file, 0x34, 0x1000);
    PutLe32(file, 0x38, 0x1000);   // bss
    PutLe32(file, 0x80, 0xD28000E0);
    PutLe32(file, 0x2000, 0x12345678);
    return file;
}

void TestNro() {
    Write("NintendoTest.nro", MakeNro());
    CbHandle module;
    CbImageInfo info;
    EXPECT(Open("NintendoTest.nro", &module, &info));
    EXPECT(std::strcmp(info.format, "NRO") == 0 && std::strcmp(info.machine, "ARM64") == 0 && info.addressBits == 64);
    EXPECT(info.entryPoint == 0 && info.sectionCount == 3 && info.functionCount == 1);
    EXPECT(Reads(module, 0x80, {0xE0, 0x00, 0x80, 0xD2}));
    EXPECT(Reads(module, 0x2000, {0x78, 0x56, 0x34, 0x12}));
    EXPECT(CbCore_CloseHandle(module) == CB_STATUS_SUCCESS);
    std::remove("NintendoTest.nro");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsConsoles_DriverEntry) == CB_STATUS_SUCCESS);
    TestGba();
    TestN64();
    TestNds();
    Test3ds();
    TestSnes();
    TestDol();
    TestNro();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Consoles.dll (Nintendo): all tests passed\n");
    return 0;
}
