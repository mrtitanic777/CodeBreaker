#include "recompile/sdk_import.hpp"

#include <format>
#include <string>

#include "core/testing.hpp"

using namespace cb;
namespace si = cb::recompile::sdk_import;

// The converter's readers on made-up input (no SDK material): a header with the constructs the SDK's headers use, and an
// import library of short import members.

namespace {
namespace sdktest {

const char* kHeader = R"(
#ifndef MADE_UP_H
#define MADE_UP_H
#define MY_SIZE 16
#define MY_FLAG (1 << 3)
#define MY_ERR ((DWORD)0x80070057L)
#define MY_PAIR (MY_SIZE + MY_FLAG)   /* a comment */
#define MY_FUNC(x) ((x) + 1)
#define MY_ID(area, index) (DWORD)((WORD)(area) << 25 | (WORD)(index))
#define MY_NOTE MY_ID(2, 0x000a)
#define MY_SETTING MY_ID(1, sizeof(WORD) * 3 + sizeof(DWORD*))
#define IN
#if defined(_XBOX) && _XBOX_VER >= 200
#define ON_CONSOLE 1
#else
#define ON_CONSOLE 0
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef unsigned __int64 ULONGLONG;
typedef enum _COLOR { RED, GREEN = 5, BLUE, MASKED = MY_FLAG | 1 } COLOR;
typedef struct _THING {
    BYTE a;
    IN DWORD b;
    WORD c;
    ULONGLONG d;
    char name[MY_SIZE];
    void* p;
} THING, *PTHING;
#pragma pack(push, 1)
typedef struct _PACKED { BYTE a; DWORD b; } PACKED;
#pragma pack(pop)
typedef struct _BITS { DWORD x : 3; DWORD y : 5; WORD z : 2; BYTE w; } BITS;
typedef union _U { DWORD d; ULONGLONG q; } U;
typedef struct _NEST {
    DWORD kind;
    union { DWORD i; float f; };
    THING thing;
    DWORD (*callback)(DWORD value);
} NEST;
typedef struct _UNKNOWN { MYSTERY m; } UNKNOWN;
DWORD MadeUpFunction(IN DWORD value);
#ifdef __cplusplus
}
#endif
#endif
)";

std::uint32_t offset(const si::Layout& l, const std::string& name) {
    for (const si::Field& f : l.fields)
        if (f.name == name) return f.offset;
    return 0xFFFFFFFF;
}

void put16(Bytes& b, std::uint16_t v) {
    b.push_back(std::uint8_t(v));
    b.push_back(std::uint8_t(v >> 8));
}
void put32(Bytes& b, std::uint32_t v) {
    put16(b, std::uint16_t(v));
    put16(b, std::uint16_t(v >> 16));
}

// A short import member: `symbol` imported from `dll` by `ordinal` (by_name: by name instead).
Bytes import_member(const std::string& symbol, const std::string& dll, std::uint16_t ordinal, bool by_name) {
    Bytes b;
    put16(b, 0);
    put16(b, 0xFFFF);
    put16(b, 0);
    put16(b, 0x01F2);
    put32(b, 0);
    put32(b, std::uint32_t(symbol.size() + dll.size() + 2));
    put16(b, ordinal);
    put16(b, std::uint16_t(by_name ? 1 << 2 : 0));
    for (char c : symbol) b.push_back(std::uint8_t(c));
    b.push_back(0);
    for (char c : dll) b.push_back(std::uint8_t(c));
    b.push_back(0);
    return b;
}

Bytes archive(const std::vector<Bytes>& members) {
    Bytes out;
    for (char c : std::string("!<arch>\n")) out.push_back(std::uint8_t(c));
    int n = 0;
    for (const Bytes& m : members) {
        const std::string header = std::format("{:<16}{:<12}{:<6}{:<6}{:<8}{:<10}`\n", std::format("m{}.obj/", n++), 0, 0, 0, 644, m.size());
        for (char c : header) out.push_back(std::uint8_t(c));
        out.insert(out.end(), m.begin(), m.end());
        if (out.size() % 2) out.push_back('\n');
    }
    return out;
}

}  // namespace sdktest
}  // namespace

CB_TEST("recompile.sdk_import.constants: #define values, casts, #if on the console's macros, enumerators", [] {
    const si::HeaderFacts f = si::read_headers({{"made_up.h", sdktest::kHeader}});
    CB_CHECK_EQ(f.constants.at("MY_SIZE"), 16);
    CB_CHECK_EQ(f.constants.at("MY_FLAG"), 8);
    CB_CHECK_EQ(f.constants.at("MY_ERR"), 0x80070057LL);
    CB_CHECK_EQ(f.constants.at("MY_PAIR"), 24);
    CB_CHECK_EQ(f.constants.at("ON_CONSOLE"), 1);
    CB_CHECK_EQ(f.constants.at("RED"), 0);
    CB_CHECK_EQ(f.constants.at("GREEN"), 5);
    CB_CHECK_EQ(f.constants.at("BLUE"), 6);
    CB_CHECK_EQ(f.constants.at("MASKED"), 9);
    CB_CHECK(!f.constants.contains("MY_FUNC"));   // function-like: no value of its own
    CB_CHECK_EQ(f.constants.at("MY_NOTE"), 0x0400000ALL);   // ... but its use has one
    CB_CHECK_EQ(f.constants.at("MY_SETTING"), 0x0200000ALL);   // sizeof a typedef and a pointer
    CB_CHECK(!f.constants.contains("MADE_UP_H"));   // empty
});

CB_TEST("recompile.sdk_import.structs: the console's layout (alignment, pack, bit-field units, unions, anonymous members)", [] {
    const si::HeaderFacts f = si::read_headers({{"made_up.h", sdktest::kHeader}});
    const si::Layout& thing = f.structs.at("THING");
    CB_CHECK_EQ(thing.size, 48u);
    CB_CHECK_EQ(thing.align, 8u);
    CB_CHECK_EQ(sdktest::offset(thing, "b"), 4u);
    CB_CHECK_EQ(sdktest::offset(thing, "c"), 8u);
    CB_CHECK_EQ(sdktest::offset(thing, "d"), 16u);
    CB_CHECK_EQ(sdktest::offset(thing, "name"), 24u);
    CB_CHECK_EQ(sdktest::offset(thing, "p"), 40u);
    CB_CHECK_EQ(f.structs.at("_THING").size, 48u);   // by its tag too
    CB_CHECK(!f.structs.contains("PTHING"));          // a pointer type
    CB_CHECK_EQ(f.structs.at("PACKED").size, 5u);
    CB_CHECK_EQ(sdktest::offset(f.structs.at("PACKED"), "b"), 1u);
    const si::Layout& bits = f.structs.at("BITS");
    CB_CHECK_EQ(sdktest::offset(bits, "y"), 0u);
    CB_CHECK_EQ(sdktest::offset(bits, "z"), 4u);
    CB_CHECK_EQ(sdktest::offset(bits, "w"), 6u);
    CB_CHECK_EQ(bits.size, 8u);
    CB_CHECK_EQ(f.structs.at("U").size, 8u);
    const si::Layout& nest = f.structs.at("NEST");
    CB_CHECK_EQ(sdktest::offset(nest, "f"), 4u);
    CB_CHECK_EQ(sdktest::offset(nest, "thing"), 8u);
    CB_CHECK_EQ(sdktest::offset(nest, "callback"), 56u);
    CB_CHECK_EQ(nest.size, 64u);
    CB_CHECK(!f.structs.contains("UNKNOWN"));   // a member it cannot size: left out
});

CB_TEST("recompile.sdk_import.exports: the import-by-number members of import libraries, by module", [] {
    const Bytes lib = sdktest::archive({sdktest::import_member("XamMadeUp", "xam.xex@1.0+2.0", 7, false),
                                        sdktest::import_member("KeMadeUp", "XBOXKRNL.EXE", 300, false),
                                        sdktest::import_member("ByName", "xam.xex", 9, true)});
    const si::Exports e = si::read_exports({ByteView(lib)});
    CB_CHECK_EQ(e.size(), 2u);
    CB_CHECK_EQ(e.at("xam.xex").at(7), std::string("XamMadeUp"));
    CB_CHECK_EQ(e.at("xboxkrnl.exe").at(300), std::string("KeMadeUp"));
    CB_CHECK(!e.at("xam.xex").contains(9));
});
