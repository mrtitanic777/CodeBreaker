// The LE file of a driver, read back.
#include "small_coff.hpp"

#include "build/link/fault.hpp"
#include "build/link/linear_executable.hpp"
#include "core/testing.hpp"

using namespace small_objects;

namespace {

struct File {
    Bytes bytes;
    std::uint32_t header() const { return linking::number_at(bytes, 0x3C, 4); }
    std::uint32_t field(std::size_t at) const { return linking::number_at(bytes, header() + at, 4); }
    // Of the object, from 1 on: size, flags, its first page and how many it has.
    std::string object(std::size_t n) const {
        const std::size_t at = 0x40;
        const std::size_t record = header() + field(at) + 24 * (n - 1);
        const auto number = [&](std::size_t place) { return linking::number_at(bytes, record + place, 4); };
        return std::format("{:x} {:x} {} {}", number(0), number(8), number(12), number(16));
    }
    std::string table(std::size_t from_field, std::size_t to_field) const { return hex(ByteView(bytes).subspan(header() + field(from_field), field(to_field) - field(from_field))); }
    std::string page(std::size_t n, std::size_t size) const { return hex(ByteView(bytes).subspan(field(0x80) + 0x1000 * (n - 1), size)); }
};

File file(const std::string& directives, const std::vector<Bytes>& objects) { return {linking::linear_executable(*linked("format windows vxd option modname=T " + directives, objects).program, Bytes(0x80))}; }

// Locked code with the driver's block in the same class, and code that goes when the driver has begun.
Bytes driver() {
    Object o("a");
    o.segment("_TEXT", "CODE", 0);
    const int locked = o.segment("_LTEXT", "LCODE", 8), data = o.segment("_LDATA", "LCODE", 12), first = o.segment("_ITEXT", "ICODE", 5);
    const int block = o.external("T_DDB"), begin = o.external("begin");
    o.defines("T_DDB", data, 0);
    o.defines("begin", first, 1);
    o.data(locked, Bytes{0xE8, 0, 0, 0, 0, 0xC3, 0, 0});
    o.record(0x9D, {0xA4, 1, 0x56, static_cast<std::uint8_t>(begin)});              // a call into the other object
    o.data(data, Bytes{0, 0, 0, 0, 0x0A, 3, 0x34, 0x12, 1, 0, 0, 0x80});
    o.data(first, Bytes{0xA1, 0, 0, 0, 0});
    o.record(0x9D, {0xE4, 1, 0x56, static_cast<std::uint8_t>(block)});              // the address of the block
    return o.done();
}

}  // namespace

CB_TEST("link.le.an_object_for_each_class", [] {
    const File f = file("export T_DDB.1 segment class 'ICODE' discardable ", {driver()});
    CB_CHECK_EQ(f.field(0) & 0xFFFF, 0x454Cu);
    CB_CHECK_EQ(f.field(0x44), 2u);
    CB_CHECK_EQ(f.object(1), "14 1045 1 1");            // (the segments of this small object are of 16 bits; loaded at once, as nobody said otherwise)
    CB_CHECK_EQ(f.object(2), "5 1055 2 1");
    CB_CHECK_EQ(f.field(0x2C), 5u);
    CB_CHECK_EQ(f.table(0x5C, 0x68), "01030100" "03" "08000000" "00");
    CB_CHECK_EQ(f.table(0x58, 0x5C), "01" "54" "0000" "00");
});

// As in the drivers that came with Windows 95.
CB_TEST("link.le.the_header_is_that_of_windows_own_drivers", [] {
    const File f = file("export T_DDB.1 segment class 'LCODE' preload segment class 'ICODE' loadoncall ", {driver()});
    const auto name_of = [&](std::size_t n) { return hex(ByteView(f.bytes).subspan(f.header() + f.field(0x40) + 24 * n - 4, 4)); };
    CB_CHECK_EQ(name_of(1) + " " + name_of(2), "4c434f44 49434f44");    // (LCOD, ICOD)
    CB_CHECK_EQ(f.field(0x84), 1u);                     // pages to load at once: those of the first
    CB_CHECK_EQ(f.field(0x50), 0u);                     // no resources
    CB_CHECK_EQ(f.field(0x68) + f.field(0x30), f.field(0x78));          // nothing behind the relocations
    CB_CHECK_EQ(f.field(0x80), 0x200u);
    CB_CHECK_EQ(f.field(0x88), f.field(0x80) + 0x1000 + 5);             // the other names, right behind the pages
});

CB_TEST("link.le.relocations", [] {
    const File f = file("export T_DDB.1 ", {driver()});
    CB_CHECK_EQ(f.table(0x68, 0x6C), "00000000" "07000000" "0e000000");
    CB_CHECK_EQ(f.table(0x6C, 0x70), "0800" "0100" "02" "0100" "0700" "0100" "01" "0800");
    CB_CHECK_EQ(f.page(2, 5), "a108000000");
});

CB_TEST("link.le.what_the_drivers_block_says", [] {
    const File f = file("export T_DDB.1 ", {driver()});
    CB_CHECK_EQ(f.field(0xC0), 0x030A1234u);
    CB_CHECK_EQ(f.field(0x10), 0x38000u);               // it may be loaded later
    CB_CHECK_EQ(linking::number_at(linking::linear_executable(*linked("format windows vxd static export T_DDB.1 ", {driver()}).program, Bytes(0x80)), 0x90, 4), 0x28000u);
    const auto flags = [](const std::string& kind) { return linking::number_at(linking::linear_executable(*linked("format windows vxd " + kind + " export T_DDB.1 ", {driver()}).program, Bytes(0x80)), 0x90, 4); };
    CB_CHECK_EQ(flags("physdevice"), 0x28000u);         // (other words for static and dynamic)
    CB_CHECK_EQ(flags("virtdevice"), 0x38000u);
    bool is_refused = false;
    try {
        file("", {driver()});
    } catch (const linking::Fault&) {
        is_refused = true;
    }
    CB_CHECK(is_refused);
});

// As in SBAWE: a second export, and a 0 behind each entry, so that Windows reads the first only.
CB_TEST("link.le.a_numbered_second_export", [] {
    const File f = file("export T_DDB.1 export begin.2 segment class 'ICODE' discardable ", {driver()});
    CB_CHECK_EQ(f.table(0x5C, 0x68), "01030100" "0308000000" "00" "01030200" "0301000000" "00");
    CB_CHECK_EQ(f.field(0x80), 0x200u);
    bool is_refused = false;
    try {
        file("export T_DDB.1 export begin ", {driver()});
    } catch (const linking::Fault&) {
        is_refused = true;
    }
    CB_CHECK(is_refused);
});

// An address over the end of a page stands with both pages.
CB_TEST("link.le.a_relocation_over_two_pages", [] {
    Object o("a");
    const int code = o.segment("_LTEXT", "LCODE", 0x1010);
    const int block = o.external("T_DDB");
    o.defines("T_DDB", code, 0);
    Bytes data{static_cast<std::uint8_t>(code), 0xFE, 0x0F};
    data.insert(data.end(), {0, 0, 0, 0, 0xC3});
    o.record(0xA0, data);
    o.record(0x9D, {0xE4, 0, 0x56, static_cast<std::uint8_t>(block)});
    const File f = file("export T_DDB.1 ", {o.done()});
    CB_CHECK_EQ(f.table(0x6C, 0x70), "0700" "fe0f" "01" "0000" "0700" "feff" "01" "0000");
});

// What LINK 2.50 does with /VXD: an object for each section, all pages from a whole page of the file on.
CB_TEST("link.le.as_link_makes_it", [] {
    CoffObject o;
    const int data = o.section("_LDATA", CoffObject::kData, Bytes{1, 2, 3, 4}), code = o.section("_LTEXT", CoffObject::kCode, Bytes{0xA1, 0, 0, 0, 0, 0xC3});
    const std::uint32_t block = o.symbol("_DDB", data, 0);
    o.symbol("_two", data, 2);
    o.refers(code, 1, block, CoffObject::kAddress);
    const std::string usual = "option likelink32 export _two.9 export _DDB.5 ";
    const File f = file(usual, {o.done()});
    CB_CHECK_EQ(f.field(0x10), 0x8000u);                // (a device of Windows 3.x: nothing was said)
    CB_CHECK_EQ(f.field(0x80), 0x1000u);
    CB_CHECK_EQ(f.object(1), "6 2005 1 1");
    CB_CHECK_EQ(f.object(2), "4 2003 2 1");
    CB_CHECK_EQ(f.field(0x48) - f.field(0x40), 24u * 2);
    CB_CHECK_EQ(f.table(0x5C, 0x68), "02030200" "0302000000" "00" "0300000000" "00");    // (in the order of the directives)
    CB_CHECK_EQ(hex(ByteView(f.bytes).subspan(f.field(0x88), f.field(0x8C))), "045f74776f" "0000" "045f444442" "0100" "00");
    // One object of both: the code first, then the data.
    const File one = file(usual + "option mergesection=_LDATA:ALL, mergesection=_LTEXT:ALL segment _LTEXT discardable ", {o.done()});
    CB_CHECK_EQ(one.field(0x44), 1u);
    CB_CHECK_EQ(one.page(1, 2) + " " + one.object(1), "a106 " "a 2015 1 1");
});

// A section that nobody refers to is no object, but its place in the table stays.
CB_TEST("link.le.room_of_what_was_left_out", [] {
    CoffObject o;
    const int data = o.section("_LDATA", CoffObject::kData, Bytes{1, 2, 3, 4});
    o.section("_LTEXT", CoffObject::kCode, Bytes{0xC3});
    o.section(".text", CoffObject::kCode, Bytes{});
    o.symbol("_DDB", data, 0);
    const File f = file("option likelink32 export _DDB.1 ", {o.done()});
    CB_CHECK_EQ(f.field(0x48) - f.field(0x40), 24u * 2);            // (an empty one counts nowhere)
});
