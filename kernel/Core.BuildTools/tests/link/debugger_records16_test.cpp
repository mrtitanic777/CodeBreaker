// What a program for DOS or 16-bit Windows has for debuggers: LINK 5.60's numbers, before the packing.
#include "build/link/debugger_records16.hpp"

#include <initializer_list>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "core/testing.hpp"
#include "small_objects.hpp"

using namespace small_objects;

namespace {

enum Kind : std::uint32_t { kModule = 0x120, kTypes = 0x121, kPublics = 0x123, kSymbols = 0x124, kLines = 0x127, kLibraries = 0x128, kSegments = 0x12D, kNames = 0x12E };
constexpr std::uint32_t kNoModule = 0xFFFF;
constexpr const char* kDos = "debug codeview all format dos option likelink ";

using Parts = std::map<std::pair<std::uint32_t, std::uint32_t>, Bytes>;
Parts parts(const std::string& directives, const std::vector<Bytes>& objects, const std::vector<Bytes>& libraries = {}) {
    const Linked made = linked(directives, objects, libraries);
    const Bytes view = linking::code_view_of_segments(*made.program, std::vector<std::string>(libraries.size(), "x.lib"));
    CB_CHECK(cb::as_text(view).starts_with("NB05"));
    Parts out;
    const std::uint32_t directory = linking::number_at(view, 4, 4);
    for (std::uint32_t i = 0; i < linking::number_at(view, directory + 4, 4); ++i) {
        const std::size_t e = directory + 16 + 12 * i;
        const auto begin = view.begin() + linking::number_at(view, e + 4, 4);
        out[{linking::number_at(view, e, 2), linking::number_at(view, e + 2, 2)}] = Bytes(begin, begin + linking::number_at(view, e + 8, 4));
    }
    return out;
}
Bytes words(std::initializer_list<std::uint32_t> all) {
    Bytes out;
    for (const std::uint32_t v : all) linking::put(out, v, 2);
    return out;
}
Bytes with_text(Bytes bytes, std::string_view text) {
    linking::put_text(bytes, text);
    return bytes;
}

// Code with lines of two files, a variable, a type, and a symbol whose place is that of the function.
Bytes object_with_lines() {
    Object o("a.c");
    const int text = o.code("_TEXT", Bytes(0x20, std::uint8_t{0xC3}));
    const int data = o.segment("_DATA", "DATA", 4), stack = o.segment("STACK", "STACK", 0x100, Object::kStack);
    const int types = o.segment("$$TYPES", "DEBTYP", 6, Object::kByte), symbols = o.segment("$$SYMBOLS", "DEBSYM", 8, Object::kByte);
    o.group("DGROUP", {data, stack});
    o.defines("_f", text, 0x10);
    o.defines("_v", data, 2);
    o.lines(text, {{3, 0}, {4, 8}});
    o.source("a.h");
    o.lines(text, {{1, 0x10}});
    const int f = o.external("_f");
    o.data(data, Bytes{1, 2, 3, 4});
    o.data(types, Bytes{1, 0, 0, 0, 9, 9});
    o.data(symbols, Bytes{1, 0, 0, 0, 0, 0, 0, 0});
    o.refers(4, 3, f);
    return o.done(text);
}

}  // namespace

CB_TEST("link.debug16.modules_names_symbols_and_lines", [] {
    Object b("b.c");
    b.code("_TEXT", Bytes{0x90, 0xC3});
    const Parts p = parts(kDos, {object_with_lines(), b.done()});
    // The last module is number 1. Its code is the segment 1, behind the first one's; 100h: of no library.
    CB_CHECK_EQ(hex(p.at({kModule, 1})), hex(with_text(words({0, 0x100, 1, 0x5643, 1, 0, 0x20, 0, 2, 0}), "2.obj")));
    CB_CHECK_EQ(hex(p.at({kModule, 2})), hex(with_text(words({0, 0x100, 1, 0x5643, 1, 0, 0, 0, 0x20, 0}), "1.obj")));
    CB_CHECK_EQ(hex(p.at({kSymbols, 2})), "01000000" "1000" "0100");
    CB_CHECK_EQ(hex(p.at({kTypes, 2})), "01000000" "0909");
    CB_CHECK(!p.contains({kSymbols, 1}));
    CB_CHECK_EQ(hex(p.at({kPublics, 2})), "01000000" "0b0003010200020000" "00025f76" "0b0003011000010000" "00025f66");
    // Two files and two stretches in all; for each file its one stretch, that ends with its last line, then its name, and the lines.
    CB_CHECK_EQ(hex(p.at({kLines, 2})), "02000200" "20000000" "44000000" "0000000008000000" "1000000010000000" "01000100"
                                        "01000000" "34000000" "0000000008000000" "03612e63" "01000200" "0000000008000000" "03000400"
                                        "01000000" "58000000" "1000000010000000" "03612e68" "01000100" "10000000" "01000000");
    // Each segment with its paragraph, and the group behind them.
    CB_CHECK_EQ(hex(p.at({kSegments, kNoModule})), "04000300" "0500000000000000" "0000060000000000" "22000000" "0300000003000200" "0b00110002000000" "04000000"
                                                       "0300000003000200" "16001c0010000000" "00010000" "0010000000000200" "2200ffff00000000" "04010000");
    CB_CHECK_EQ(cb::as_text(p.at({kNames, kNoModule})), std::string_view("_TEXT\0CODE\0_DATA\0DATA\0STACK\0STACK\0DGROUP", 41));
});

// Types and symbols are for debuggers alone: without them the program has nothing of it.
CB_TEST("link.debug16.a_program_has_nothing_of_it", [] {
    const Linked made = linked("format dos option likelink ", {object_with_lines()});
    CB_CHECK_EQ(made.segments(), "_TEXT|_DATA+STACK");
});

// Of a function that two modules have the first is kept; the other's symbol has no segment then, and the packing leaves it out.
CB_TEST("link.debug16.functions_that_are_there_twice", [] {
    const auto object = [](std::string_view name) {
        Object o(name);
        const int symbols = o.segment("$$SYMBOLS", "DEBSYM", 8, Object::kByte);
        o.apart("_twice", 0x11, 0, Bytes{0x90, 0xCB});
        const int f = o.external("_twice");
        o.data(symbols, Bytes{1, 0, 0, 0, 0, 0, 0, 0});
        o.refers(4, 3, f);
        return o.done();
    };
    const Parts p = parts(kDos, {object("a.c"), object("b.c")});
    CB_CHECK_EQ(hex(p.at({kSymbols, 2})), "01000000" "0000" "0100");
    CB_CHECK_EQ(hex(p.at({kSymbols, 1})), "01000000" "0000" "0000");
});

// Libraries have numbers from 1 on, their members are modules as any.
CB_TEST("link.debug16.modules_of_a_library", [] {
    Object a("a.c");
    const int text = a.code("_TEXT", Bytes{0xE8, 0, 0, 0xC3});
    a.refers(1, 1, a.external("_g"), true);
    Object g("g.c");
    g.defines("_g", g.code("_TEXT", Bytes{0xC3}), 0);
    const Parts p = parts(kDos, {a.done(text)}, {library({g.done()})});
    CB_CHECK_EQ(linking::number_at(p.at({kModule, 1}), 2, 2), 1u);
    CB_CHECK_EQ(linking::number_at(p.at({kModule, 2}), 2, 2), 0x100u);
    CB_CHECK_EQ(hex(p.at({kLibraries, kNoModule})), "00" "05782e6c6962");
});

// A damaged object is refused, or what is damaged is left out.
CB_TEST("link.debug16.damaged_objects", [] {
    const Bytes whole = object_with_lines();
    int refused = 0, taken = 0;
    for (std::size_t at = 0; at < whole.size(); ++at)
        for (const std::uint8_t v : {std::uint8_t{0}, std::uint8_t{0x7F}, std::uint8_t{0xFF}}) {
            Bytes o = whole;
            o[at] = v;
            try {
                const Linked made = linked(kDos, {std::move(o)});
                static_cast<void>(linking::code_view_of_segments(*made.program, {}));
                ++taken;
            } catch (const linking::Fault&) {
                ++refused;
            }
        }
    CB_CHECK(refused > 0 && taken > 0);
});
