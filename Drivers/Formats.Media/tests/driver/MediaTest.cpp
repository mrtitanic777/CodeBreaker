// Formats.Media.dll's tests: an ISO 9660 disc (formats/disc_test_image.hpp), cooked and raw; a FAT12 floppy made here
// and filled by the media reader's own writer (media::put), with a file in a folder; and a file that is no volume.
// Each is opened through Core.
#include "CbCore.h"
#include "CbFormatsMedia.h"

#include "formats/disc_test_image.hpp"
#include "formats/media.hpp"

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
        std::fprintf(stderr, "MediaTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

namespace disc = cb::formats::disc_test;

void Write(const char* path, const cb::Bytes& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// The entry named `path`, or -1.
int Find(CbHandle volume, const char* path, CbEntryInfo& entry) {
    entry.size = sizeof entry;
    for (std::uint32_t i = 0; CbCore_EnumerateEntries(volume, i, &entry) == CB_STATUS_SUCCESS; ++i) {
        if (std::strcmp(entry.path, path) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::string ReadAll(CbHandle volume, int index, std::uint64_t offset = 0) {
    std::string text(64, '\0');
    std::size_t read = 0;
    if (CbCore_ReadEntry(volume, static_cast<std::uint32_t>(index), offset, text.data(), text.size(), &read) != CB_STATUS_SUCCESS) {
        return "<failed>";
    }
    text.resize(read);
    return text;
}

void CheckDisc(const char* path) {
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume(path, 0, 0, &volume) == CB_STATUS_SUCCESS);
    CbVolumeInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryVolume(volume, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.kind, "iso9660") == 0 && info.entryCount == 2);
    CbEntryInfo entry{};
    const int text = Find(volume, "README.TXT", entry);
    EXPECT(text >= 0 && entry.fileSize == 11 && (entry.flags & CB_ENTRY_DIRECTORY) == 0);
    EXPECT(ReadAll(volume, text) == "hello, disc");
    EXPECT(ReadAll(volume, text, 7) == "disc");
    const int program = Find(volume, "GAME.EXE", entry);
    EXPECT(program >= 0 && ReadAll(volume, program) == "MZ-program");
    CbHandle second = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume(path, 1, 0, &second) == CB_STATUS_NO_MORE_ENTRIES);   // no boot floppy on it
    EXPECT(CbCore_CloseHandle(volume) == CB_STATUS_SUCCESS);
}

void TestDisc() {
    const cb::Bytes cooked = disc::iso({{"README.TXT", disc::bytes_of("hello, disc")}, {"GAME.EXE", disc::bytes_of("MZ-program")}});
    Write("MediaTest.iso", cooked);
    CheckDisc("MediaTest.iso");
    Write("MediaTest.bin", disc::raw(cooked, 1));
    CheckDisc("MediaTest.bin");
    std::remove("MediaTest.iso");
    std::remove("MediaTest.bin");
}

// A blank 1.44 MB floppy: the boot sector's parameter block, the two FATs' media words, nothing else.
cb::Bytes BlankFloppy() {
    cb::Bytes image(2880 * 512, 0);
    const std::uint8_t boot[] = {0xEB, 0x3C, 0x90, 'C', 'B', 'T', 'E', 'S', 'T', ' ', ' ',
                                 0x00, 0x02,         // 512 bytes a sector
                                 0x01,               // a sector a cluster
                                 0x01, 0x00,         // one reserved sector
                                 0x02,               // two FATs
                                 0xE0, 0x00,         // 224 root entries
                                 0x40, 0x0B,         // 2880 sectors
                                 0xF0,               // media
                                 0x09, 0x00,         // 9 sectors a FAT
                                 0x12, 0x00, 0x02, 0x00, 0, 0, 0, 0, 0, 0, 0, 0};
    std::memcpy(image.data(), boot, sizeof boot);
    image[0x26] = 0x29;   // an extended parameter block: the label below
    std::memcpy(&image[0x2B], "CBFLOPPY   ", 11);
    std::memcpy(&image[0x36], "FAT12   ", 8);
    image[510] = 0x55;
    image[511] = 0xAA;
    for (std::size_t fat : {512u, 512u + 9 * 512u}) {
        image[fat] = 0xF0;
        image[fat + 1] = 0xFF;
        image[fat + 2] = 0xFF;
    }
    return image;
}

void TestFloppy() {
    Write("MediaTest.img", BlankFloppy());
    const cb::formats::media::NewFile files[] = {{"SETUP/README.TXT", cb::Bytes{'f', 'l', 'o', 'p', 'p', 'y'}}};
    cb::formats::media::put("MediaTest.img", files);
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume("MediaTest.img", 0, 0, &volume) == CB_STATUS_SUCCESS);
    CbVolumeInfo info{};
    info.size = sizeof info;
    EXPECT(CbCore_QueryVolume(volume, &info) == CB_STATUS_SUCCESS);
    EXPECT(std::strcmp(info.kind, "fat12") == 0 && std::strcmp(info.label, "CBFLOPPY") == 0);
    CbEntryInfo entry{};
    EXPECT(Find(volume, "SETUP", entry) >= 0 && (entry.flags & CB_ENTRY_DIRECTORY) != 0);
    const int text = Find(volume, "SETUP/README.TXT", entry);
    EXPECT(text >= 0 && entry.fileSize == 6 && entry.when[0] != '\0');
    EXPECT(ReadAll(volume, text) == "floppy");
    EXPECT(CbCore_CloseHandle(volume) == CB_STATUS_SUCCESS);
    std::remove("MediaTest.img");
}

void TestNotAVolume() {
    Write("MediaTest.txt", disc::bytes_of("just some text, no volume in it"));
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume("MediaTest.txt", 0, 0, &volume) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("MediaTest.txt");
    // no parameter block, and a DOS 1.x floppy's media word at 512 -- but not a floppy's size: a sound's samples (a
    // WAV of Windows' passed the reader's own test)
    cb::Bytes samples(300000, 0x00);
    std::memcpy(samples.data(), "RIFF....WAVEfmt ", 16);
    samples[512] = 0xFE;
    samples[513] = 0xFF;
    samples[514] = 0xFF;
    Write("MediaTest.wav", samples);
    EXPECT(CbCore_OpenVolume("MediaTest.wav", 0, 0, &volume) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("MediaTest.wav");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsMedia_DriverEntry) == CB_STATUS_SUCCESS);
    TestDisc();
    TestFloppy();
    TestNotAVolume();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Media.dll: all tests passed\n");
    return 0;
}
