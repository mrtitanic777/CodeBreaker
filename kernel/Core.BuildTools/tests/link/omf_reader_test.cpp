// Objects in Intel's format read.
#include "small_objects.hpp"

#include "build/link/fault.hpp"
#include "core/testing.hpp"

using namespace small_objects;

CB_TEST("link.omf.segments_names_and_fixups", [] {
    Object o("a.c");
    const int code = o.segment("_TEXT", "CODE", 8);
    const int data = o.segment("_DATA", "DATA", 4, Object::kParagraph);
    o.group("DGROUP", {data});
    const int other = o.external("other");
    o.defines("mine", code, 5);
    o.defines("number", 0, 0x1234);
    o.data(code, Bytes{0x9A, 0, 0, 0, 0});
    o.refers(1, 3, other);
    const linking::ObjectModule m = linking::read_omf(o.done(code), "a.obj");

    CB_CHECK_EQ(m.name, "a.c");
    CB_CHECK_EQ(m.called(), "a.obj(a.obj)");
    CB_CHECK_EQ(m.segments.size(), 2u);
    CB_CHECK_EQ(m.segments[0].name + " " + m.segments[0].class_name, "_TEXT CODE");
    CB_CHECK_EQ(m.segments[0].size, 8u);
    CB_CHECK_EQ(m.segments[0].bytes.size(), 5u);
    CB_CHECK_EQ(m.segments[1].alignment, 16u);
    CB_CHECK(m.groups.at(0).segments == std::vector<std::size_t>{1});
    CB_CHECK_EQ(m.publics.at(0).offset, 5u);
    CB_CHECK(!m.publics.at(1).segment.has_value());
    CB_CHECK_EQ(m.externals.at(0).name, "other");
    CB_CHECK(m.start.has_value());
    const linking::Fixup& f = m.segments[0].fixups.at(0);
    CB_CHECK(f.place == linking::Fixup::Place::Far16);
    CB_CHECK_EQ(f.offset, 1u);
    CB_CHECK(!f.is_relative);
});

// Three times a word: the fixup in it is one for each.
CB_TEST("link.omf.a_fixup_in_repeated_data", [] {
    Object o("a.asm");
    const int data = o.segment("_DATA", "DATA", 6);
    const int other = o.external("other");
    o.record(0xA2, Bytes{static_cast<std::uint8_t>(data), 0, 0, 3, 0, 0, 0, 2, 0, 0});
    o.refers(5, 1, other);
    const linking::ObjectModule m = linking::read_omf(o.done(), "a.obj");
    std::string places;
    for (const linking::Fixup& f : m.segments[0].fixups) places += std::format("{} ", f.offset);
    CB_CHECK_EQ(places, "0 2 4 ");
    CB_CHECK_EQ(hex(m.segments[0].bytes), "000000000000");
});

CB_TEST("link.omf.what_stands_apart_and_what_comments_say", [] {
    Object o("a.c");
    const int code = o.segment("_TEXT", "CODE", 0);
    o.apart("near_one", 0x10, code, Bytes{0xC3});
    o.apart("far_one", 0x01, 0, Bytes{0xCB}, 4);
    o.comment(0x9F, "slib");
    o.comment(0x9E, "");
    const linking::ObjectModule m = linking::read_omf(o.done(), "a.obj");
    CB_CHECK_EQ(m.segments.size(), 3u);
    CB_CHECK_EQ(m.segments[1].name, "_TEXT");
    CB_CHECK(m.segments[1].apart->choice == linking::Apart::Choice::Any);
    CB_CHECK(m.segments[2].apart->room == linking::Apart::Room::FarCode);
    CB_CHECK(m.segments[2].apart->choice == linking::Apart::Choice::Only);
    CB_CHECK(m.segments[2].apart->is_local);
    CB_CHECK(m.libraries == std::vector<std::string>{"slib"});
    CB_CHECK(m.wants_dos_order);
});

// What LINK 5.60 makes of each.
CB_TEST("link.omf.a_type_gives_an_external_name_its_size", [] {
    Object o("a.c");
    o.record(0x8E, {0, 0, 0x80});                                   // 1: nothing it knows
    o.record(0x8E, {0, 0, 0x62, 0x7B, 9});                          // 2: near, 9 bits
    o.record(0x8E, {0, 0, 0x62, 0x77, 0x81, 0x40, 0x1F});           // 3: near, 8000 bits
    o.record(0x8E, {0, 0, 0x61, 0x77, 0x81, 0x2C, 0x01, 2});        // 4: far, 300 of type 2
    for (std::uint8_t type = 0; type <= 5; ++type) o.record(0x8C, {1, static_cast<std::uint8_t>('a' + type), type});
    const std::vector<linking::ExternalName> names = linking::read_omf(o.done(), "a.obj").externals;
    CB_CHECK_EQ(names.size(), 6u);
    for (const std::size_t plain : {0, 1, 5}) CB_CHECK(!names.at(plain).common_size);
    CB_CHECK(names.at(2).common_size == 2u && !names.at(2).is_far_common);
    CB_CHECK(names.at(3).common_size == 1000u && !names.at(3).is_far_common);
    CB_CHECK(names.at(4).common_size == 600u && names.at(4).is_far_common);
});

// LINK 5.60 says L1101 (invalid object module) to it.
CB_TEST("link.omf.a_fixup_whose_bytes_are_in_the_next_record_is_refused", [] {
    const auto object = [](bool is_divided) {
        Object o("a.c");
        const int code = o.segment("_TEXT", "CODE", 4), other = o.external("other");
        o.data(code, is_divided ? Bytes{0x90, 0x90} : Bytes{0x90, 0x90, 0x34, 0x12});
        o.refers(2, 1, other);
        o.record(0xA0, {static_cast<std::uint8_t>(code), 2, 0, 0x34, 0x12});
        return o.done();
    };
    CB_CHECK_EQ(linking::read_omf(object(false), "a.obj").segments[0].fixups.size(), 1u);
    CB_CHECK_THROWS_AS(linking::Fault, linking::read_omf(object(true), "a.obj"));
});

CB_TEST("link.omf.damaged_objects_are_refused", [] {
    Object o("a.c");
    const int code = o.segment("_TEXT", "CODE", 2);
    o.data(code, Bytes{1, 2, 3});           // (more than the segment holds)
    CB_CHECK_THROWS_AS(linking::Fault, linking::read_omf(o.done(), "a.obj"));
    Bytes cut = Object("a.c").done();
    cut.resize(cut.size() - 3);
    CB_CHECK_THROWS_AS(linking::Fault, linking::read_omf(cut, "a.obj"));
    CB_CHECK(!linking::is_omf(cb::as_bytes("MZ")));
});
