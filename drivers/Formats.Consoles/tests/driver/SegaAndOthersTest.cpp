// Formats.Consoles.dll's tests of the Sega consoles (Genesis, 32X, Sega CD, Saturn, Dreamcast, Master System), the Neo Geo
// and Neo Geo Pocket, the WonderSwan, the Lynx, the Jaguar and the 3DO: for each, a small program made here in memory,
// written to a file, opened through Core, and its format, machine, entry point, sections, functions and some bytes
// read back. (The PC Engine's HuCards have no signature to tell them by, and are not in the driver.)
#include "CbCore.h"
#include "CbFormatsConsoles.h"

#include "formats/lynx_test_image.hpp"
#include "formats/segacd_test_image.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "SegaAndOthersTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

void Write(const char* path, const Bytes& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// A file written, opened through Core and described; closed and removed when it goes out of scope.
struct Opened {
    Opened(const char* file, const Bytes& bytes) : path(file) {
        Write(file, bytes);
        ok = CbCore_OpenImage(file, 0, &handle) == CB_STATUS_SUCCESS;
        if (!ok) {
            std::fprintf(stderr, "SegaAndOthersTest.cpp: %s was not opened\n", file);
            ++failures;
            return;
        }
        info.size = sizeof info;
        EXPECT(CbCore_QueryImage(handle, &info) == CB_STATUS_SUCCESS);
    }
    ~Opened() {
        if (ok) {
            CbCore_CloseHandle(handle);
        }
        std::remove(path);
    }
    Opened(const Opened&) = delete;
    Opened& operator=(const Opened&) = delete;

    const char* path;
    bool ok = false;
    CbHandle handle = CB_INVALID_HANDLE;
    CbImageInfo info{};

    bool Is(const char* format, const char* machine) const {
        return std::strcmp(info.format, format) == 0 && std::strcmp(info.machine, machine) == 0;
    }
    // The bytes the image has at an address (fewer than asked where it has none).
    Bytes ReadAt(std::uint64_t address, std::size_t count) const {
        Bytes bytes(count);
        std::size_t read = 0;
        if (CbCore_ReadImage(handle, address, bytes.data(), count, &read) != CB_STATUS_SUCCESS) {
            read = 0;
        }
        bytes.resize(read);
        return bytes;
    }
    bool Reads(std::uint64_t address, std::initializer_list<std::uint8_t> expected) const {
        return ReadAt(address, expected.size()) == Bytes(expected);
    }
    CbFunctionInfo Function(std::uint32_t index) const {
        CbFunctionInfo function{};
        function.size = sizeof function;
        if (CbCore_EnumerateFunctions(handle, index, &function) != CB_STATUS_SUCCESS) {
            function = {};
        }
        return function;
    }
    CbSectionInfo Section(std::uint32_t index) const {
        CbSectionInfo section{};
        section.size = sizeof section;
        if (CbCore_EnumerateSections(handle, index, &section) != CB_STATUS_SUCCESS) {
            section = {};
        }
        return section;
    }
};

void PutBe32(Bytes& file, std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        file[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
    }
}

void PutLe32(Bytes& file, std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        file[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

// A text field of `width` characters, space padded.
void PutField(Bytes& file, std::size_t at, std::size_t width, const char* text) {
    for (std::size_t i = 0; i < width; ++i) {
        file[at + i] = i < std::strlen(text) ? static_cast<std::uint8_t>(text[i]) : ' ';
    }
}

// ---- Genesis ----------------------------------------------------------------------------------------------------

// 1 KB: the stack pointer, reset ($200) and vertical blank ($300) vectors, "SEGA MEGA DRIVE" at $100, NOP at $200.
Bytes MakeGenesis() {
    Bytes file(0x400, 0);
    PutBe32(file, 0, 0xFFFF00);
    PutBe32(file, 4, 0x200);
    PutBe32(file, 0x78, 0x300);   // vector 30: the vertical blank
    PutField(file, 0x100, 16, "SEGA MEGA DRIVE");
    PutField(file, 0x150, 48, "TEST GAME");
    file[0x200] = 0x4E;
    file[0x201] = 0x71;
    return file;
}

void TestGenesis() {
    const Opened m("SegaAndOthersTest.md", MakeGenesis());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("GENESIS", "68000") && m.info.addressBits == 24);
    EXPECT(std::strcmp(m.info.moduleName, "TEST GAME") == 0);
    EXPECT(m.info.entryPoint == 0x200 && m.info.sectionCount == 1 && m.info.functionCount == 2);
    EXPECT(m.Section(0).address == 0 && m.Section(0).fileSize == 0x400);
    EXPECT(m.Reads(0x200, {0x4E, 0x71}));
    const CbFunctionInfo reset = m.Function(0);
    EXPECT(std::strcmp(reset.name, "reset") == 0 && reset.address == 0x200 && (reset.flags & CB_FUNCTION_ENTRY_POINT) != 0);
    const CbFunctionInfo vblank = m.Function(1);
    EXPECT(std::strcmp(vblank.name, "vblank") == 0 && vblank.address == 0x300);
}

// ---- 32X --------------------------------------------------------------------------------------------------------

// A Genesis header reading "SEGA 32X", both SH-2s starting at $06000040, and a 256-byte SH-2 program at ROM offset $1000 (a NOP at its $40).
Bytes Make32x() {
    Bytes file(0x1100, 0);
    PutField(file, 0x100, 16, "SEGA 32X");
    PutField(file, 0x3C0, 16, "TEST32X");
    PutBe32(file, 0x3D4, 0x1000);
    PutBe32(file, 0x3DC, 0x100);
    PutBe32(file, 0x3E0, 0x06000040);
    PutBe32(file, 0x3E4, 0x06000040);
    PutBe32(file, 0x3E8, 0x06000000);
    PutBe32(file, 0x3EC, 0x06000000);
    file[0x1040] = 0x00;
    file[0x1041] = 0x09;   // NOP
    return file;
}

void Test32x() {
    const Opened m("SegaAndOthersTest.32x", Make32x());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("32X", "SH-2") && m.info.addressBits == 32);
    EXPECT(std::strcmp(m.info.moduleName, "TEST32X") == 0);
    EXPECT(m.info.entryPoint == 0x06000040 && m.info.sectionCount == 2 && m.info.functionCount == 1);
    EXPECT(m.Section(0).address == 0x06000000 && m.Section(0).fileOffset == 0x1000 && m.Section(0).fileSize == 0x100);
    EXPECT(m.Reads(0x06000040, {0x00, 0x09}));
    EXPECT(m.Reads(0x02000100, {'S', 'E', 'G', 'A'}));   // the cartridge as the SH-2s see it
    EXPECT(std::strcmp(m.Function(0).name, "master") == 0);
}

// ---- Sega CD ----------------------------------------------------------------------------------------------------

void CheckSegaCd(const Opened& m, std::uint32_t sections) {
    EXPECT(m.Is("SEGACD", "68000") && m.info.addressBits == 24);
    EXPECT(std::strcmp(m.info.moduleName, "TEST DISC") == 0);
    EXPECT(m.info.entryPoint == 0xFF0000 && m.info.sectionCount == sections);
    // the security code, the IP's entry, and the SP's init, main and int2 entries (the table's user word is 0: none)
    EXPECT(m.info.functionCount == 5);
    EXPECT(std::strcmp(m.Function(0).name, "security") == 0 && m.Function(0).address == 0xFF0000);
    EXPECT(std::strcmp(m.Function(1).name, "ip_entry") == 0 && m.Function(1).address == 0xFF0600);
    EXPECT(m.Reads(0xFF0000, {0x60, 0x00, 0x05, 0xFE}));    // the security code (disc $200): BRA.W to the IP
    EXPECT(m.Reads(0xFF0600, {0x13, 0xFC, 0x00, 0x01}));    // the IP
    EXPECT(m.Reads(0x6000, {'M', 'A', 'I', 'N', '-', 'S', 'U', 'B', 'C', 'P', 'U'}));   // the SP's module header
}

void TestSegaCd() {
    {
        const Opened m("SegaAndOthersTest.iso", cb::formats::segacd_test_image::system_area());
        if (m.ok) {
            CheckSegaCd(m, 2);
            EXPECT(m.Section(0).fileOffset == 0x200 && m.Section(0).fileSize == 0x800);
        }
    }
    {   // the same disc as raw 2352-byte sectors: the main program (disc offsets $200 to $A00) takes two sectors
        const Opened m("SegaAndOthersTest.bin", cb::formats::segacd_test_image::raw(cb::formats::segacd_test_image::system_area()));
        if (m.ok) {
            CheckSegaCd(m, 3);
            EXPECT(m.Section(0).fileOffset == 16 + 0x200 && m.Section(1).fileOffset == 2352 + 16);
        }
    }
}

// ---- Saturn -----------------------------------------------------------------------------------------------------

// 20 cooked sectors: "SEGA SEGASATURN " and a title, IP.BIN of $1000 bytes (so its initial program, $E80, is in it), the first program's address, and
// four bytes at IP.BIN's $100. (No ISO 9660 volume: the disc names no first program.)
Bytes MakeSaturn() {
    Bytes file(20 * 2048, 0);
    PutField(file, 0, 16, "SEGA SEGASATURN");
    file[15] = ' ';
    PutField(file, 0x60, 112, "TEST SATURN DISC");
    PutBe32(file, 0xE0, 0x1000);
    PutBe32(file, 0xF0, 0x06004000);
    const std::uint8_t security[] = {0xDE, 0xAD, 0xBE, 0xEF};
    std::memcpy(&file[0x100], security, sizeof security);
    return file;
}

void TestSaturn() {
    const Opened m("SegaAndOthersTest.saturn.iso", MakeSaturn());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("SATURN", "SH-2") && m.info.addressBits == 32);
    EXPECT(std::strcmp(m.info.moduleName, "TEST SATURN DISC") == 0);
    EXPECT(m.info.entryPoint == 0x06002E80 && m.info.sectionCount == 1 && m.info.functionCount == 5);
    EXPECT(m.Section(0).address == 0x06002000 && m.Section(0).fileOffset == 0 && m.Section(0).fileSize == 0x1000);
    EXPECT(m.Reads(0x06002100, {0xDE, 0xAD, 0xBE, 0xEF}));
    EXPECT(std::strcmp(m.Function(0).name, "ip_init") == 0 && (m.Function(0).flags & CB_FUNCTION_ENTRY_POINT) != 0);
    EXPECT(std::strcmp(m.Function(1).name, "area_japan") == 0 && m.Function(1).address == 0x06002E00);
}

// ---- Dreamcast --------------------------------------------------------------------------------------------------

// 17 cooked sectors: "SEGA SEGAKATANA " and a title in IP.BIN, a SH-4 NOP at its entry ($300), an ISO 9660 volume descriptor at sector 16 (no files).
Bytes MakeDreamcast() {
    Bytes file(17 * 2048, 0);
    PutField(file, 0, 16, "SEGA SEGAKATANA");
    PutField(file, 0x80, 128, "TEST DC");
    file[0x300] = 0x09;
    file[0x301] = 0x00;
    file[0x8000] = 1;
    std::memcpy(&file[0x8001], "CD001", 5);
    return file;
}

void TestDreamcast() {
    const Opened m("SegaAndOthersTest.dc.iso", MakeDreamcast());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("DREAMCAST", "SH-4") && m.info.addressBits == 32);
    EXPECT(std::strcmp(m.info.moduleName, "TEST DC") == 0);
    EXPECT(m.info.entryPoint == 0x0C008300 && m.info.sectionCount == 1 && m.info.functionCount == 1);
    EXPECT(m.Section(0).address == 0x0C008000 && m.Section(0).fileOffset == 0 && m.Section(0).fileSize == 0x8000);
    EXPECT(m.Reads(0x0C008300, {0x09, 0x00}));
    EXPECT(std::strcmp(m.Function(0).name, "ip_entry") == 0);
}

// ---- Master System ----------------------------------------------------------------------------------------------

// 32 KB of $FF: "TMR SEGA" at $7FF0 with an export Master System region and a 32 KB size, DI at the reset vector, RET at RST $38 (the NMI vector is unused).
Bytes MakeMasterSystem() {
    Bytes file(0x8000, 0xFF);
    std::memcpy(&file[0x7FF0], "TMR SEGA", 8);
    file[0x7FFF] = 0x4C;
    file[0] = 0xF3;
    file[0x38] = 0xC9;
    return file;
}

void TestMasterSystem() {
    const Opened m("SegaAndOthersTest.sms", MakeMasterSystem());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("SMS", "Z80") && m.info.addressBits == 16);
    EXPECT(m.info.entryPoint == 0 && m.info.sectionCount == 1 && m.info.functionCount == 2);
    EXPECT(m.Section(0).address == 0 && m.Section(0).fileSize == 0x8000);
    EXPECT(m.Reads(0x38, {0xC9}));
    EXPECT(std::strcmp(m.Function(0).name, "reset") == 0);
    EXPECT(std::strcmp(m.Function(1).name, "irq") == 0 && m.Function(1).address == 0x38);
}

// ---- Neo Geo ----------------------------------------------------------------------------------------------------

// 1 KB P-ROM: "NEO-GEO" at $100, reset $200, vertical blank $300, the USER callback's JMP at $122 to $340, NOP at $200.
Bytes MakeNeoGeo() {
    Bytes file(0x400, 0);
    PutBe32(file, 0, 0x0010F300);
    PutBe32(file, 4, 0x200);
    PutBe32(file, 100, 0x300);   // vector 25: the vertical blank
    std::memcpy(&file[0x100], "NEO-GEO", 7);
    file[0x122] = 0x4E;
    file[0x123] = 0xF9;
    PutBe32(file, 0x124, 0x340);
    file[0x200] = 0x4E;
    file[0x201] = 0x71;
    return file;
}

void TestNeoGeo() {
    const Opened m("SegaAndOthersTest.p1", MakeNeoGeo());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("NEOGEO", "68000") && m.info.addressBits == 24);
    EXPECT(m.info.entryPoint == 0x200 && m.info.sectionCount == 1 && m.info.functionCount == 3);
    EXPECT(m.Section(0).address == 0 && m.Section(0).fileSize == 0x400);
    EXPECT(m.Reads(0x200, {0x4E, 0x71}));
    EXPECT(std::strcmp(m.Function(1).name, "vblank") == 0 && m.Function(1).address == 0x300);
    EXPECT(std::strcmp(m.Function(2).name, "user") == 0 && m.Function(2).address == 0x340);
}

// ---- Neo Geo Pocket ---------------------------------------------------------------------------------------------

// 256 bytes at $200000: the SNK copyright text, start $200040, catalogue $0042, a colour cartridge, "TEST CART", and a byte at $40.
Bytes MakeNeoGeoPocket() {
    Bytes file(0x100, 0xFF);
    std::memcpy(&file[0], "COPYRIGHT BY SNK CORPORATION", 28);
    PutLe32(file, 0x1C, 0x200040);
    file[0x20] = 0x42;
    file[0x21] = 0;
    file[0x22] = 0;
    file[0x23] = 0x10;
    PutField(file, 0x24, 12, "TEST CART");
    std::memset(&file[0x30], 0, 16);
    file[0x40] = 0x12;
    return file;
}

void TestNeoGeoPocket() {
    const Opened m("SegaAndOthersTest.ngc", MakeNeoGeoPocket());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("NGPC", "TLCS-900H") && m.info.addressBits == 24);
    EXPECT(std::strcmp(m.info.moduleName, "TEST CART") == 0);
    EXPECT(m.info.entryPoint == 0x200040 && m.info.sectionCount == 1 && m.info.functionCount == 1);
    EXPECT(m.Section(0).address == 0x200000 && m.Section(0).fileSize == 0x100);
    EXPECT(m.Reads(0x200040, {0x12}));
    EXPECT(m.Reads(0x200000, {'C', 'O', 'P', 'Y'}));
}

// ---- WonderSwan -------------------------------------------------------------------------------------------------

// 64 KB of $FF with the footer: JMPF F000:0010, game id 1, and the checksum of the bytes before it.
Bytes MakeWonderSwan() {
    Bytes file(0x10000, 0xFF);
    const std::size_t footer = file.size() - 16;
    const std::uint8_t bytes[16] = {0xEA, 0x10, 0x00, 0x00, 0xF0, 0, 0x42, 0, 1, 2, 3, 4, 1, 0, 0, 0};
    std::memcpy(&file[footer], bytes, sizeof bytes);
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i + 2 < file.size(); ++i) {
        sum += file[i];
    }
    file[file.size() - 2] = static_cast<std::uint8_t>(sum & 0xFF);
    file[file.size() - 1] = static_cast<std::uint8_t>((sum >> 8) & 0xFF);
    return file;
}

void TestWonderSwan() {
    const Opened m("SegaAndOthersTest.ws", MakeWonderSwan());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("WS", "V30MZ") && m.info.addressBits == 20);
    EXPECT(m.info.entryPoint == 0xF0010 && m.info.sectionCount == 1 && m.info.functionCount == 2);
    EXPECT(m.Section(0).address == 0xF0000 && m.Section(0).fileOffset == 0 && m.Section(0).fileSize == 0x10000);
    EXPECT(m.Reads(0xFFFF0, {0xEA, 0x10, 0x00, 0x00, 0xF0}));   // the reset code: the far jump
    EXPECT(std::strcmp(m.Function(1).name, "reset") == 0 && m.Function(1).address == 0xFFFF0);
}

// ---- Lynx -------------------------------------------------------------------------------------------------------

void TestLynx() {
    {   // a cartridge: its first stage, decrypted, is at $0200
        const Bytes program = {0xA9, 0x01, 0x60};
        const Opened m("SegaAndOthersTest.lnx", cb::formats::lynx_test_image::cartridge(program, "test", 1024));
        if (m.ok) {
            EXPECT(m.Is("LYNX", "65C02") && m.info.addressBits == 16);
            EXPECT(std::strcmp(m.info.moduleName, "test") == 0);
            EXPECT(m.info.entryPoint == 0x200 && m.info.sectionCount == 1 && m.info.functionCount == 1);
            EXPECT(m.Section(0).address == 0x200 && m.Section(0).memorySize == 50 && m.Section(0).fileSize == 0);   // decrypted by the reader: not in the file
            EXPECT(m.ReadAt(0x200, 4).empty());
        }
    }
    {   // a BS93 object: $80 $08, the load address, the length, "BS93", and the body
        const Bytes object = {0x80, 0x08, 0x04, 0x00, 0x00, 0x0D, 'B', 'S', '9', '3', 0xA9, 0x01, 0x60};
        const Opened m("SegaAndOthersTest.o", object);
        if (m.ok) {
            EXPECT(m.Is("LYNX", "65C02"));
            EXPECT(m.info.entryPoint == 0x400 && m.info.sectionCount == 1);
            EXPECT(m.Section(0).address == 0x400 && m.Section(0).fileOffset == 10 && m.Section(0).fileSize == 3);
            EXPECT(m.Reads(0x400, {0xA9, 0x01, 0x60}));
        }
    }
}

// ---- Jaguar -----------------------------------------------------------------------------------------------------

// A 4 KB cartridge: the flags $04040404 and the start address $800800 at $400, a NOP at $800.
Bytes MakeJaguar() {
    Bytes file(0x1000, 0xFF);
    PutBe32(file, 0x400, 0x04040404);
    PutBe32(file, 0x404, 0x800800);
    file[0x800] = 0x4E;
    file[0x801] = 0x71;
    return file;
}

void TestJaguar() {
    const Opened m("SegaAndOthersTest.j64", MakeJaguar());
    if (!m.ok) {
        return;
    }
    EXPECT(m.Is("JAGUAR", "68000") && m.info.addressBits == 24);
    EXPECT(m.info.entryPoint == 0x800800 && m.info.sectionCount == 1 && m.info.functionCount == 1);
    EXPECT(m.Section(0).address == 0x800000 && m.Section(0).fileSize == 0x1000 && std::strcmp(m.Section(0).name, "ROM") == 0);
    EXPECT(m.Reads(0x800800, {0x4E, 0x71}));
}

// ---- 3DO --------------------------------------------------------------------------------------------------------

// A small AIF, big-endian words: NOPs, BL to $40 at word 3, the exit SWI, the read-only size, then a push, a mov and a return at $40.
Bytes MakeAif() {
    Bytes file(0x50, 0);
    PutBe32(file, 0, 0xE1A00000);
    PutBe32(file, 4, 0xE1A00000);
    PutBe32(file, 8, 0xE1A00000);
    PutBe32(file, 12, 0xEB00000B);
    PutBe32(file, 16, 0xEF000011);
    PutBe32(file, 20, 0x50);
    PutBe32(file, 48, 0x20);
    PutBe32(file, 0x40, 0xE92D4010);
    PutBe32(file, 0x44, 0xE3A04001);
    PutBe32(file, 0x48, 0xE8BD8010);
    return file;
}

// An Opera disc: the volume header at block 0, the root directory at block 1 (one file, LaunchMe), the file at block 2.
Bytes MakeThreeDoDisc(const Bytes& launch) {
    Bytes disc(2048 * 2, 0);
    disc[0] = 1;
    for (std::size_t i = 1; i <= 5; ++i) {
        disc[i] = 0x5A;
    }
    disc[6] = 1;
    std::memcpy(&disc[39], "TESTDISC", 8);
    PutBe32(disc, 75, 2048);
    PutBe32(disc, 79, 3);
    PutBe32(disc, 87, 1);
    PutBe32(disc, 91, 2048);
    PutBe32(disc, 95, 0);
    PutBe32(disc, 99, 1);
    const std::size_t directory = 2048;
    PutBe32(disc, directory, 0xFFFFFFFF);
    PutBe32(disc, directory + 4, 0xFFFFFFFF);
    PutBe32(disc, directory + 12, 0x14 + 72);
    PutBe32(disc, directory + 16, 0x14);
    const std::size_t entry = directory + 0x14;
    PutBe32(disc, entry, 0xC0000002);
    PutBe32(disc, entry + 12, 2048);
    PutBe32(disc, entry + 16, static_cast<std::uint32_t>(launch.size()));
    PutBe32(disc, entry + 20, 1);
    std::memcpy(&disc[entry + 32], "LaunchMe", 8);
    PutBe32(disc, entry + 64, 0);
    PutBe32(disc, entry + 68, 2);
    disc.insert(disc.end(), launch.begin(), launch.end());
    disc.resize(2048 * 3, 0);
    return disc;
}

void TestThreeDo() {
    {
        const Opened m("SegaAndOthersTest.3do.iso", MakeThreeDoDisc(MakeAif()));
        if (m.ok) {
            EXPECT(m.Is("3DO", "ARM60") && m.info.addressBits == 32);
            EXPECT(std::strcmp(m.info.moduleName, "TESTDISC") == 0);
            EXPECT(m.info.entryPoint == 0x40 && m.info.sectionCount == 1 && m.info.functionCount == 1);
            EXPECT(m.Section(0).address == 0 && m.Section(0).fileOffset == 4096 && m.Section(0).fileSize == 0x50);
            EXPECT(m.Reads(0x40, {0xE9, 0x2D, 0x40, 0x10}));   // the big-endian word E92D4010, as the file has it
        }
    }
    {   // a bare AIF
        const Opened m("SegaAndOthersTest.aif", MakeAif());
        if (m.ok) {
            EXPECT(m.Is("3DO", "ARM60") && m.info.entryPoint == 0x40);
            EXPECT(m.Section(0).fileOffset == 0 && m.Section(0).fileSize == 0x50);
        }
    }
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsConsoles_DriverEntry) == CB_STATUS_SUCCESS);
    TestGenesis();
    Test32x();
    TestSegaCd();
    TestSaturn();
    TestDreamcast();
    TestMasterSystem();
    TestNeoGeo();
    TestNeoGeoPocket();
    TestWonderSwan();
    TestLynx();
    TestJaguar();
    TestThreeDo();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Consoles.dll (Sega and others): all tests passed\n");
    return 0;
}
