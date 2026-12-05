// formats/xex_test_image.hpp -- a small Xbox 360 program made here, byte by byte: a PowerPC PE image as it sits in memory, inside an
// unencrypted XEX2 with basic compression and no signature. It stands in for a game's default.xex as the recompiler's input, so the
// tests of the XEX reader, the recompiler and the runtime contract need no game and nothing of Microsoft's. Only tests include it:
// no program a user runs ever reads such a file (a port reads no XEX at all: docs/xbox360/runtime.md, 2.5).
//
// The program (base 0x82000000, 4 KB pages):
//   0x82000000  the PE headers
//   0x82001000  entry:  mflr r12; stw r12,-8(r1); stwu r1,-0x60(r1); bl 0x82001040; li r3,42; addi r1,r1,0x60; lwz r12,-8(r1);
//                       mtlr r12; blr                         (returns 42; one .pdata record)
//   0x82001040  the import stub of xboxkrnl.exe ordinal 131 (KeQueryPerformanceFrequency): 0x01000083, 0x02000083, mtctr r11; bctr
//   0x82002000  the import's slot: 0x00000083
//   0x82002100  the title's SPA: an XDBF database with one string table (English) holding the title's name, kTitleName
//   0x82003000  .pdata: the entry's record
//
// The XEX header: the file format (basic, one data run the size of the image), the entry point, the image base, the import
// libraries (xboxkrnl.exe: the slot's and the stub's records), the default stack size, the execution ID (title kTitleId), the
// resources (the SPA, named by the title ID in hex, as every title's is).
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::formats::xex_test {

inline constexpr std::uint32_t kBase = 0x82000000, kPage = 0x1000, kImageSize = 4 * kPage;
inline constexpr std::uint32_t kEntry = kBase + 0x1000, kStub = kBase + 0x1040, kSlot = kBase + 0x2000, kPdata = kBase + 0x3000;
inline constexpr std::uint32_t kOrdinal = 131;          // xboxkrnl.exe: KeQueryPerformanceFrequency
inline constexpr std::uint32_t kTitleId = 0x43420001;   // 'CB' 0001: made up
inline constexpr std::uint32_t kSpa = kBase + 0x2100;
inline constexpr const char* kTitleName = "CodeBreaker made-up title";
inline constexpr std::uint32_t kEntryWords = 9;
inline constexpr std::uint32_t kReturned = 42;

inline void put_le16(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 2; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void put_le32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void put_be16(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 2; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * (1 - i)));
}
inline void put_be32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * (3 - i)));
}

// The title's SPA: an XDBF database (header, one entry, no free entries) with one XSTR string table, English (id 1), that holds
// string 0x8000, the title's name.
inline Bytes spa() {
    const std::string name = kTitleName;
    Bytes table(14 + 4 + name.size(), 0);
    table[0] = 'X', table[1] = 'S', table[2] = 'T', table[3] = 'R';
    put_be32(table, 4, 1);                                                // version
    put_be32(table, 8, static_cast<std::uint32_t>(table.size() - 12));   // the size after this field
    put_be16(table, 12, 1);                                               // strings
    put_be16(table, 14, 0x8000);                                          // the title's name
    put_be16(table, 16, static_cast<std::uint32_t>(name.size()));
    for (std::size_t i = 0; i < name.size(); ++i) table[18 + i] = static_cast<std::uint8_t>(name[i]);
    Bytes b(24 + 18, 0);
    b[0] = 'X', b[1] = 'D', b[2] = 'B', b[3] = 'F';
    put_be32(b, 4, 0x10000);   // version
    put_be32(b, 8, 1);         // entries
    put_be32(b, 12, 1);        // entries used
    put_be16(b, 24, 3);        // section 3: strings
    put_be32(b, 30, 1);        // id 1 (64 bits): English
    put_be32(b, 34, 0);        // offset from the data
    put_be32(b, 38, static_cast<std::uint32_t>(table.size()));
    b.insert(b.end(), table.begin(), table.end());
    return b;
}

// The PE image as it sits in memory: every section at its RVA, the file positions the same as the RVAs.
inline Bytes image() {
    Bytes b(kImageSize, 0);
    // DOS header: "MZ", the PE header at 0x40
    b[0] = 'M';
    b[1] = 'Z';
    put_le32(b, 0x3C, 0x40);
    // PE signature and file header: PowerPC big-endian (0x1F2), three sections, a PE32 optional header, an executable
    std::size_t pe = 0x40;
    b[pe] = 'P';
    b[pe + 1] = 'E';
    put_le16(b, pe + 4, 0x1F2);
    put_le16(b, pe + 6, 3);
    put_le16(b, pe + 20, 0xE0);
    put_le16(b, pe + 22, 0x0102);
    // optional header
    const std::size_t opt = pe + 24;
    put_le16(b, opt + 0, 0x10B);
    put_le32(b, opt + 4, kPage);              // size of code
    put_le32(b, opt + 8, 2 * kPage);          // size of initialised data
    put_le32(b, opt + 16, kEntry - kBase);    // entry point
    put_le32(b, opt + 20, 0x1000);            // base of code
    put_le32(b, opt + 24, 0x2000);            // base of data
    put_le32(b, opt + 28, kBase);
    put_le32(b, opt + 32, kPage);             // section alignment
    put_le32(b, opt + 36, kPage);             // file alignment
    put_le16(b, opt + 40, 4);                 // OS version 4.0
    put_le16(b, opt + 48, 4);                 // subsystem version 4.0
    put_le32(b, opt + 56, kImageSize);
    put_le32(b, opt + 60, kPage);             // size of headers
    put_le16(b, opt + 68, 14);                // subsystem: Xbox
    put_le32(b, opt + 72, 0x40000);           // stack reserve
    put_le32(b, opt + 76, 0x40000);           // stack commit
    put_le32(b, opt + 92, 16);                // data directories
    put_le32(b, opt + 96 + 3 * 8, kPdata - kBase);   // directory 3: the exception table
    put_le32(b, opt + 96 + 3 * 8 + 4, 8);
    // section table
    struct Sec {
        const char* name;
        std::uint32_t rva, size, flags;
    };
    const Sec sections[3] = {{".text", 0x1000, 0x50, 0x60000020}, {".data", 0x2000, 0x200, 0xC0000040}, {".pdata", 0x3000, 8, 0x40000040}};
    std::size_t at = opt + 0xE0;
    for (const Sec& s : sections) {
        for (std::size_t i = 0; s.name[i] != 0; ++i) b[at + i] = static_cast<std::uint8_t>(s.name[i]);
        put_le32(b, at + 8, s.size);       // virtual size
        put_le32(b, at + 12, s.rva);
        put_le32(b, at + 16, kPage);       // size of raw data
        put_le32(b, at + 20, s.rva);       // file position = RVA (the image as it sits in memory)
        put_le32(b, at + 36, s.flags);
        at += 40;
    }
    // code (big-endian)
    const std::uint32_t entry[kEntryWords] = {
        0x7D8802A6,                                  // mflr r12
        0x9181FFF8,                                  // stw r12,-8(r1)
        0x9421FFA0,                                  // stwu r1,-0x60(r1)
        0x48000000 | ((kStub - (kEntry + 12)) & 0x03FFFFFC) | 1,   // bl the stub
        0x38600000 | kReturned,                      // li r3,42
        0x38210060,                                  // addi r1,r1,0x60
        0x8181FFF8,                                  // lwz r12,-8(r1)
        0x7D8803A6,                                  // mtlr r12
        0x4E800020,                                  // blr
    };
    for (std::uint32_t i = 0; i < kEntryWords; ++i) put_be32(b, kEntry - kBase + 4 * i, entry[i]);
    put_be32(b, kStub - kBase + 0, 0x01000000 | kOrdinal);    // the stub's records: library 0, the ordinal
    put_be32(b, kStub - kBase + 4, 0x02000000 | kOrdinal);
    put_be32(b, kStub - kBase + 8, 0x7D6903A6);                // mtctr r11
    put_be32(b, kStub - kBase + 12, 0x4E800420);               // bctr
    put_be32(b, kSlot - kBase, kOrdinal);                      // the slot: type 0 (a variable's address goes here)
    const Bytes title = spa();
    std::copy(title.begin(), title.end(), b.begin() + (kSpa - kBase));
    // .pdata: start, then prologue words (8 bits) | length in words (22 bits) | 32-bit code (1) | handler (1)
    put_be32(b, kPdata - kBase, kEntry);
    put_be32(b, kPdata - kBase + 4, 3u | (kEntryWords << 8) | (1u << 30));
    return b;
}

// The XEX2 file around image(): unencrypted, basic compression, no signature.
inline Bytes xex() {
    const Bytes img = image();
    struct Header {
        std::uint32_t key, value;
    };
    // the blobs after the header table, each at an offset the table points to
    const std::uint32_t kHeaders = 7;
    const std::size_t table_end = 0x18 + 8 * kHeaders;
    Bytes out(table_end, 0);
    const auto append = [&out](const Bytes& blob) {
        while (out.size() % 8) out.push_back(0);
        const std::uint32_t at = static_cast<std::uint32_t>(out.size());
        out.insert(out.end(), blob.begin(), blob.end());
        return at;
    };
    // file format: info size, encryption 0, compression 1 (basic), one run: all of the image's bytes, no zeros after
    Bytes format(16, 0);
    put_be32(format, 0, 16);
    put_be16(format, 4, 0);
    put_be16(format, 6, 1);
    put_be32(format, 8, kImageSize);
    put_be32(format, 12, 0);
    const std::uint32_t format_at = append(format);
    // import libraries: total size, string table size, library count, "xboxkrnl.exe" (padded to 4), one library block
    const std::string name = "xboxkrnl.exe";
    const std::uint32_t strings = static_cast<std::uint32_t>((name.size() + 1 + 3) & ~std::size_t(3));
    const std::uint32_t block = 40 + 2 * 4;
    Bytes imports(12 + strings + block, 0);
    put_be32(imports, 0, static_cast<std::uint32_t>(imports.size()));
    put_be32(imports, 4, strings);
    put_be32(imports, 8, 1);
    for (std::size_t i = 0; i < name.size(); ++i) imports[12 + i] = static_cast<std::uint8_t>(name[i]);
    const std::size_t d = 12 + strings;
    put_be32(imports, d + 0, block);
    put_be32(imports, d + 28, 0x20000000 | (1861u << 8));   // version 2.0.1861.0
    put_be32(imports, d + 32, 0x20000000 | (1861u << 8));   // lowest version
    put_be16(imports, d + 36, 0);                            // name index
    put_be16(imports, d + 38, 2);                            // records
    put_be32(imports, d + 40, kSlot);
    put_be32(imports, d + 44, kStub);
    const std::uint32_t imports_at = append(imports);
    // execution ID: media ID, version, base version, title ID, platform, executable type, disc 1 of 1, save game ID
    Bytes execution(24, 0);
    put_be32(execution, 12, kTitleId);
    execution[18] = 1;
    execution[19] = 1;
    const std::uint32_t execution_at = append(execution);
    // resources: size, then one entry: the name (8 bytes, the title ID in hex), its address, its size
    Bytes resources(4 + 16, 0);
    put_be32(resources, 0, static_cast<std::uint32_t>(resources.size()));
    constexpr char kHex[] = "0123456789ABCDEF";
    for (int i = 0; i < 8; ++i) resources[4 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(kHex[(kTitleId >> (28 - 4 * i)) & 0xF]);
    put_be32(resources, 12, kSpa);
    put_be32(resources, 16, static_cast<std::uint32_t>(spa().size()));
    const std::uint32_t resources_at = append(resources);
    // (in key order, as the SDK's linker writes them)
    const Header headers[kHeaders] = {{0x000002FF, resources_at}, {0x000003FF, format_at}, {0x00010100, kEntry},
                                      {0x00010201, kBase},        {0x000103FF, imports_at}, {0x00020200, 0x40000},
                                      {0x00040006, execution_at}};

    // security info: header size, image size, signature (none), then the image information and its page descriptors
    while (out.size() % 16) out.push_back(0);
    const std::size_t security = out.size();
    struct Run {
        std::uint32_t pages, type;   // 1 code, 2 data, 3 header
    };
    const Run runs[3] = {{1, 3}, {1, 1}, {2, 2}};
    const std::size_t info = security + 8 + 256;
    out.resize(info + 124 + 24 * 3, 0);
    put_be32(out, info + 0, 124 + 24 * 3);
    put_be32(out, info + 4, 0x10000000);   // image flags: 4 KB pages
    put_be32(out, info + 8, kBase);        // load address
    put_be32(out, info + 32, 1);           // import libraries
    put_be32(out, info + 112, 0xFFFFFFFF); // every region
    put_be32(out, info + 116, 0xFFFFFFFF); // every medium
    put_be32(out, info + 120, 3);          // page descriptors
    for (std::size_t i = 0; i < 3; ++i) put_be32(out, info + 124 + 24 * i, (runs[i].pages << 4) | runs[i].type);
    while (out.size() % 16) out.push_back(0);
    const std::uint32_t data_offset = static_cast<std::uint32_t>(out.size());
    put_be32(out, security + 0, data_offset);
    put_be32(out, security + 4, kImageSize);

    // the main header and the table
    put_be32(out, 0, 0x58455832);          // XEX2
    put_be32(out, 4, 0x00000001);          // a title
    put_be32(out, 8, data_offset);
    put_be32(out, 16, static_cast<std::uint32_t>(security));
    put_be32(out, 20, kHeaders);
    for (std::uint32_t i = 0; i < kHeaders; ++i) {
        put_be32(out, 0x18 + 8 * i, headers[i].key);
        put_be32(out, 0x18 + 8 * i + 4, headers[i].value);
    }
    out.insert(out.end(), img.begin(), img.end());
    return out;
}

}  // namespace cb::formats::xex_test
