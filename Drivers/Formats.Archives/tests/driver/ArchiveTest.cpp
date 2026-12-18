// Formats.Archives.dll's tests: a cabinet (built by the cab writer, MSZIP, a file in a folder) and a zip (built by the
// zip writer, with a directory), each opened through Core, listed and read; a file that is neither refused; and a
// zip after a program (a self-extracting archive), told by its central directory.
#include "CbCore.h"
#include "CbFormatsArchives.h"

#include "formats/cab.hpp"
#include "formats/zip.hpp"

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
        std::fprintf(stderr, "ArchiveTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

cb::Bytes BytesOf(std::string_view text) {
    return cb::Bytes(text.begin(), text.end());
}

void Write(const char* path, const cb::Bytes& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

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
    std::string text(4096, '\0');
    std::size_t read = 0;
    if (CbCore_ReadEntry(volume, static_cast<std::uint32_t>(index), offset, text.data(), text.size(), &read) != CB_STATUS_SUCCESS) {
        return "<failed>";
    }
    text.resize(read);
    return text;
}

std::string Kind(CbHandle volume) {
    CbVolumeInfo info{};
    info.size = sizeof info;
    return CbCore_QueryVolume(volume, &info) == CB_STATUS_SUCCESS ? std::string(info.kind) + "/" + std::to_string(info.entryCount)
                                                                 : "<failed>";
}

void TestCabinet() {
    const cb::Bytes setup = BytesOf("[Setup]\r\nPrompt=yes\r\n");
    std::string big(3000, 'x');   // compressible: MSZIP really deflates it
    const cb::Bytes bigBytes = BytesOf(big);
    const cb::formats::cab::SourceFile files[] = {{"SETUP.INF", setup}, {"SYSTEM\\BIG.TXT", bigBytes}};
    cb::formats::cab::WriteOptions options;
    options.timestamp = cb::formats::cab::DosTimestamp{static_cast<std::uint16_t>((46u << 9) | (12u << 5) | 18u),
                                                       static_cast<std::uint16_t>((5u << 11) | (30u << 5))};
    Write("ArchiveTest.cab", cb::formats::cab::build(files, options));
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume("ArchiveTest.cab", 0, 0, &volume) == CB_STATUS_SUCCESS);
    EXPECT(Kind(volume) == "cab/2");
    CbEntryInfo entry{};
    const int first = Find(volume, "SETUP.INF", entry);
    EXPECT(first >= 0 && entry.fileSize == setup.size() && std::strcmp(entry.when, "2026-12-18 05:30") == 0);
    EXPECT(ReadAll(volume, first) == "[Setup]\r\nPrompt=yes\r\n");
    const int second = Find(volume, "SYSTEM/BIG.TXT", entry);
    EXPECT(second >= 0 && entry.fileSize == 3000);
    EXPECT(ReadAll(volume, second) == big);
    EXPECT(ReadAll(volume, second, 2990) == std::string(10, 'x'));
    CbHandle more = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume("ArchiveTest.cab", 1, 0, &more) == CB_STATUS_NO_MORE_ENTRIES);
    EXPECT(CbCore_CloseHandle(volume) == CB_STATUS_SUCCESS);
    std::remove("ArchiveTest.cab");
}

cb::Bytes MakeZip() {
    cb::formats::ZipWriter zip;
    zip.add("docs/", {});
    const cb::Bytes text = BytesOf("zipped text");
    zip.add("docs/A.TXT", text);
    return zip.finish();
}

void TestZip() {
    Write("ArchiveTest.zip", MakeZip());
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume("ArchiveTest.zip", 0, 0, &volume) == CB_STATUS_SUCCESS);
    EXPECT(Kind(volume) == "zip/2");
    CbEntryInfo entry{};
    EXPECT(Find(volume, "docs", entry) >= 0 && (entry.flags & CB_ENTRY_DIRECTORY) != 0);
    const int text = Find(volume, "docs/A.TXT", entry);
    EXPECT(text >= 0 && entry.fileSize == 11 && ReadAll(volume, text) == "zipped text");
    EXPECT(CbCore_CloseHandle(volume) == CB_STATUS_SUCCESS);

    // the same zip after a program's bytes: no local header at the start, only the directory at the end
    cb::Bytes selfExtracting = BytesOf("MZ...a self-extractor's code...");
    const cb::Bytes zip = MakeZip();
    selfExtracting.insert(selfExtracting.end(), zip.begin(), zip.end());
    Write("ArchiveTest.exe", selfExtracting);
    EXPECT(CbCore_OpenVolume("ArchiveTest.exe", 0, 0, &volume) == CB_STATUS_SUCCESS);
    EXPECT(Kind(volume) == "zip/2");
    EXPECT(CbCore_CloseHandle(volume) == CB_STATUS_SUCCESS);
    std::remove("ArchiveTest.zip");
    std::remove("ArchiveTest.exe");
}

void TestNeither() {
    Write("ArchiveTest.txt", BytesOf("PK is not enough, nor is MSCF later on"));
    CbHandle volume = CB_INVALID_HANDLE;
    EXPECT(CbCore_OpenVolume("ArchiveTest.txt", 0, 0, &volume) == CB_STATUS_INVALID_IMAGE_FORMAT);
    std::remove("ArchiveTest.txt");
}

}  // namespace

int main() {
    EXPECT(CbCore_Initialize() == CB_STATUS_SUCCESS);
    EXPECT(CbCore_RegisterDriver(CbFormatsArchives_DriverEntry) == CB_STATUS_SUCCESS);
    TestCabinet();
    TestZip();
    TestNeither();
    EXPECT(CbCore_Shutdown() == CB_STATUS_SUCCESS);
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Archives.dll: all tests passed\n");
    return 0;
}
