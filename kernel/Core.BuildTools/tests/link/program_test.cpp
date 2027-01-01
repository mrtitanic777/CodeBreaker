// Modules put together: who has each name, what is taken out of libraries, and in which order everything stands.
#include <algorithm>
#include <string>
#include <vector>

#include "small_coff.hpp"
#include "small_objects.hpp"

#include "build/link/fault.hpp"
#include "build/link/table_of_link.hpp"
#include "core/testing.hpp"

using namespace small_objects;

namespace {

constexpr const char* kLibrary = "format windows dll ";

// A module that has `name` and asks for `others`.
Bytes module(std::string_view name, std::initializer_list<std::string_view> others = {}) {
    Object o(name);
    const int code = o.code("_TEXT", Bytes{0x90, 0xCB});
    o.defines(name, code, 0);
    for (const std::string_view n : others) o.external(n);
    return o.done();
}
std::string names(const Linked& l) {
    std::string out;
    for (const linking::ObjectModule& m : l.program->modules()) out += m.name + " ";
    return out;
}

}  // namespace

CB_TEST("link.program.segments_of_one_name_go_together", [] {
    const auto object = [](std::string_view name, std::uint32_t size) {
        Object o(name);
        const int code = o.segment("_TEXT", "CODE", size);
        const int data = o.segment("_DATA", "DATA", size);
        o.group("DGROUP", {data});
        o.defines(name, code, 0);
        o.defines(std::string(name) + "_data", data, 1);
        return o.done();
    };
    const Linked l = linked(kLibrary, {object("a", 5), object("b", 3)});
    CB_CHECK_EQ(l.segments(), "_TEXT|_DATA");
    CB_CHECK_EQ(l.at("b"), "0001:0006");
    CB_CHECK_EQ(l.at("b_data"), "0002:0007");
    CB_CHECK_EQ(l.at("c"), "none");
    CB_CHECK_EQ(l.program->loaded()[0].size, 9u);
});

CB_TEST("link.program.an_empty_segment_moves_the_next_one", [] {
    const auto object = [](std::string_view name, Bytes bytes, std::uint8_t alignment) {
        Object o(name);
        const int code = o.segment("_TEXT", "CODE", static_cast<std::uint32_t>(bytes.size()), alignment);
        o.defines(name, code, 0);
        return o.done();
    };
    const std::vector<Bytes> objects = {object("a", Bytes(3), Object::kWord), object("b", {}, Object::kWord), object("c", Bytes(1), Object::kByte)};
    const std::vector<Bytes> without_last = {objects[0], objects[1]};
    const auto size = [&](const std::string& directives) { return linked(directives, without_last).program->segments()[0].size; };
    const std::string by_link = "format windows dll option likelink ";
    for (const std::string& directives : {std::string(kLibrary), by_link}) CB_CHECK_EQ(linked(directives, objects).at("c"), "0001:0004");
    CB_CHECK_EQ(size(std::string(kLibrary)), 3u);           // (at the end it counts for LINK alone)
    CB_CHECK_EQ(size(by_link), 4u);
});

CB_TEST("link.program.two_definitions", [] {
    const Linked l = linked(kLibrary, {module("a"), module("a")});
    CB_CHECK_EQ(l.said, "1027 module 2.obj(2.obj) has a once more; the first one stays;");
    CB_CHECK_EQ(l.at("a"), "0001:0000");
    CB_CHECK_EQ(linked("format windows dll option noredefsok ", {module("a"), module("a")}).said, std::to_string(linking::fault::kRedefined) + " module 2.obj(2.obj) has a once more; the first one stays;");
});

CB_TEST("link.program.only_what_is_asked_for_comes_out_of_a_library", [] {
    const Linked l = linked(kLibrary, {module("a", {"d"})}, {library({module("b"), module("c"), module("d", {"b"})})});
    CB_CHECK_EQ(names(l), "a d b ");
    CB_CHECK(l.program->undefined().empty());
    const Linked missing = linked(kLibrary, {module("a", {"x"})}, {library({module("b")})});
    CB_CHECK_EQ(missing.program->undefined().at(0)->name, "x");
    // LINK takes what is missing at one time, and with it what those need as far as the library says it: both in the order of the library
    const std::vector<Bytes> objects = {module("b"), module("c"), module("d", {"b"})};
    const auto by_link = [&](const Bytes& from, const std::string& more = "") { return names(linked("format windows dll option likelink " + more, {module("a", {"d"})}, {from})); };
    CB_CHECK_EQ(by_link(library(objects)), "a d b ");
    CB_CHECK_EQ(by_link(library(objects, {{}, {}, {0}})), "a b d ");
    CB_CHECK_EQ(by_link(library(objects, {{}, {}, {0}}), "option noextdictionary "), "a d b ");
    // (a module that the program has in place of the library's does not come along)
    CB_CHECK_EQ(names(linked("format windows dll option likelink ", {module("a", {"d"}), module("b")}, {library(objects, {{}, {}, {0}})})), "a b d ");
});

// Open Watcom's libraries of a DLL's functions know `_Far@4` alone; what is compiled for DLLs asks for the place with its address.
CB_TEST("link.program.the_address_of_an_import_comes_out_of_a_library", [] {
    const auto import = [](std::string_view name) {
        Object o("import");
        Bytes text{1, 0};                                   // (an import, by its name)
        for (const std::string_view part : {name, std::string_view("FAR.DLL"), std::string_view("Far")}) linking::put_text(text, part);
        o.comment(0xA0, cb::as_text(text));
        return o.done();
    };
    const Bytes far_library = library({module("b"), import("_Far@4"), import("_Other@0")});
    for (const auto& wanted : {std::vector<Bytes>{module("a", {"__imp__Far@4"})}, std::vector<Bytes>{module("a", {"_Far@4", "__imp__Far@4"})}, std::vector<Bytes>{module("a", {"__imp__Far@4"}), module("c", {"_Far@4"})}}) {
        const Linked l = linked("format windows nt ", wanted, {far_library});
        CB_CHECK(l.program->undefined().empty());
        CB_CHECK_EQ(l.program->modules().size(), wanted.size() + 2);        // (the library's one, and that with the tables)
        CB_CHECK(l.at("__imp__Far@4") != "none");
    }
    CB_CHECK_EQ(linked("format windows nt ", {module("a", {"__imp__b"})}, {far_library}).program->undefined().size(), 1u);
    CB_CHECK_EQ(linked("format windows nt ", {module("a", {"__imp_b"})}, {far_library}).program->undefined().size(), 1u);    // (it is no import)
    CB_CHECK_EQ(linked("format windows dll ", {module("a", {"__imp__Far@4"})}, {far_library}).program->undefined().size(), 1u);
});

// What is compiled for a DLL asks for the place with the function's address, also when the function is linked into the program after all.
CB_TEST("link.program.the_address_of_a_function_of_the_program_itself", [] {
    const auto object = [](bool has_b) {
        CoffObject o;
        const int code = o.section(".text", CoffObject::kCode, Bytes{0xA1, 0, 0, 0, 0, 0xA1, 0, 0, 0, 0, 0xC3}, 16);
        o.symbol("start", code, 0);
        o.symbol("c", code, 10);
        if (has_b) o.symbol("b", code, 5);
        o.refers(code, 1, o.symbol("__imp_c", 0, 0), CoffObject::kAddress);
        o.refers(code, 6, o.symbol("__imp_b", 0, 0), CoffObject::kAddress);
        return o.done();
    };
    const std::string usual = "format windows nt option start=start ", by_link = "format windows nt option rdata, likelink32, start=start ";
    for (const std::string& directives : {usual, by_link}) {
        const Linked l = linked(directives, {object(true)});
        CB_CHECK(l.program->undefined().empty());
        CB_CHECK_EQ(l.said, "1171 c is asked for as an import, and the program has it itself;1171 b is asked for as an import, and the program has it itself;");
        CB_CHECK_EQ(linked(directives, {object(false)}).program->undefined().size(), 1u);
    }
    const Linked l = linked(usual, {object(true)}), sections = linked(by_link, {object(true)});
    CB_CHECK(l.at("__imp_b") < l.at("__imp_c") && l.at("__imp_c") != "none");       // (the first one last)
    CB_CHECK_EQ(sections.at("__imp_c"), "0002:0000");
    CB_CHECK_EQ(sections.at("__imp_b"), "0002:0004");
    CB_CHECK_EQ(linked(kLibrary, {module("a", {"__imp_b"}), module("b")}).program->undefined().size(), 1u);        // (16 bits know no such places)
});

// OLDNAMES.LIB: each member says that a name is another one's second name, and names no machine.
CB_TEST("link.program.second_names_out_of_a_library", [] {
    CoffObject asks, has, second;
    const int code = asks.section(".text", CoffObject::kCode, Bytes{0xE8, 0, 0, 0, 0, 0xC3}, 16);
    asks.symbol("start", code, 0);
    asks.refers(code, 1, asks.symbol("_old", 0, 0), CoffObject::kRelative);
    has.symbol("__new", has.section(".text", CoffObject::kCode, Bytes{0xC3}, 16), 0);
    second.section(".text", CoffObject::kCode, {}, 16);
    second.second_name("_old", "__new");
    Bytes of_no_machine = second.done();
    linking::put_at(of_no_machine, 0, 0, 2);
    CB_CHECK(!linking::is_coff(of_no_machine) && linking::is_coff_member(of_no_machine));

    const Bytes old_names = archive({{"_old", of_no_machine}}), functions = archive({{"__new", has.done()}});
    for (const std::string directives : {"format windows nt option start=start ", "format windows nt option rdata, likelink32, start=start "})
        for (const auto& libraries : {std::vector<Bytes>{functions, old_names}, std::vector<Bytes>{old_names, functions}}) {
            const Linked l = linked(directives, {asks.done()}, libraries);
            CB_CHECK(l.program->undefined().empty());
            CB_CHECK(l.at("__new") != "none");
            CB_CHECK_EQ(l.at("_old"), l.at("__new"));
        }
});

// A library whose index lists what the member does not define: the member comes once, and the name stays missing.
CB_TEST("link.program.a_module_comes_out_of_a_library_once", [] {
    CoffObject other;
    other.symbol("_other", other.section(".text", CoffObject::kCode, Bytes{0xC3}, 16), 0);
    for (const std::string directives : {"format windows nt ", "format windows nt option rdata, likelink32 "}) {
        CoffObject asks;
        const int code = asks.section(".text", CoffObject::kCode, Bytes{0xE8, 0, 0, 0, 0, 0xC3}, 16);
        asks.refers(code, 1, asks.symbol("_f", 0, 0), CoffObject::kRelative);
        const Linked l = linked(directives, {asks.done()}, {archive({{"_f", other.done()}})});
        CB_CHECK_EQ(l.program->undefined().size(), 1u);
        CB_CHECK_EQ(std::ranges::count(l.program->modules(), "m.obj", &linking::ObjectModule::name), 1);
    }
});

// A library is named with the ending that is looked for.
CB_TEST("link.program.a_library_that_is_not_there", [] {
    CoffObject o;
    o.section(".drectve", CoffObject::kForLinker, cb::to_bytes("-defaultlib:LIBC "));
    o.symbol("start", o.section(".text", CoffObject::kCode, Bytes{0xC3}, 16), 0);
    std::string said;
    try {
        linked("format windows nt option rdata, likelink32, start=start ", {o.done()});
    } catch (const linking::Fault& f) {
        said = f.what();
    }
    CB_CHECK_EQ(said, "the library LIBC.lib is not there");
});

// Each name comes out of the first library that has it, in the order in which the names were asked for.
CB_TEST("link.program.modules_come_in_the_order_of_their_names", [] {
    const Bytes first = library({module("c"), module("b", {"e"})}), second = library({module("d"), module("e"), module("c")});
    CB_CHECK_EQ(names(linked(kLibrary, {module("a", {"d", "b", "c"})}, {first, second})), "a d b c e ");
});

// The order of DOS for a program of 32 bits, as Open Watcom's C library asks for it.
CB_TEST("link.program.dos_order_of_a_flat_program", [] {
    Object o("a");
    o.code("_TEXT", Bytes(8));
    o.code("BEGTEXT", Bytes(4));
    const int data = o.segment("_DATA", "DATA", 6), zeros = o.segment("_BSS", "BSS", 6);
    o.data(data, Bytes(6));
    o.group("DGROUP", {data, zeros});
    o.defines("zeros", zeros, 0);
    const Bytes object = o.done();
    const Linked plain = linked("format windows nt ", {object}), ordered = linked("format windows nt option dosseg ", {object});
    CB_CHECK_EQ(plain.segments(), "_TEXT+BEGTEXT|_DATA+_BSS");
    CB_CHECK_EQ(plain.at("zeros"), "0002:0006");
    CB_CHECK_EQ(ordered.segments(), "BEGTEXT+_TEXT|_DATA+_BSS");
    CB_CHECK_EQ(ordered.at("zeros"), "0002:1000");              // (on a page of its own)
});

CB_TEST("link.program.names_apart_from_their_segment", [] {
    const auto object = [](std::string_view mine, std::string_view name, std::uint8_t attributes) {
        Object o(mine);
        const int code = o.code("_TEXT", Bytes{0xC3, 0xC3});
        o.defines(mine, code, 0);
        o.apart(name, attributes, code, Bytes{0x90, 0xC3});
        return o.done();
    };
    const Linked l = linked(kLibrary, {object("a", "both", 0x10), object("b", "both", 0x10)});
    CB_CHECK_EQ(l.said, "");
    CB_CHECK_EQ(l.at("both"), "0001:0004");              // (behind what every module has in the segment)
    CB_CHECK(l.program->is_left_out(1, 1));
    CB_CHECK_EQ(l.program->loaded()[0].size, 6u);
    const Linked unused = linked("format windows dll option unusedcomdats ", {object("a", "one", 0x10)});
    CB_CHECK(unused.program->is_left_out(0, 1));
    CB_CHECK_EQ(linked("format windows dll option likelink, packcode=0 ", {object("a", "far_one", 0x01)}).segments(), "_TEXT|COMDAT_SEG1");
});

// Far functions and far data have segments of the linker's own: LINK 5.60 fills the last one of each kind, each thing at an even place.
CB_TEST("link.program.far_things_apart", [] {
    Object o("a");
    o.code("_TEXT", Bytes{0xCB});
    const Bytes large(40000, std::uint8_t{0x90}), small(3, std::uint8_t{0x90});
    o.apart("one", 0x01, 0, large);
    o.apart("two", 0x01, 0, large);
    o.apart("three", 0x01, 0, small);
    o.apart("data", 0x02, 0, small);
    o.apart("four", 0x01, 0, small);
    const Linked l = linked("format windows dll option packcode=0 ", {o.done()});
    CB_CHECK_EQ(l.segments(), "_TEXT|COMDAT_SEG1|COMDAT_SEG2|COMDAT_SEG3");
    CB_CHECK_EQ(l.at("two"), "0003:0000");
    CB_CHECK_EQ(l.at("three"), "0003:9c40");
    CB_CHECK_EQ(l.at("four"), "0003:9c44");
    CB_CHECK_EQ(l.at("data"), "0004:0000");
});

// A module may have a function for others and a static one of the same name; a number that is added is for the one it names.
CB_TEST("link.program.two_functions_apart_of_one_name", [] {
    Object o("a");
    o.code("_TEXT", Bytes{0xCB});
    o.apart("same", 0x11, 0, Bytes{0x20});
    const std::uint8_t own = o.static_name("same");
    o.apart(own, Bytes{0x30});
    o.adds(own, 5);
    const Bytes object = o.done();
    const Linked l = linked(kLibrary, {object});
    CB_CHECK_EQ(hex(l.program->modules()[0].segments[1].bytes), "20");
    CB_CHECK_EQ(hex(l.program->modules()[0].segments[2].bytes), "35");
    const Linked unused = linked("format windows dll option unusedcomdats ", {object});
    CB_CHECK(unused.program->is_left_out(0, 1));
    CB_CHECK(unused.program->is_left_out(0, 2));
});

// A static function that stands apart is asked for by a name that another module may have as well.
CB_TEST("link.program.a_static_function_apart_is_the_modules_own", [] {
    const auto object = [](std::string_view mine) {
        Object o(mine);
        const int code = o.segment("_TEXT", "CODE", 0);
        o.apart("hidden", 0x00, code, Bytes{0xC3}, 4);
        o.external("hidden");
        return o.done();
    };
    const Linked l = linked(kLibrary, {object("a"), object("b")});
    CB_CHECK_EQ(l.said, "");
    CB_CHECK(l.program->undefined().empty());
    CB_CHECK_EQ(l.program->external(0, 0).place->module, 0u);
    CB_CHECK_EQ(l.program->external(1, 0).place->module, 1u);
});

CB_TEST("link.program.variables_that_any_module_may_define", [] {
    const auto object = [](std::uint8_t size, bool is_defined) {
        Object o("m");
        const int data = o.segment("_DATA", "DATA", 4);
        o.group("DGROUP", {data});
        if (is_defined) o.defines("one", data, 2);
        else o.common("one", size);
        o.common("two", size);
        return o.done();
    };
    const Linked l = linked(kLibrary, {object(2, false), object(6, false)});
    CB_CHECK_EQ(l.segments(), "_DATA+c_common");
    CB_CHECK_EQ(l.at("one"), "0001:0008");
    CB_CHECK_EQ(l.at("two"), "0001:0010");
    CB_CHECK(l.program->is_common(*l.program->symbol("two")));
    CB_CHECK_EQ(linked(kLibrary, {object(2, false), object(2, true)}).at("one"), "0001:0006");
    // LINK begins at a paragraph, and has them in the order of its table of names, not of the modules
    const Linked as_link = linked("format windows dll option likelink ", {object(2, false), object(6, false)});
    CB_CHECK_EQ(as_link.at("one"), linking::place_in_table_of_link("one") < linking::place_in_table_of_link("two") ? "0001:0010" : "0001:0016");
});

CB_TEST("link.program.order", [] {
    Object o("a");
    const int bss = o.segment("_BSS", "BSS", 2), stack = o.segment("STACK", "STACK", 0x400, Object::kStack), data = o.segment("_DATA", "DATA", 2);
    o.segment("LATE", "CODE", 2);
    o.segment("EARLY", "CODE", 2);
    o.group("DGROUP", {bss, stack, data});
    const Bytes object = o.done();
    CB_CHECK_EQ(linked("format windows option packcode=0 ", {object}).segments(), "_BSS+STACK+_DATA|LATE|EARLY");
    CB_CHECK_EQ(linked("format windows option dosseg, packcode=0 ", {object}).segments(), "LATE|EARLY|_DATA+_BSS+STACK");
    CB_CHECK_EQ(linked("format windows option dosseg, packcode=0 order clname CODE segment EARLY ", {object}).segments(), "EARLY|LATE|_DATA+_BSS+STACK");
    CB_CHECK_EQ(linked("format windows option dosseg ", {object}).segments(), "LATE+EARLY|_DATA+_BSS+STACK");
    CB_CHECK_EQ(linked("format windows option dosseg ", {object}).program->stack_size(), 0x400u);
});

CB_TEST("link.program.a_segment_over_64k", [] {
    const auto object = [] {
        Object o("a");
        o.segment("_TEXT", "CODE", 40000);
        return o.done();
    };
    CB_CHECK_EQ(linked(kLibrary, {object(), object()}).said, std::to_string(linking::fault::kTooLarge) + " the segment _TEXT is 14464 bytes larger than 64 KB;");
});

CB_TEST("link.program.other_names", [] {
    const Linked l = linked("format windows dll alias asked=there ", {module("a", {"asked"}), module("there")});
    CB_CHECK(l.program->undefined().empty());
    CB_CHECK_EQ(l.at("asked"), l.at("there"));
});
