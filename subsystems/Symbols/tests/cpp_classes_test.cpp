// Tests of symbols/cpp_classes on images written out word by word in the layout Microsoft's PowerPC compilers use for
// run-time type information (type descriptors in .data; hierarchy descriptors, locators and virtual tables in .rdata). A real
// Xbox 360 program is too large to keep as test data; the layout here is the one the module's comment describes, and every
// expected answer was worked out by hand from it. The classes: CBase (two virtual functions), CDerived (overrides nothing
// but adds one, and has a slot the function starts do not know), CIface, CMulti (derives CBase and CIface: a second table
// for the CIface sub-object at offset 8), CUnrelated (shares a merged body with CIface).
//
// A byte that is not ASCII in a decorated name becomes U+FFFD (per byte); `functions` is kept sorted by address.
#include "symbols/cpp_classes.hpp"

#include <algorithm>

#include <nlohmann/json.hpp>

#include "core/testing.hpp"
#include "formats/xboxone_test_image.hpp"

namespace cc = cb::symbols::cpp_classes;
namespace cx = cb::symbols::cpp_classes::x64;
using cb::Bytes;

namespace {

constexpr std::uint32_t kRdata = 0x82000000, kData = 0x82100000, kText = 0x82200000;
constexpr std::uint32_t kTypeInfoVftable = 0x82000004;

// A section of memory written word by word (big-endian), with an allocator.
class Section {
public:
    Section(std::uint32_t base, std::size_t size) : base_(base), bytes_(size, 0) {}
    std::uint32_t alloc(std::size_t words) {
        const std::uint32_t at = base_ + static_cast<std::uint32_t>(used_);
        used_ += 4 * words;
        return at;
    }
    void set(std::uint32_t address, std::uint32_t value) {
        const std::size_t at = address - base_;
        for (int i = 0; i < 4; ++i) bytes_[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
    }
    void text(std::uint32_t address, std::string_view s) { std::copy(s.begin(), s.end(), bytes_.begin() + static_cast<std::ptrdiff_t>(address - base_)); }
    cc::Image::Memory memory() const { return {base_, bytes_}; }
    std::uint32_t used() const { return static_cast<std::uint32_t>(used_); }

private:
    std::uint32_t base_;
    Bytes bytes_;
    std::size_t used_ = 0;
};

struct ClassSpec {
    std::string name;                     // "CBase"
    std::uint32_t td = 0;
    std::vector<std::uint32_t> bcd;       // the base class descriptors of the hierarchy, the class itself first
    std::uint32_t chd = 0;
    std::uint32_t locator0 = 0;
};

class Rtti {
public:
    Rtti() : rdata_(kRdata, 0x800), data_(kData, 0x200) {}

    // The type descriptor of a class: type_info's vftable, a zero word, the decorated name.
    std::uint32_t descriptor(const std::string& decorated, std::uint32_t vftable = kTypeInfoVftable) {
        const std::uint32_t td = data_.alloc(8);
        data_.set(td, vftable);
        data_.set(td + 4, 0);
        data_.text(td + 8, decorated);
        return td;
    }
    // A base class descriptor.
    std::uint32_t base(std::uint32_t td, std::uint32_t contained, std::int32_t mdisp, std::int32_t pdisp = -1, std::int32_t vdisp = 0, std::uint32_t attributes = 0) {
        const std::uint32_t bcd = rdata_.alloc(6);
        rdata_.set(bcd, td), rdata_.set(bcd + 4, contained), rdata_.set(bcd + 8, static_cast<std::uint32_t>(mdisp));
        rdata_.set(bcd + 12, static_cast<std::uint32_t>(pdisp)), rdata_.set(bcd + 16, static_cast<std::uint32_t>(vdisp));
        rdata_.set(bcd + 20, attributes);
        return bcd;
    }
    // The class hierarchy descriptor over base descriptors (the class first).
    std::uint32_t hierarchy(const std::vector<std::uint32_t>& bcds, std::uint32_t attributes = 0) {
        const std::uint32_t array = rdata_.alloc(bcds.size());
        for (std::size_t i = 0; i < bcds.size(); ++i) rdata_.set(array + 4 * static_cast<std::uint32_t>(i), bcds[i]);
        const std::uint32_t chd = rdata_.alloc(4);
        rdata_.set(chd, 0), rdata_.set(chd + 4, attributes), rdata_.set(chd + 8, static_cast<std::uint32_t>(bcds.size())), rdata_.set(chd + 12, array);
        return chd;
    }
    // A complete object locator, then the table it heads: returns the address of the first slot.
    std::uint32_t table(std::uint32_t offset, std::uint32_t td, std::uint32_t chd, const std::vector<std::uint32_t>& slots) {
        const std::uint32_t locator = rdata_.alloc(5);
        rdata_.set(locator, 0), rdata_.set(locator + 4, offset), rdata_.set(locator + 8, 0), rdata_.set(locator + 12, td), rdata_.set(locator + 16, chd);
        const std::uint32_t pointer = rdata_.alloc(1 + slots.size());
        rdata_.set(pointer, locator);
        for (std::size_t i = 0; i < slots.size(); ++i) rdata_.set(pointer + 4 + 4 * static_cast<std::uint32_t>(i), slots[i]);
        rdata_.alloc(1);   // a zero word after the table
        return pointer + 4;
    }
    cc::Image image(std::set<std::uint32_t> starts) const {
        cc::Image img;
        img.sections = {{".data", kData, 0x200}, {".rdata", kRdata, 0x800}, {".text", kText, 0x1000}};
        img.code_begin = kText, img.code_end = kText + 0x1000;
        img.function_starts = std::move(starts);
        img.memory = {data_.memory(), rdata_.memory()};
        return img;
    }

private:
    Section rdata_, data_;
};

constexpr std::uint32_t kF1 = kText + 0x10, kF2 = kText + 0x20, kG = kText + 0x30, kX = kText + 0x50, kI1 = kText + 0x60,
                        kM1 = kText + 0x70, kJ = kText + 0x80, kS = kText + 0x90;

struct Program {
    Rtti rtti;
    std::uint32_t base_table = 0, derived_table = 0, iface_table = 0, multi_table0 = 0, multi_table8 = 0, unrelated_table = 0;
    cc::Image image;

    Program() {
        const std::uint32_t stray_td = rtti.descriptor(".?AVStray@@", 0x1111);   // not a type_info descriptor: ignored
        (void)stray_td;
        const std::uint32_t td_base = rtti.descriptor(".?AVCBase@@"), td_derived = rtti.descriptor(".?AVCDerived@@");
        const std::uint32_t td_iface = rtti.descriptor(".?AVCIface@@"), td_multi = rtti.descriptor(".?AVCMulti@@");
        const std::uint32_t td_unrelated = rtti.descriptor(".?AVCUnrelated@@");
        // base class descriptors: (the class itself, contained bases, member displacement)
        const std::uint32_t b_base = rtti.base(td_base, 0, 0), b_iface = rtti.base(td_iface, 0, 0);
        const std::uint32_t b_derived = rtti.base(td_derived, 1, 0), b_multi = rtti.base(td_multi, 2, 0);
        const std::uint32_t b_unrelated = rtti.base(td_unrelated, 0, 0);
        const std::uint32_t b_base_in_derived = rtti.base(td_base, 0, 0), b_base_in_multi = rtti.base(td_base, 0, 0);
        const std::uint32_t b_iface_in_multi = rtti.base(td_iface, 0, 8);
        const std::uint32_t h_base = rtti.hierarchy({b_base}), h_iface = rtti.hierarchy({b_iface});
        const std::uint32_t h_derived = rtti.hierarchy({b_derived, b_base_in_derived});
        const std::uint32_t h_multi = rtti.hierarchy({b_multi, b_base_in_multi, b_iface_in_multi}, 1);
        const std::uint32_t h_unrelated = rtti.hierarchy({b_unrelated});
        base_table = rtti.table(0, td_base, h_base, {kF1, kF2});
        // CDerived: f1 inherited; slot 1 is a function nobody started (the layout requires it); then its own g
        derived_table = rtti.table(0, td_derived, h_derived, {kF1, kX, kG});
        iface_table = rtti.table(0, td_iface, h_iface, {kI1, kS});
        multi_table0 = rtti.table(0, td_multi, h_multi, {kF1, kM1});
        multi_table8 = rtti.table(8, td_multi, h_multi, {kI1, kJ});
        unrelated_table = rtti.table(0, td_unrelated, h_unrelated, {kS});
        image = rtti.image({kF1, kF2, kG, kI1, kM1, kJ, kS});
    }
};

}  // namespace

CB_TEST("symbols.cpp_classes.the_image_reads_words_and_bytes", [] {
    cc::Image img;
    img.memory = {{0x1000, {0x12, 0x34, 0x56, 0x78, 0x9A}}};
    CB_CHECK_EQ(img.word(0x1000).value_or(0), std::uint32_t{0x12345678});
    CB_CHECK_EQ(img.word(0x1001).value_or(0), std::uint32_t{0x3456789A});
    CB_CHECK(!img.word(0x1002).has_value());    // a word must lie wholly in the memory
    CB_CHECK(!img.word(0xFFF).has_value());
    CB_CHECK(!img.word(0x2000).has_value());
    CB_CHECK_EQ(img.bytes_at(0x1001, 100).size(), std::size_t{4});
    CB_CHECK_EQ(img.bytes_at(0x1000, 2).size(), std::size_t{2});
    CB_CHECK(img.bytes_at(0x1005, 2).empty());
});

CB_TEST("symbols.cpp_classes.finds_classes_bases_and_tables", [] {
    const Program p;
    const cc::Classes c = cc::find_classes(p.image);
    CB_CHECK_EQ(c.classes.size(), std::size_t{5});   // Stray has another type_info vftable: it is no class
    CB_CHECK(!c.classes.contains("Stray"));
    const cc::Class& base = c.classes.at("CBase");
    CB_CHECK_EQ(base.decorated, ".?AVCBase@@");
    CB_CHECK(base.bases.empty());
    CB_CHECK_EQ(base.vtables.size(), std::size_t{1});
    CB_CHECK_EQ(base.vtables[0].address, p.base_table);
    CB_CHECK_EQ(base.vtables[0].offset, std::uint32_t{0});
    CB_CHECK(!base.vtables[0].for_base.has_value());
    CB_CHECK((base.vtables[0].slots == std::vector<std::uint32_t>{kF1, kF2}));

    const cc::Class& derived = c.classes.at("CDerived");
    CB_CHECK_EQ(derived.bases.size(), std::size_t{1});
    CB_CHECK_EQ(derived.bases[0].name, "CBase");
    CB_CHECK_EQ(derived.bases[0].pdisp, -1);
    // slot 1 is not a function start, so the table first stops at one slot; the layout rule (CBase's table has two) takes it
    CB_CHECK((derived.vtables[0].slots == std::vector<std::uint32_t>{kF1, kX, kG}));

    const cc::Class& multi = c.classes.at("CMulti");
    CB_CHECK_EQ(multi.bases.size(), std::size_t{2});
    CB_CHECK_EQ(multi.bases[1].name, "CIface");
    CB_CHECK_EQ(multi.bases[1].mdisp, 8);
    CB_CHECK_EQ(multi.vtables.size(), std::size_t{2});
    CB_CHECK_EQ(multi.vtables[0].offset, std::uint32_t{0});     // sorted by offset
    CB_CHECK(!multi.vtables[0].for_base.has_value());
    CB_CHECK_EQ(multi.vtables[1].offset, std::uint32_t{8});
    CB_CHECK_EQ(multi.vtables[1].address, p.multi_table8);
    CB_CHECK(multi.vtables[1].for_base.has_value());
    CB_CHECK_EQ(*multi.vtables[1].for_base, "CIface");
    CB_CHECK((multi.vtables[1].slots == std::vector<std::uint32_t>{kI1, kJ}));
    // the classes are in the order their locators are in the image
    std::vector<std::string> names;
    for (const auto& [name, k] : c.classes) names.push_back(name);
    CB_CHECK((names == std::vector<std::string>{"CBase", "CDerived", "CIface", "CMulti", "CUnrelated"}));
});

CB_TEST("symbols.cpp_classes.finds_functions_the_layout_requires", [] {
    const Program p;
    const cc::Classes c = cc::find_classes(p.image);
    CB_CHECK_EQ(c.found.size(), std::size_t{1});
    CB_CHECK_EQ(c.found[0].class_name, "CDerived");
    CB_CHECK_EQ(c.found[0].vtable, p.derived_table);
    CB_CHECK_EQ(c.found[0].slot, std::size_t{1});
    CB_CHECK_EQ(c.found[0].address, kX);
});

CB_TEST("symbols.cpp_classes.names_each_function_by_the_class_that_introduces_it", [] {
    const Program p;
    const cc::Classes c = cc::find_classes(p.image);
    auto named = [&](std::uint32_t f) { return c.functions.find(f) == c.functions.end() ? std::string("-") : c.functions.at(f).class_name + " " + c.functions.at(f).label; };
    CB_CHECK_EQ(named(kF1), "CBase vf0");          // inherited by CDerived and CMulti: the class every one derives from
    CB_CHECK_EQ(named(kF2), "CBase vf1");
    CB_CHECK_EQ(named(kX), "CDerived vf1");        // found by layout, introduced in slot 1
    CB_CHECK_EQ(named(kG), "CDerived vf2");
    CB_CHECK_EQ(named(kM1), "CMulti vf1");
    CB_CHECK_EQ(named(kI1), "CIface vf0");         // in CIface's own table and CMulti's sub-object table
    CB_CHECK_EQ(named(kJ), "CMulti vf1_off8");     // introduced in the table of a sub-object
    CB_CHECK_EQ(named(kS), "-");                   // a merged body shared by unrelated classes: no class
    CB_CHECK_EQ(c.functions.size(), std::size_t{7});
});

CB_TEST("symbols.cpp_classes.an_image_without_rtti_has_no_classes", [] {
    cc::Image img;
    img.sections = {{".rdata", kRdata, 0x100}, {".text", kText, 0x100}};
    img.memory = {{kRdata, Bytes(0x100, 0)}};
    const cc::Classes c = cc::find_classes(img);
    CB_CHECK(c.classes.empty());
    CB_CHECK(c.functions.empty());
    CB_CHECK(c.found.empty());
    // nothing at all
    CB_CHECK(cc::find_classes(cc::Image{}).classes.empty());
});

CB_TEST("symbols.cpp_classes.a_damaged_hierarchy_is_not_a_class", [] {
    // the type descriptor is there, but its hierarchy descriptor claims 300 bases
    Rtti again;
    const std::uint32_t td2 = again.descriptor(".?AVCBroken@@");
    const std::uint32_t b2 = again.base(td2, 0, 0);
    const std::uint32_t chd2 = again.hierarchy({b2});
    again.table(0, td2, chd2, {kF1});
    cc::Image good = again.image({kF1});
    CB_CHECK_EQ(cc::find_classes(good).classes.size(), std::size_t{1});
    for (auto& m : good.memory) {
        if (m.address == kRdata) {
            const std::size_t at = chd2 + 8 - kRdata;
            m.bytes[at + 2] = 1, m.bytes[at + 3] = 44;
        }
    }
    CB_CHECK(cc::find_classes(good).classes.empty());
});

CB_TEST("symbols.cpp_classes.summary_and_json", [] {
    // one class, two virtual functions
    Rtti rtti;
    const std::uint32_t td = rtti.descriptor(".?AVCBase@@");
    const std::uint32_t chd = rtti.hierarchy({rtti.base(td, 0, 0)});
    const std::uint32_t table = rtti.table(0, td, chd, {kF1, kF2});
    const cc::Classes c = cc::find_classes(rtti.image({kF1, kF2}));
    CB_CHECK_EQ(cc::summary(c, "game.xex"),
                "game.xex: 1 classes, 1 virtual function tables, 2 virtual functions named by class, 0 functions found by layout\n" +
                    std::format("  {:<40} bases: \n", "CBase"));
    const std::string expected = std::format(
        "{{\n \"classes\": [\n  {{\n   \"name\": \"CBase\",\n   \"mangled\": \".?AVCBase@@\",\n   \"bases\": [],\n   \"vtables\": [\n    {{\n"
        "     \"address\": {},\n     \"offset\": 0,\n     \"for\": null,\n     \"slots\": [\n      {},\n      {}\n     ]\n    }}\n   ]\n  }}\n ],\n"
        " \"functions\": {{\n  \"{:08X}\": [\n   \"CBase\",\n   \"vf0\"\n  ],\n  \"{:08X}\": [\n   \"CBase\",\n   \"vf1\"\n  ]\n }},\n \"found\": []\n}}\n",
        table, kF1, kF2, kF1, kF2);
    CB_CHECK_EQ(cc::to_json(c), expected);
    // and it is JSON
    const nlohmann::json parsed = nlohmann::json::parse(cc::to_json(c));
    CB_CHECK_EQ(parsed.at("classes").at(0).at("vtables").at(0).at("slots").size(), std::size_t{2});
    // none
    CB_CHECK_EQ(cc::to_json(cc::Classes{}), "{\n \"classes\": [],\n \"functions\": {},\n \"found\": []\n}\n");
});

CB_TEST("symbols.cpp_classes.summary_lists_the_deepest_classes", [] {
    const Program p;
    const cc::Classes c = cc::find_classes(p.image);
    const std::string s = cc::summary(c, "p.xex");
    CB_CHECK(s.starts_with("p.xex: 5 classes, 6 virtual function tables, 7 virtual functions named by class, 1 functions found by layout\n"));
    // CMulti has two bases, CDerived one, then the rest in the order they were found
    const std::size_t multi = s.find("CMulti"), derived = s.find("CDerived  "), base = s.find("  CBase ");
    CB_CHECK(multi != std::string::npos && derived != std::string::npos && base != std::string::npos);
    CB_CHECK(multi < derived && derived < base);
    CB_CHECK(s.find("bases: CBase, CIface") != std::string::npos);
});

// ---- an x64 program
//
// The x64 reader on testdata/x64_classes/shapes.exe, a small C++ program built from shapes.cpp beside it with
// Visual C++ x64 (cl /O2 /GR /EHsc /MD): Shape (abstract), Rect : Shape, Square : Rect, Circle : Shape, Named, and Label : Rect, Named
// (a second table for the Named sub-object). Every expected answer is read off the source: a table has the class's virtual
// functions in declaration order, a base's first, the destructor where it is declared.

namespace {

cx::Classes cx64_shapes() {
    return cx::find_classes(cb::formats::pe::Image::open(cb::testing::data_path("symbols/testdata/x64_classes/shapes.exe")));
}

const cx::Class& cx64_named(const cx::Classes& c, const std::string& decorated) {
    const cx::Class* k = c.classes.find(decorated);
    CB_CHECK(k != nullptr);
    return *k;
}

}  // namespace

CB_TEST("symbols.cpp_classes_x64.the_classes_and_their_names_come_from_the_type_information", [] {
    const cx::Classes c = cx64_shapes();
    for (const char* d : {".?AVShape@@", ".?AVRect@@", ".?AVSquare@@", ".?AVCircle@@", ".?AVLabel@@"}) CB_CHECK(c.classes.contains(d));
    // Named is never made alone (Label's constructor inlines its own and drops the store of Named's table): it has no table, no
    // locator, and is known only as Label's base
    CB_CHECK(!c.classes.contains(".?AVNamed@@"));
    CB_CHECK_EQ(cx64_named(c, ".?AVSquare@@").name, std::string("Square"));
});

CB_TEST("symbols.cpp_classes_x64.each_table_has_its_virtual_functions_in_order", [] {
    const cx::Classes c = cx64_shapes();
    // Shape: ~Shape, area, sides, grow; Rect adds perimeter; Square adds set; Circle adds nothing
    CB_CHECK_EQ(cx64_named(c, ".?AVShape@@").primary()->slots.size(), std::size_t{4});
    CB_CHECK_EQ(cx64_named(c, ".?AVRect@@").primary()->slots.size(), std::size_t{5});
    CB_CHECK_EQ(cx64_named(c, ".?AVSquare@@").primary()->slots.size(), std::size_t{6});
    CB_CHECK_EQ(cx64_named(c, ".?AVCircle@@").primary()->slots.size(), std::size_t{4});
    const cx::VTable& rect = *cx64_named(c, ".?AVRect@@").primary();
    const cx::VTable& square = *cx64_named(c, ".?AVSquare@@").primary();
    // Square overrides perimeter (slot 4) and inherits area and sides (slots 1, 2) from Rect
    CB_CHECK(square.slots[1] == rect.slots[1]);
    CB_CHECK(square.slots[2] == rect.slots[2]);
    CB_CHECK(square.slots[4] != rect.slots[4]);
    // Circle overrides grow; Rect does not
    CB_CHECK(cx64_named(c, ".?AVCircle@@").primary()->slots[3] != cx64_named(c, ".?AVShape@@").primary()->slots[3]);
    CB_CHECK(rect.slots[3] == cx64_named(c, ".?AVShape@@").primary()->slots[3]);
    // every slot function is reported, sorted
    CB_CHECK(std::is_sorted(c.slot_functions.begin(), c.slot_functions.end()));
    for (const std::uint64_t f : square.slots) CB_CHECK(std::binary_search(c.slot_functions.begin(), c.slot_functions.end(), f));
});

CB_TEST("symbols.cpp_classes_x64.bases_and_the_second_table_of_multiple_inheritance", [] {
    const cx::Classes c = cx64_shapes();
    const cx::Class& label = cx64_named(c, ".?AVLabel@@");
    CB_CHECK_EQ(label.attributes & 1u, 1u);   // multiple inheritance
    std::vector<std::string> direct;
    for (const cx::BaseClass& b : label.bases)
        if (b.direct) direct.push_back(b.name);
    CB_CHECK(direct == (std::vector<std::string>{"Rect", "Named"}));
    CB_CHECK_EQ(label.bases.size(), std::size_t{3});   // Rect, Shape (inside Rect), Named
    CB_CHECK_EQ(label.primary_base()->name, std::string("Rect"));
    CB_CHECK_EQ(label.vtables.size(), std::size_t{2});
    CB_CHECK_EQ(label.vtables[1].offset, 0x20u);       // Rect's members end at 0x20: Named's sub-object
    CB_CHECK_EQ(label.vtables[1].slots.size(), std::size_t{2});
    const cx::Class* by_table = c.by_vtable(cx64_named(c, ".?AVRect@@").primary()->address);
    CB_CHECK(by_table != nullptr && by_table->name == "Rect");
    CB_CHECK(cx64_named(c, ".?AVShape@@").primary_base() == nullptr);
});

CB_TEST("symbols.cpp_classes_x64.an_image_without_type_information_has_no_classes", [] {
    const cx::Classes c = cx::find_classes(cb::formats::pe::Image::open(cb::testing::data_path("formats/testdata/lz32.dll")));
    CB_CHECK(c.classes.empty());
    CB_CHECK(c.slot_functions.empty());
});

// ---- an x86 program
//
// The x86 reader on decompile/testdata/native_cpp/zoo_x86_O2.exe (zoo.cpp beside it, cl /O2 /GR /EHsc /MD): Animal (abstract), Dog and
// Bird : Animal, Duck : Bird, Swimmer (a second table for the Swimmer sub-object, after Bird's 16 bytes).

namespace {

namespace c86 = cb::symbols::cpp_classes::x86;

c86::Classes cx86_zoo(const char* build) {
    return c86::find_classes(cb::formats::pe::Image::open(cb::testing::data_path(std::string("decompile/testdata/native_cpp/") + build)));
}

}  // namespace

CB_TEST("symbols.cpp_classes_x86.the_classes_and_their_tables_come_from_the_type_information", [] {
    for (const char* build : {"zoo_x86_O2.exe", "zoo_x86_Od.exe"}) {
        const c86::Classes c = cx86_zoo(build);
        for (const char* d : {".?AVAnimal@@", ".?AVDog@@", ".?AVBird@@", ".?AVDuck@@"}) CB_CHECK(c.classes.contains(d));
        const c86::Class& animal = *c.classes.find(".?AVAnimal@@");
        const c86::Class& dog = *c.classes.find(".?AVDog@@");
        const c86::Class& bird = *c.classes.find(".?AVBird@@");
        const c86::Class& duck = *c.classes.find(".?AVDuck@@");
        CB_CHECK_EQ(animal.name, std::string("Animal"));
        CB_CHECK_EQ(animal.primary()->slots.size(), std::size_t{3});   // ~Animal, name, speed
        CB_CHECK_EQ(dog.primary()->slots.size(), std::size_t{4});      // + learn
        CB_CHECK_EQ(bird.primary()->slots.size(), std::size_t{3});
        CB_CHECK(dog.primary_base() != nullptr && dog.primary_base()->name == "Animal");
        CB_CHECK(duck.primary_base() != nullptr && duck.primary_base()->name == "Bird");
        CB_CHECK_EQ(duck.vtables.size(), std::size_t{2});              // Bird's table and Swimmer's
        CB_CHECK_EQ(duck.vtables[1].offset, std::uint32_t{16});
        CB_CHECK(duck.vtables[1].for_base && *duck.vtables[1].for_base == "Swimmer");
        CB_CHECK_EQ(duck.vtables[1].slots.size(), std::size_t{3});     // ~Swimmer, depth, dive
        // Bird overrides speed (slot 2); Animal's is not Bird's
        CB_CHECK(bird.primary()->slots[2] != animal.primary()->slots[2]);
    }
});

// A 32-bit program without run-time type information that has MFC's own records: CBase and CDerived : CBase, and a class that derives from CDerived and
// declares no record (its table begins with CDerived's function).
namespace {
void mfc_records_name_the_classes(bool optimised) {
    Bytes f(0x600, 0);
    const auto put = [&](std::size_t at, std::uint32_t v, int bytes = 4) { for (int k = 0; k < bytes; ++k) f[at + k] = static_cast<std::uint8_t>(v >> (8 * k)); };
    const auto text = [&](std::size_t at, std::string_view s) { std::copy(s.begin(), s.end(), f.begin() + static_cast<std::ptrdiff_t>(at)); };
    text(0, "MZ"), put(0x3C, 0x40), text(0x40, "PE");
    put(0x44, 0x14C, 2), put(0x46, 2, 2), put(0x54, 0xE0, 2), put(0x56, 0x102, 2);
    put(0x58, 0x10B, 2), put(0x68, 0x1000), put(0x74, 0x400000), put(0x78, 0x1000), put(0x7C, 0x200), put(0x88, 4, 2), put(0x90, 0x3000), put(0x94, 0x200), put(0x9C, 2, 2), put(0xB4, 16);
    const auto section = [&](std::size_t at, std::string_view name, std::uint32_t rva, std::uint32_t raw, std::uint32_t flags) {
        text(at, name), put(at + 8, 0x200), put(at + 12, rva), put(at + 16, 0x200), put(at + 20, raw), put(at + 36, flags);
    };
    section(0x138, ".text", 0x1000, 0x200, 0x60000020), section(0x160, ".rdata", 0x2000, 0x400, 0x40000040);
    // the functions: each class's record returned (401000, 401010; 401060 where the program was built without optimisation), three that store a table (401020...), four virtual functions (401080...)
    const auto returns = [&](std::size_t at, std::uint32_t record) {
        if (optimised) {
            f[at] = 0xB8, put(at + 1, record), f[at + 5] = 0xC3;
            return;
        }
        const Bytes whole = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x04, 0x53, 0x56, 0x57, 0x89, 0x4D, 0xFC, 0xB8, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0, 0x5F, 0x5E, 0x5B, 0xC9, 0xC3};
        std::copy(whole.begin(), whole.end(), f.begin() + static_cast<std::ptrdiff_t>(at));
        put(at + 13, record);
    };
    const std::uint32_t second = optimised ? 0x401010 : 0x401060;
    const auto stores = [&](std::size_t at, std::uint32_t table) { put(at, 0x01C7, 2), put(at + 2, table), f[at + 6] = 0xC3; };
    returns(0x200, 0x402000), returns(second - 0x401000 + 0x200, 0x402020);
    stores(0x220, 0x402060), stores(0x230, 0x402070);
    put(0x240, 0x05C7, 2), put(0x242, 0x402100), put(0x246, 0x402080), f[0x24A] = 0xC3;   // (an object that is a static variable)
    for (std::size_t k = 0; k < 4; ++k) f[0x280 + 16 * k] = 0xC3;
    // the records: { name, size, schema, constructor, base }
    put(0x400, 0x402040), put(0x404, 8), put(0x408, 0xFFFF);
    put(0x420, 0x402048), put(0x424, 12), put(0x428, 0xFFFF), put(0x430, 0x402000);
    text(0x440, "CBase"), text(0x448, "CDerived");
    const auto table = [&](std::size_t at, std::uint32_t a, std::uint32_t b, std::uint32_t c) { put(at, a), put(at + 4, b), put(at + 8, c); };
    table(0x460, 0x401000, 0x401080, 0x401090), table(0x470, second, 0x4010A0, 0x401090), table(0x480, second, 0x4010A0, 0x4010B0);
    const auto image = cb::formats::pe::Image::parse(f);
    c86::Classes c = c86::find_classes(image);
    CB_CHECK(c.classes.empty());
    CB_CHECK_EQ(c86::add_mfc_classes(image, c), std::size_t{3});
    const c86::Class* derived = c.classes.find(".?AVCDerived@@");
    const c86::Class* unnamed = c.classes.find(".?AVCDerived_402080@@");
    CB_CHECK(derived != nullptr && derived->primary() != nullptr && derived->primary()->address == 0x402070);
    CB_CHECK(derived != nullptr && derived->primary_base() != nullptr && derived->primary_base()->name == "CBase");
    CB_CHECK(unnamed != nullptr && unnamed->bases.size() == 2 && unnamed->primary_base() != nullptr && unnamed->primary_base()->name == "CDerived");
    CB_CHECK_EQ(c.functions.at(0x401090).class_name, std::string("CBase"));
    CB_CHECK_EQ(c86::add_mfc_classes(image, c), std::size_t{0});   // (nothing twice)
}
}  // namespace

CB_TEST("symbols.cpp_classes_x86.the_records_of_mfc_name_the_classes", [] {
    mfc_records_name_the_classes(true);
    mfc_records_name_the_classes(false);
});

CB_TEST("symbols.cpp_classes_x86.a_program_that_is_not_x86_has_none", [] {
    const auto c = c86::find_classes(cb::formats::pe::Image::open(cb::testing::data_path("symbols/testdata/x64_classes/shapes.exe")));
    CB_CHECK(c.classes.empty());
});

// ---- written_in_cpp: what Visual C++ leaves only in C++ ---------------------------------------------------------------------

CB_TEST("symbols.cpp_classes.x64.a_program_is_cpp_when_it_imports_the_cpp_library_or_a_decorated_name", [] {
    namespace xt = cb::formats::xboxone_test;
    const auto cpp = [](const Bytes& pe) { const auto image = cb::formats::pe::Image::parse(pe); return cx::written_in_cpp(image, cx::find_classes(image)); };
    CB_CHECK(!cpp(xt::pe(false)));   // KERNEL32.dll!Sleep and no run-time type information: C
    Bytes library = xt::pe(false);
    xt::put_text(library, 0x460, "MSVCP140.dll");   // (the same length as KERNEL32.dll)
    CB_CHECK(cpp(library));
    Bytes handler = xt::pe(false);
    xt::put_text(handler, 0x472, "__CxxFrameHandler4");
    CB_CHECK(cpp(handler));
    Bytes decorated = xt::pe(false);
    xt::put_text(decorated, 0x472, "?Run@Game@@QEAAXXZ");
    CB_CHECK(cpp(decorated));
    Bytes llvm = xt::pe(false);   // LLVM's library in the program, built without exceptions: no import and no type information says it
    xt::put_text(llvm, 0x480, "length_error was thrown in -fno-exceptions mode with message \"%s\"");
    CB_CHECK(cpp(llvm));
});
