// Formats.Consoles.dll's Sony tests: a PlayStation executable, PS2, PSP (an ELF and an EBOOT.PBP), PS3, Vita, PS4 programs and
// a generic MIPS ELF made here, opened through Core; and that a PS2 or PSP ELF is not taken as the generic MIPS one.
#include "CbCore.h"
#include "CbFormatsConsoles.h"

#include "formats/orbis_test_image.hpp"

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
        std::fprintf(stderr, "SonyTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

using File = std::vector<std::uint8_t>;

void Write(const char* path, const File& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void PutLe(File& file, std::size_t at, std::uint64_t value, int width) {
    for (int i = 0; i < width; ++i) {
        file[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

void PutBe(File& file, std::size_t at, std::uint64_t value, int width) {
    for (int i = 0; i < width; ++i) {
        file[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * (width - 1 - i)));
    }
}

// A program the file is opened as: the Core handle and what Core says of it.
struct Opened {
    CbHandle module = CB_INVALID_HANDLE;
    CbImageInfo info{};
    bool ok = false;
};

Opened Open(const char* path, const File& bytes) {
    Write(path, bytes);
    Opened opened;
    opened.ok = CbCore_OpenImage(path, 0, &opened.module) == CB_STATUS_SUCCESS;
    opened.info.size = sizeof opened.info;
    if (opened.ok) {
        opened.ok = CbCore_QueryImage(opened.module, &opened.info) == CB_STATUS_SUCCESS;
    }
    return opened;
}

void Close(Opened& opened, const char* path) {
    if (opened.module != CB_INVALID_HANDLE) {
        EXPECT(CbCore_CloseHandle(opened.module) == CB_STATUS_SUCCESS);
    }
    std::remove(path);
}

bool Reads(const Opened& opened, std::uint64_t address, const std::vector<std::uint8_t>& expected) {
    std::vector<std::uint8_t> bytes(expected.size(), 0);
    std::size_t read = 0;
    return CbCore_ReadImage(opened.module, address, bytes.data(), bytes.size(), &read) == CB_STATUS_SUCCESS && read == expected.size() && bytes == expected;
}

bool Is(const Opened& opened, const char* format, const char* machine) {
    return opened.ok && std::strcmp(opened.info.format, format) == 0 && std::strcmp(opened.info.machine, machine) == 0;
}

// A PS-X EXE: LUI $t0, $8001; JR $ra; NOP after the header, loaded at $80010000, started there, with 0x100 bytes of bss.
File MakePsx() {
    File file(0x800 + 12, 0);
    std::memcpy(file.data(), "PS-X EXE", 8);
    PutLe(file, 0x10, 0x80010000, 4);   // pc0
    PutLe(file, 0x18, 0x80010000, 4);   // t_addr
    PutLe(file, 0x1C, 0x800, 4);        // t_size
    PutLe(file, 0x28, 0x80020000, 4);   // bss address
    PutLe(file, 0x2C, 0x100, 4);        // bss size
    const std::uint8_t code[12] = {0x01, 0x80, 0x08, 0x3C, 0x08, 0x00, 0xE0, 0x03, 0x00, 0x00, 0x00, 0x00};
    std::memcpy(&file[0x800], code, sizeof code);
    return file;
}

// A 32-bit little-endian MIPS ELF with one executable segment of 0x40 bytes (file offset 0x80) at `address`, `flags` in e_flags, `type` as its
// type. The bytes of the segment are 0xA0 + their index.
File MakeMipsElf(std::uint32_t flags, std::uint16_t type, std::uint32_t address, std::uint32_t entry) {
    File file(0x80 + 0x40, 0);
    const std::uint8_t ident[8] = {0x7F, 'E', 'L', 'F', 1, 1, 1, 0};
    std::memcpy(file.data(), ident, sizeof ident);
    PutLe(file, 16, type, 2);
    PutLe(file, 18, 8, 2);             // machine MIPS
    PutLe(file, 20, 1, 4);
    PutLe(file, 24, entry, 4);
    PutLe(file, 28, 52, 4);            // phoff
    PutLe(file, 36, flags, 4);
    PutLe(file, 40, 52, 2);            // ehsize
    PutLe(file, 42, 32, 2);            // phentsize
    PutLe(file, 44, 1, 2);             // phnum
    PutLe(file, 52, 1, 4);             // PT_LOAD
    PutLe(file, 56, 0x80, 4);          // offset
    PutLe(file, 60, address, 4);       // vaddr
    PutLe(file, 64, address, 4);       // paddr
    PutLe(file, 68, 0x40, 4);          // filesz
    PutLe(file, 72, 0x40, 4);          // memsz
    PutLe(file, 76, 5, 4);             // R X
    PutLe(file, 80, 0x10, 4);
    for (std::size_t i = 0; i < 0x40; ++i) {
        file[0x80 + i] = static_cast<std::uint8_t>(0xA0 + i);
    }
    return file;
}

// An EBOOT.PBP whose DATA.PSP is `module` (the other seven files are empty).
File MakePbp(const File& module) {
    File file(0x28, 0);
    std::memcpy(file.data(), "\0PBP", 4);
    PutLe(file, 4, 0x10000, 4);
    for (int i = 0; i < 7; ++i) {
        PutLe(file, 8 + 4 * static_cast<std::size_t>(i), 0x28, 4);
    }
    PutLe(file, 8 + 4 * 7, 0x28 + module.size(), 4);
    file.insert(file.end(), module.begin(), module.end());
    return file;
}

// A PowerPC64 big-endian ELF as PSL1GHT links: text at $10000 (file offset 0x100) whose entry descriptor, at $10080, names the code at $10010 and
// the TOC $18000; a data segment at $10000000 (file offset 0x200).
File MakePs3() {
    File file(0x220, 0);
    const std::uint8_t ident[9] = {0x7F, 'E', 'L', 'F', 2, 2, 1, 0x66, 0};
    std::memcpy(file.data(), ident, sizeof ident);
    PutBe(file, 16, 2, 2);
    PutBe(file, 18, 21, 2);
    PutBe(file, 20, 1, 4);
    PutBe(file, 24, 0x10080, 8);       // entry: the descriptor
    PutBe(file, 32, 64, 8);            // phoff
    PutBe(file, 52, 64, 2);
    PutBe(file, 54, 56, 2);
    PutBe(file, 56, 2, 2);
    const auto segment = [&](std::size_t k, std::uint32_t flags, std::uint64_t offset, std::uint64_t address, std::uint64_t filesz, std::uint64_t memsz) {
        const std::size_t at = 64 + 56 * k;
        PutBe(file, at, 1, 4);
        PutBe(file, at + 4, flags, 4);
        PutBe(file, at + 8, offset, 8);
        PutBe(file, at + 16, address, 8);
        PutBe(file, at + 24, address, 8);
        PutBe(file, at + 32, filesz, 8);
        PutBe(file, at + 40, memsz, 8);
        PutBe(file, at + 48, 0x10000, 8);
    };
    segment(0, 5, 0x100, 0x10000, 0x100, 0x100);
    segment(1, 6, 0x200, 0x10000000, 0x20, 0x40);
    const std::uint8_t li[4] = {0x38, 0x60, 0x00, 0x01};   // li r3, 1
    std::memcpy(&file[0x110], li, sizeof li);
    PutBe(file, 0x100 + 0x80, 0x10010, 8);                 // the descriptor: code, then the TOC
    PutBe(file, 0x100 + 0x88, 0x18000, 8);
    return file;
}

// A Vita ELF of type $FE04 (32-bit ARM): one segment at $81000000 (file offset 0x100, 0x100 bytes) whose module information is at its start and names
// the start function at +0x81 (Thumb) and the stop function at +0x90; e_entry 0 is segment 0, offset 0.
File MakeVita() {
    File file(0x200, 0);
    const std::uint8_t ident[8] = {0x7F, 'E', 'L', 'F', 1, 1, 1, 0};
    std::memcpy(file.data(), ident, sizeof ident);
    PutLe(file, 16, 0xFE04, 2);
    PutLe(file, 18, 40, 2);
    PutLe(file, 20, 1, 4);
    PutLe(file, 24, 0, 4);             // entry: segment 0, offset 0
    PutLe(file, 28, 52, 4);
    PutLe(file, 40, 52, 2);
    PutLe(file, 42, 32, 2);
    PutLe(file, 44, 1, 2);
    PutLe(file, 52, 1, 4);             // PT_LOAD
    PutLe(file, 56, 0x100, 4);
    PutLe(file, 60, 0x81000000, 4);
    PutLe(file, 64, 0x81000000, 4);
    PutLe(file, 68, 0x100, 4);
    PutLe(file, 72, 0x100, 4);
    PutLe(file, 76, 5, 4);
    PutLe(file, 80, 0x10, 4);
    std::memcpy(&file[0x100 + 4], "CbTestModule", 12);
    PutLe(file, 0x100 + 68, 0x81, 4);
    PutLe(file, 0x100 + 72, 0x90, 4);
    const std::uint8_t thumb[4] = {0x70, 0x47, 0x00, 0xBF};   // bx lr; nop
    std::memcpy(&file[0x100 + 0x80], thumb, sizeof thumb);
    return file;
}

void TestPsx() {
    Opened opened = Open("SonyTest.psx", MakePsx());
    EXPECT(Is(opened, "PSX-EXE", "R3000A") && opened.info.addressBits == 32);
    EXPECT(opened.info.entryPoint == 0x80010000 && opened.info.sectionCount == 2 && opened.info.functionCount == 1);
    EXPECT(Reads(opened, 0x80010000, {0x01, 0x80, 0x08, 0x3C}));
    CbSectionInfo bss{};
    bss.size = sizeof bss;
    EXPECT(CbCore_EnumerateSections(opened.module, 1, &bss) == CB_STATUS_SUCCESS && bss.address == 0x80020000 && bss.memorySize == 0x100 && bss.fileSize == 0);
    Close(opened, "SonyTest.psx");
}

void TestPs2() {
    Opened opened = Open("SonyTest.ps2.elf", MakeMipsElf(0x00920000, 2, 0x00100000, 0x00100010));
    EXPECT(Is(opened, "PS2-ELF", "R5900") && opened.info.addressBits == 32);
    EXPECT(opened.info.entryPoint == 0x00100010 && opened.info.sectionCount == 1);
    EXPECT(Reads(opened, 0x00100000, {0xA0, 0xA1, 0xA2}));
    Close(opened, "SonyTest.ps2.elf");
}

void TestPsp() {
    const File module = MakeMipsElf(0x00A20000, 2, 0x08804000, 0x08804010);
    Opened opened = Open("SonyTest.psp.elf", module);
    EXPECT(Is(opened, "PSP", "Allegrex"));
    EXPECT(opened.info.entryPoint == 0x08804010 && opened.info.sectionCount == 1);
    EXPECT(Reads(opened, 0x08804000, {0xA0, 0xA1, 0xA2}));
    Close(opened, "SonyTest.psp.elf");

    Opened prx = Open("SonyTest.psp.prx", MakeMipsElf(0x00A20000, 0xFFA0, 0, 0));
    EXPECT(Is(prx, "PSP", "Allegrex") && prx.info.entryPoint == 0);
    EXPECT(Reads(prx, 0, {0xA0, 0xA1}));
    Close(prx, "SonyTest.psp.prx");

    Opened pbp = Open("SonyTest.psp.pbp", MakePbp(module));   // the module's bytes are at 0x28 in the package
    EXPECT(Is(pbp, "PSP", "Allegrex") && pbp.info.entryPoint == 0x08804010);
    EXPECT(Reads(pbp, 0x08804001, {0xA1, 0xA2}));
    Close(pbp, "SonyTest.psp.pbp");
}

void TestPs3() {
    Opened opened = Open("SonyTest.ps3.elf", MakePs3());
    EXPECT(Is(opened, "PS3-ELF", "Cell PPU") && opened.info.addressBits == 64);
    EXPECT(opened.info.entryPoint == 0x10010 && opened.info.sectionCount == 2);   // the code the descriptor names, not the descriptor
    EXPECT(Reads(opened, 0x10010, {0x38, 0x60, 0x00, 0x01}));
    Close(opened, "SonyTest.ps3.elf");
}

void TestVita() {
    Opened opened = Open("SonyTest.vita.velf", MakeVita());
    EXPECT(Is(opened, "VITA", "ARMv7") && opened.info.addressBits == 32);
    EXPECT(std::strcmp(opened.info.moduleName, "CbTestModule") == 0);
    EXPECT(opened.info.entryPoint == 0x81000080 && opened.info.sectionCount == 1 && opened.info.functionCount == 2);
    EXPECT(Reads(opened, 0x81000080, {0x70, 0x47}));
    CbFunctionInfo stop{};
    stop.size = sizeof stop;
    EXPECT(CbCore_EnumerateFunctions(opened.module, 1, &stop) == CB_STATUS_SUCCESS && stop.address == 0x81000090 && std::strcmp(stop.name, "module_stop") == 0);
    Close(opened, "SonyTest.vita.velf");
}

void TestPs4() {
    const File elf = cb::formats::orbis_test::elf();
    Opened opened = Open("SonyTest.ps4.elf", elf);
    EXPECT(Is(opened, "PS4", "x86-64") && opened.info.addressBits == 64);
    EXPECT(opened.info.entryPoint == cb::formats::orbis_test::kStart && opened.info.sectionCount == 2);
    EXPECT(Reads(opened, cb::formats::orbis_test::kStart, {0x53, 0x89}));
    Close(opened, "SonyTest.ps4.elf");

    // The same program in OpenOrbis's fake SELF: the reader rebuilds the ELF, so the sections hold no file bytes.
    Opened fake = Open("SonyTest.ps4.self", cb::formats::orbis_test::fself(elf));
    EXPECT(Is(fake, "PS4", "x86-64") && fake.info.entryPoint == cb::formats::orbis_test::kStart);
    CbSectionInfo text{};
    text.size = sizeof text;
    EXPECT(CbCore_EnumerateSections(fake.module, 0, &text) == CB_STATUS_SUCCESS && text.fileSize == 0);
    Close(fake, "SonyTest.ps4.self");

    // A Linux program (it names libc, not the system's libraries) is not a PlayStation one.
    Write("SonyTest.linux.elf", cb::formats::orbis_test::elf("libc.so.6"));
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenImage("SonyTest.linux.elf", 0, &module) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("SonyTest.linux.elf");
}

void TestMipsElf() {
    Opened opened = Open("SonyTest.mips.elf", MakeMipsElf(0, 2, 0x00400000, 0x00400000));
    EXPECT(Is(opened, "MIPS-ELF", "MIPS") && opened.info.entryPoint == 0x00400000);
    EXPECT(Reads(opened, 0x00400000, {0xA0, 0xA1}));
    Close(opened, "SonyTest.mips.elf");
}

// A PS2 or PSP ELF goes to its console, whatever the generic reader would say of the same bytes.
void TestConsolesNotGeneric() {
    Opened ps2 = Open("SonyTest.same.ps2.elf", MakeMipsElf(0x00920000, 2, 0x00100000, 0x00100000));
    EXPECT(std::strcmp(ps2.info.format, "MIPS-ELF") != 0 && std::strcmp(ps2.info.format, "PS2-ELF") == 0);
    Close(ps2, "SonyTest.same.ps2.elf");
    Opened psp = Open("SonyTest.same.psp.elf", MakeMipsElf(0x00A20000, 2, 0x08804000, 0x08804000));
    EXPECT(std::strcmp(psp.info.format, "MIPS-ELF") != 0 && std::strcmp(psp.info.format, "PSP") == 0);
    Close(psp, "SonyTest.same.psp.elf");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsConsoles_DriverEntry) == CB_STATUS_SUCCESS);
    TestPsx();
    TestPs2();
    TestPsp();
    TestPs3();
    TestVita();
    TestPs4();
    TestMipsElf();
    TestConsolesNotGeneric();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Consoles.dll (Sony): all tests passed\n");
    return 0;
}
