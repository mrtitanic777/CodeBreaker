// Programs for DOS and raw images, read back.
#include "small_objects.hpp"

#include "build/link/dos_program.hpp"
#include "build/link/fault.hpp"
#include "core/testing.hpp"

using namespace small_objects;

namespace {

struct File {
    std::string said;
    Bytes bytes;
    std::uint32_t word(std::size_t at) const { return linking::number_at(bytes, at, 2); }
    // Offset and paragraph of each.
    std::string relocations() const { return hex(ByteView(bytes).subspan(word(0x18), 4 * word(6))); }
    std::string image() const { return hex(ByteView(bytes).subspan(16 * word(8))); }
};

File file(const std::string& directives, const std::vector<Bytes>& objects) {
    Linked l = linked(directives, objects);
    File out;
    out.bytes = linking::dos_program(*l.program, [&](int number, const std::string& text) { out.said += std::format("{} {};", number, text); });
    return out;
}

// Loads the data's segment, calls a far function; data and a stack.
Bytes start(std::uint32_t stack = 0x300) {
    Object o("a");
    const Bytes code{0xB8, 0, 0, 0x9A, 0, 0, 0, 0, 0xCB};
    const int text = o.segment("ONE", "CODE", static_cast<std::uint32_t>(code.size())), data = o.segment("_DATA", "DATA", 4), own = o.segment("STACK", "STACK", stack, Object::kStack);
    o.group("DGROUP", {data, own});
    const int function = o.external("function"), variable = o.external("variable");
    o.defines("variable", data, 2);
    o.data(text, code);
    o.refers(1, 2, variable);
    o.refers(4, 3, function);
    o.data(data, Bytes{7, 8});
    return o.done(text);
}
Bytes function() {
    Object o("b");
    const int code = o.code("TWO", Bytes{0x90, 0xCB});
    o.defines("function", code, 1);
    return o.done();
}

}  // namespace

CB_TEST("link.dos.header_and_relocations", [] {
    // packcode=0: each segment of the code is one of its own. ONE at 0, TWO at 0Ah, the data at 0Ch, the stack at 10h.
    const File f = file("format dos option packcode=0 ", {start(), function()});
    CB_CHECK_EQ(f.said, "");
    CB_CHECK_EQ(f.word(6), 1u);                         // (all is in the first paragraph: the call became a near one)
    CB_CHECK_EQ(f.relocations(), "01000000");
    CB_CHECK_EQ(f.image(), "b800000e3ee80300cb" "00" "90cb" "0708");
    CB_CHECK_EQ(f.word(8), 3u);
    CB_CHECK_EQ(f.word(2), 0x30u + 14);
    CB_CHECK_EQ(f.word(4), 1u);
    CB_CHECK_EQ(f.word(0xA), 0x31u);                    // (310h bytes less those in the file, in paragraphs)
    CB_CHECK_EQ(f.word(0xE), 1u);                       // the stack: its own paragraph
    CB_CHECK_EQ(f.word(0x10), 0x300u);
    const File far = file("format dos option packcode=0, nofarcalls ", {start(), function()});
    CB_CHECK_EQ(far.relocations(), "0100000006000000");
    CB_CHECK_EQ(file("format dos option fullheader ", {start(), function()}).word(0x18), 0x40u);
});

CB_TEST("link.dos.as_microsofts_link", [] {
    const File f = file("format dos option likelink ", {start(), function()});
    CB_CHECK_EQ(f.word(0x18), 0x1Eu);
    CB_CHECK_EQ(f.word(0x1C), 1u);
    CB_CHECK_EQ(f.word(8), 0x20u);                      // a whole sector
});

// Loads the offset and the paragraph of a name in memory, and calls it.
Bytes user_of_memory() {
    Object o("a");
    const int text = o.code("TEXT", Bytes{0xB8, 1, 0, 0xBA, 2, 0, 0x9A, 3, 0, 4, 0, 0xCB});
    const int huge = o.external("huge");
    o.refers(1, 1, huge);
    o.refers(4, 2, huge);
    o.refers(7, 3, huge);
    o.defines_in_memory("huge", 0xA0, 5);
    return o.done(text);
}

CB_TEST("link.dos.a_name_with_a_paragraph_of_its_own", [] {
    const File f = file("format dos ", {user_of_memory()});
    CB_CHECK_EQ(f.image(), "b80600" "baa000" "9a0800a000" "cb");
    CB_CHECK_EQ(f.word(6), 0u);                         // (it stays where it is, wherever the program is loaded)
    // Microsoft's LINK knows the number alone: a paragraph stays as the object has it, and a far call becomes a breakpoint.
    CB_CHECK_EQ(file("format dos option likelink ", {user_of_memory()}).image().substr(0, 24), "b80600" "ba0200" "cc03000400" "cb");
});

CB_TEST("link.dos.stack", [] {
    CB_CHECK_EQ(file("format dos option stack=0x800 ", {start(), function()}).word(0x10), 0x800u);
    CB_CHECK_EQ(file("format dos ", {start(0x20), function()}).word(0x10), 0x1000u);          // (too small to be meant)
    CB_CHECK_EQ(file("format dos option likelink ", {start(0x20), function()}).word(0x10), 0x20u);
});

CB_TEST("link.dos.com", [] {
    Object o("a");
    const int code = o.segment("_TEXT", "CODE", 0x105), data = o.segment("_DATA", "DATA", 2);
    o.group("DGROUP", {code, data});
    const int variable = o.external("variable");
    o.defines("variable", data, 0);
    Bytes bytes(0x105);
    bytes[0x100] = 0xA1;
    bytes[0x104] = 0xC3;
    o.data(code, bytes);
    o.refers(0x101, 1, variable);
    o.data(data, Bytes{5, 6});
    // the program begins at 100h, and so does the file
    o.record(0x8A, {0xC0, 0x50, static_cast<std::uint8_t>(code), 0, 1});
    CB_CHECK_EQ(hex(file("format dos com ", {o.done()}).bytes), "a10601" "00c3" "00" "0506");
    CB_CHECK(file("format dos com ", {start(), function()}).said.find("1019 module 1.obj(1.obj): at 0000:0001 the number of a segment is wanted") != std::string::npos);
});

CB_TEST("link.dos.raw_image", [] {
    Object o("a");
    const int code = o.segment("_TEXT", "CODE", 4), data = o.segment("_DATA", "DATA", 2);
    o.group("DGROUP", {data});
    const int variable = o.external("variable");
    o.defines("variable", data, 1);
    o.data(code, Bytes{0xA1, 0, 0, 0xC3});
    o.refers(1, 1, variable);
    o.data(data, Bytes{5, 6});
    CB_CHECK_EQ(hex(file("format raw bin option offset=0x7c00 ", {o.done()}).bytes), "a1057cc3" "0506");
    bool is_refused = false;
    try {
        file("format raw bin ", {start(), function()});
    } catch (const linking::Fault& f) {
        is_refused = f.number() == linking::fault::kNotFlat;
    }
    CB_CHECK(is_refused);
});

CB_TEST("link.dos.names_for_the_ends_of_the_data", [] {
    Object o("a");
    const int data = o.segment("_DATA", "DATA", 6), rest = o.segment("_BSS", "BSS", 5), stack = o.segment("STACK", "STACK", 0x300, Object::kStack);
    o.group("DGROUP", {data, rest, stack});
    o.external("_edata");
    o.external("_end");
    const Bytes object = o.done();
    CB_CHECK_EQ(linked("format dos ", {object}).at("_edata"), "0001:0006");
    CB_CHECK_EQ(linked("format dos ", {object}).at("_end"), "0001:000b");
    CB_CHECK_EQ(linked("format dos option likelink ", {object}).at("_end"), "0001:0010");       // (where the stack begins)
});

// The start of a .com file comes out of a library that is given whole; its code goes before the data, though all is one group.
CB_TEST("link.dos.code_stands_first_in_a_com_file", [] {
    Object o("a");
    const int data = o.segment("_DATA", "DATA", 2), code = o.segment("_TEXT", "CODE", 7);
    o.group("DGROUP", {data, code});
    const int function = o.external("function");
    o.defines("function", code, 6);
    o.data(data, Bytes{5, 6});
    o.data(code, Bytes{0x90, 0x9A, 0, 0, 0, 0, 0xC3});
    o.refers(2, 3, function);
    CB_CHECK_EQ(hex(file("format dos com option likelink, dosseg ", {o.done(code)}).bytes), "90" "900ee80000" "c3" "00" "0506");
});

// (the startup code of Microsoft's C library counts the paragraphs of a segment so)
CB_TEST("link.dos.the_place_of_a_segment_itself_in_a_com_file", [] {
    Object o("a");
    const int code = o.segment("_TEXT", "CODE", 0x12), data = o.segment("_DATA", "DATA", 2);
    o.group("DGROUP", {data, code});
    Bytes program(0x12, 0x90);
    program[2] = program[3] = 0;
    o.data(code, program);
    o.record(0x9D, {0xC4, 2, 0x54, static_cast<std::uint8_t>(data)});               // its own frame
    o.data(data, Bytes{5, 6});
    const Bytes made = file("format dos com option likelink, dosseg ", {o.done(code)}).bytes;
    CB_CHECK_EQ(hex(ByteView(made).subspan(0, 4)), "90900200");
});

CB_TEST("link.dos.most_memory", [] {
    Object o("a");
    const Bytes made = o.done(o.code("_TEXT", Bytes{0xC3}));
    constexpr std::size_t kLeast = 10, kMost = 12;
    CB_CHECK_EQ(file("format dos ", {made}).word(kMost), 0xFFFFu);
    CB_CHECK_EQ(file("format dos option maxalloc=0x300 ", {made}).word(kMost), 0x300u);
    const File f = file("format dos option maxalloc=1, stack=0x800 ", {made});
    CB_CHECK_EQ(f.word(kMost), std::max(f.word(kLeast), 1u));       // (never less than it needs)
});
