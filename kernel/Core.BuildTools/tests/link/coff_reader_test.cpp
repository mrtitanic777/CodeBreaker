// Objects of Microsoft's compilers for 32 bits.
#include "build/link/coff_reader.hpp"

#include "build/link/fault.hpp"
#include "core/testing.hpp"
#include "small_coff.hpp"

using namespace small_objects;

CB_TEST("link.coff.sections_names_and_relocations", [] {
    CoffObject o;
    const int code = o.section(".text", CoffObject::kCode, Bytes{0xE8, 0, 0, 0, 0, 0xA1, 0, 0, 0, 0}, 16);
    const int data = o.section(".data", CoffObject::kData, Bytes{1, 2, 3, 4}, 4);
    o.section(".bss", CoffObject::kZeros, Bytes(12), 8);
    o.symbol("_a_long_name", code, 0);
    const std::uint32_t own = o.symbol("_own", data, 2, CoffObject::kStatic), other = o.symbol("_other", 0, 0);
    o.symbol("_common", 0, 20);
    o.refers(code, 1, other, CoffObject::kRelative);
    o.refers(code, 6, own, CoffObject::kAddress);
    const Bytes file = o.done();
    CB_CHECK(linking::is_coff(file));

    const linking::ObjectModule m = linking::read_coff(file, "a.obj");
    CB_CHECK_EQ(m.called(), "a.obj(a.obj)");
    CB_CHECK_EQ(m.segments.size(), 3u);
    CB_CHECK_EQ(m.segments.at(0).alignment, 16u);
    CB_CHECK_EQ(m.segments.at(2).size, 12u);
    CB_CHECK(m.segments.at(2).bytes.empty());
    CB_CHECK_EQ(m.publics.size(), 1u);
    CB_CHECK_EQ(m.publics.at(0).name, "_a_long_name");
    CB_CHECK_EQ(m.externals.at(0).name, "_other");
    CB_CHECK_EQ(m.externals.at(1).common_size.value_or(0), 20u);
    const auto& fixups = m.segments.at(0).fixups;
    CB_CHECK_EQ(fixups.size(), 2u);
    CB_CHECK(fixups.at(0).is_relative && fixups.at(0).target.kind == linking::Reference::Kind::External);
    CB_CHECK(!fixups.at(1).is_relative && fixups.at(1).target.kind == linking::Reference::Kind::Segment);
    CB_CHECK_EQ(fixups.at(1).displacement, 2u);
});

// Words for the linker that are not in the file, though the section says how long they are.
CB_TEST("link.coff.words_that_are_not_there", [] {
    CoffObject o;
    o.section(".drectve", CoffObject::kForLinker, cb::to_bytes("-defaultlib:x "));
    Bytes file = o.done();
    constexpr std::size_t kSize = 20 + 16, kPlace = 20 + 20;
    CB_CHECK_EQ(linking::read_coff(file, "a.obj").libraries.size(), 1u);
    linking::put_at(file, kSize, 0x7FFFFFFF, 4);
    linking::put_at(file, kPlace, 0, 4);
    CB_CHECK(linking::read_coff(file, "a.obj").libraries.empty());
});

CB_TEST("link.coff.what_stands_apart", [] {
    CoffObject o;
    o.apart("_f", 2, Bytes{0xC3});
    o.apart("_g", 1, Bytes{0xC3});
    const linking::ObjectModule m = linking::read_coff(o.done(), "a.obj");
    CB_CHECK(m.segments.at(0).apart.has_value() && m.segments.at(1).apart.has_value());
    CB_CHECK_EQ(m.segments.at(0).apart->name, "_f");
    CB_CHECK(m.segments.at(0).apart->choice == linking::Apart::Choice::Any);
    CB_CHECK(m.segments.at(1).apart->choice == linking::Apart::Choice::Only);
});

CB_TEST("link.coff.words_for_the_linker", [] {
    linking::ObjectModule m;
    linking::read_words_for_linker("-defaultlib:LIBC -?merge:.CRT=.data /EXPORT:_f,@3,NONAME -export:_x=_y,DATA -include:_z -entry:main -unknown:1", m);
    CB_CHECK_EQ(m.libraries.at(0), "LIBC");
    CB_CHECK_EQ(m.merged_sections.at(0).first + " " + m.merged_sections.at(0).second, ".CRT .data");
    CB_CHECK_EQ(m.exports.at(0).name + " " + m.exports.at(0).internal, "f _f");
    CB_CHECK_EQ(m.exports.at(0).ordinal.value_or(0), 3);
    CB_CHECK(m.exports.at(0).has_no_name);
    CB_CHECK_EQ(m.exports.at(1).internal, "_y");
    CB_CHECK(m.exports.at(1).is_data);
    CB_CHECK_EQ(m.wanted.at(0), "_z");
    CB_CHECK_EQ(m.entry, "main");
});

CB_TEST("link.coff.a_damaged_object_is_a_fault", [] {
    CoffObject o;
    o.section(".text", CoffObject::kCode, Bytes{1, 2, 3, 4});
    o.symbol("_f", 1, 0);
    const Bytes whole = o.done();
    constexpr std::size_t kHeader = 20;
    for (std::size_t size = kHeader; size + 4 < whole.size(); ++size) CB_CHECK_THROWS_AS(linking::Fault, linking::read_coff(cb::ByteView(whole).first(size), "a.obj"));
});
