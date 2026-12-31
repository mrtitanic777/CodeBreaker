// What the linker keeps once of several files (build/front/object_file.hpp).
#include <algorithm>
#include <string>

#include "build/front/object_file.hpp"
#include "build/link/omf_reader.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

CB_TEST("front_object_file.what_is_kept_once_in_omf", [] {
    using Kind = ObjectFile::Section::Kind;
    ObjectFile f;
    f.source = "a.cpp";
    f.sections = {{"_TEXT", "CODE", Kind::Code, 2, false, false, false, {0xE8, 0, 0, 0xC3}, 0, {{1, ObjectFile::Reference::Kind::Relative16, 1, -1}}, {}},
                  {"_DATA", "DATA", Kind::Data, 2, true, false, false, {}, 0, {}, {}},
                  {"_TEXT", "CODE", Kind::Code, 2, false, true, false, {0x33, 0xC0, 0xC3}, 0, {}, {}}};
    ObjectFile::Symbol caller, once;
    caller.name = "caller";
    caller.kind = once.kind = ObjectFile::Symbol::Kind::Defined;
    caller.is_function = once.is_function = true;
    caller.section = 0;
    once.name = "once";
    once.section = 2;
    f.symbols = {caller, once};
    const auto text = [&] {
        const std::vector<std::uint8_t> b = f.as_omf();
        return std::string(b.begin(), b.end());
    };
    // As Microsoft C++ 1.52c writes them: any of them, in segment 1 for near code, wherever there is room for far code.
    const auto has = [&](std::initializer_list<int> bytes) {
        std::string s;
        for (const int b : bytes) s += static_cast<char>(b);
        return text().find(s) != std::string::npos;
    };
    CB_CHECK(has({0xC2, 13, 0, 0, 0x10, 0, 0, 0, 0, 0, 1, 7, 0x33, 0xC0, 0xC3}));
    CB_CHECK(has({0xBC, 3, 0, 7, 0}));
    CB_CHECK(has({0x84, 1, 0x56, 1}));          // the call reaches it by its name
    f.symbols[1].is_far = true;
    CB_CHECK(has({0xC2, 11, 0, 0, 0x11, 2, 0, 0, 0, 7, 0x33, 0xC0, 0xC3}));
    // What nobody in the file needs is not named: LINK leaves such a function out. One that stands in for another is.
    f.sections[0].references.clear();
    CB_CHECK(!has({0xBC}));
    ObjectFile::Symbol other;
    other.name = "other";
    other.kind = ObjectFile::Symbol::Kind::External;
    other.stand_in = 1;
    f.symbols.push_back(other);
    CB_CHECK(has({0xBC, 3, 0, 7, 0}));
});

// The two marks of a floating-point instruction with a segment register of its own, over each end that a record of data may have.
CB_TEST("front_object_file.places_one_byte_apart_are_not_divided", [] {
    using Place = ObjectFile::Reference::Kind;
    ObjectFile f;
    f.source = "a.c";
    ObjectFile::Symbol first, second;
    first.name = "FIARQQ";
    second.name = "FJARQQ";
    f.symbols = {first, second};
    for (std::uint32_t at = 990; at < 1005; ++at) {
        f.sections = {{"_TEXT", "CODE", ObjectFile::Section::Kind::Code, 2, false, false, false, std::vector<std::uint8_t>(1100), 0, {{at, Place::Offset16, 0, -1}, {at + 1, Place::Offset16, 1, -1}}, {}}};
        const cb::build::linking::ObjectModule read = cb::build::linking::read_omf(f.as_omf(), "a.obj");      // (it refuses a fixup behind its bytes)
        CB_CHECK_EQ(read.segments.at(0).fixups.size(), 2u);
        CB_CHECK_EQ(read.segments.at(0).fixups.at(0).offset, at);
        CB_CHECK_EQ(read.segments.at(0).fixups.at(1).offset, at + 1);
    }
});

// Offsets of 4 bytes, record types that are odd, and every place reached in the flat model.
CB_TEST("front_object_file.omf_of_32_bits", [] {
    using Kind = ObjectFile::Section::Kind;
    using Place = ObjectFile::Reference::Kind;
    ObjectFile f;
    f.is_32 = true;
    f.source = "a.c";
    f.sections = {{"_TEXT", "CODE", Kind::Code, 1, false, false, false, {0xE8, 0, 0, 0, 0, 0xA1, 4, 0, 0, 0}, 0, {{1, Place::Relative32, 1, -1}, {6, Place::Offset32, 2, -1}}, {{5, 7}}},
                  {"_DATA", "DATA", Kind::Data, 4, true, false, false, std::vector<std::uint8_t>(0x12000), 0, {}, {}}};
    ObjectFile::Symbol start, other, value;
    start.name = "start";
    start.kind = value.kind = ObjectFile::Symbol::Kind::Defined;
    start.section = 0;
    other.name = "other";
    value.name = "value";
    value.section = 1;
    value.offset = 0x11000;
    f.symbols = {start, other, value};
    const std::vector<std::uint8_t> b = f.as_omf();
    const std::string text(b.begin(), b.end());
    const auto has = [&](std::initializer_list<int> bytes) {
        std::string s;
        for (const int v : bytes) s += static_cast<char>(v);
        return text.find(s) != std::string::npos;
    };
    CB_CHECK(has({0x99, 9, 0, 0x29, 10, 0, 0, 0}));                                 // a segment of 32 bits, of 10 bytes
    CB_CHECK(has({0x99, 9, 0, 0xA9, 0, 0x20, 1, 0}));                               // more than 64K
    CB_CHECK(has({0x91, 14, 0, 1, 2, 5, 'v', 'a', 'l', 'u', 'e', 0, 0x10, 1, 0}));  // (5 bytes of a name, 4 of an offset)
    CB_CHECK(has({0xA1, 16, 0, 1, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0xA1, 4, 0x10, 1, 0}));
    CB_CHECK(has({0x9D, 11, 0, 0xA4, 1, 0x16, 2, 1, 0xE4, 6, 0x14, 2, 2}));         // from the next instruction on, by name; an address, by segment
    CB_CHECK(has({0x95, 9, 0, 0, 1, 7, 0, 5, 0, 0, 0}));
});

// A name that leads to another where no module defines it.
CB_TEST("front_object_file.weak_names", [] {
    using Kind = ObjectFile::Section::Kind;
    ObjectFile f;
    f.source = "a.cpp";
    f.sections = {{"_TEXT", "CODE", Kind::Code, 2, false, false, false, {0xC3}, 0, {}, {}},
                  {"_DATA", "DATA", Kind::Data, 2, true, false, false, {}, 0, {}, {}}};
    ObjectFile::Symbol other, weak;
    weak.name = "weak";
    weak.stand_in = 1;
    other.name = "other";
    f.symbols = {weak, other};
    const auto has = [](const std::vector<std::uint8_t>& b, std::initializer_list<int> bytes) {
        std::string s;
        for (const int c : bytes) s += static_cast<char>(c);
        return std::string(b.begin(), b.end()).find(s) != std::string::npos;
    };
    CB_CHECK(has(f.as_omf(), {0x88, 5, 0, 0, 0xA8, 1, 2}));
    // (the file's name, 2 sections with their sizes: the first name is the 7th entry, the other behind its second half)
    CB_CHECK(has(f.as_coff(), {'w', 'e', 'a', 'k', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 105, 1, 8, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'o', 't', 'h', 'e', 'r'}));
});

// A name further in than the start of its common section (a table of virtual functions behind the address of its class's record): code and data that
// refer to it have the distance.
CB_TEST("front_object_file.a_name_inside_what_is_kept_once", [] {
    using Kind = ObjectFile::Section::Kind;
    using Place = ObjectFile::Reference::Kind;
    ObjectFile f;
    f.is_32 = true;
    f.source = "a.cpp";
    f.sections = {{"_TEXT", "CODE", Kind::Code, 1, false, false, false, {0xC7, 0x00, 0, 0, 0, 0}, 0, {{2, Place::Offset32, 1, -1}}, {}},
                  {"_DATA", "DATA", Kind::Data, 4, true, false, false, {8, 0, 0, 0}, 0, {{0, Place::Offset32, 1, -1}}, {}},
                  {"_DATA", "DATA", Kind::Data, 4, true, true, false, {1, 1, 1, 1, 2, 2, 2, 2}, 0, {}, {}}};
    ObjectFile::Symbol start, table;
    start.name = "start";
    start.kind = table.kind = ObjectFile::Symbol::Kind::Defined;
    start.section = 0;
    table.name = "table";
    table.section = 2;
    table.offset = 4;
    f.symbols = {start, table};
    const std::vector<std::uint8_t> b = f.as_omf();
    const auto has = [&](std::initializer_list<std::uint8_t> bytes) { return !std::ranges::search(b, bytes).empty(); };
    CB_CHECK(has({0xC7, 0x00, 4, 0, 0, 0}));
    CB_CHECK(has({0, 0, 0, 0, 12, 0, 0, 0}));
});
