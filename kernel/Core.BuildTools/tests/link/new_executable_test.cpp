// The NE file, read back.
#include "small_objects.hpp"

#include "build/link/fault.hpp"
#include "core/testing.hpp"

using namespace small_objects;

namespace {

struct File {
    Bytes bytes;
    std::uint32_t header() const { return linking::number_at(bytes, 0x3C, 4); }
    std::uint32_t word(std::size_t at) const { return linking::number_at(bytes, header() + at, 2); }
    std::string table(std::size_t from_field, std::size_t to_field) const { return hex(ByteView(bytes).subspan(header() + word(from_field), word(to_field) - word(from_field))); }
    // Of the segment, from 1 on: its length, flags and least size.
    std::string segment(std::size_t n) const {
        const std::size_t at = word(0x22) + 8 * (n - 1);
        return std::format("{:x} {:x} {:x}", word(at + 2), word(at + 4), word(at + 6));
    }
    std::size_t segment_at(std::size_t n) const { return static_cast<std::size_t>(word(word(0x22) + 8 * (n - 1))) << word(0x32); }
    std::string segment_bytes(std::size_t n) const { return hex(ByteView(bytes).subspan(segment_at(n), word(word(0x22) + 8 * (n - 1) + 2))); }
    // Eight bytes each.
    std::string relocations(std::size_t n) const {
        const std::size_t at = segment_at(n) + word(word(0x22) + 8 * (n - 1) + 2);
        return hex(ByteView(bytes).subspan(at + 2, 8 * linking::number_at(bytes, at, 2)));
    }
};

File file(const std::string& directives, const std::vector<Bytes>& objects) { return {linking::new_executable(*linked("option modname=T, description 'T' " + directives, objects).program, Bytes(0x40), {})}; }

// Code that has a far pointer to `target` in it, and data.
Bytes caller(std::string_view target, Bytes code = {0xB8, 0, 0, 0, 0, 0xCB}) {
    Object o("a");
    const int text = o.segment("ONE", "CODE", static_cast<std::uint32_t>(code.size())), data = o.segment("_DATA", "DATA", 3);
    o.group("DGROUP", {data});
    const int other = o.external(target);
    o.defines("caller", text, 0);
    o.data(text, code);
    o.refers(1, 3, other);
    o.data(data, Bytes{7});
    return o.done();
}
Bytes callee() {
    Object o("b");
    const int text = o.code("TWO", Bytes{0x90, 0xCB});
    o.defines("callee", text, 1);
    return o.done();
}

}  // namespace

CB_TEST("link.ne.segments_and_a_far_pointer", [] {
    const File f = file("format windows dll option packcode=0 segment type data fixed ", {caller("callee"), callee()});
    CB_CHECK_EQ(f.word(0), 0x454Eu);
    CB_CHECK_EQ(f.word(0x1C), 3u);                                      // segments
    CB_CHECK_EQ(f.word(0x0E), 3u);                                      // the automatic data
    CB_CHECK_EQ(f.segment(1), "6 d60 6");
    CB_CHECK_EQ(f.relocations(1), "0300010002000100");                  // far, in the program: segment 2, offset 1
    CB_CHECK_EQ(f.segment_bytes(1), "b8ffff0000cb");                    // (the end of the chain)
    const File moveable = file("format windows dll option packcode=0 ", {caller("callee"), callee()});
    CB_CHECK_EQ(moveable.relocations(1), "03000100ff000100");           // by the first entry
    CB_CHECK_EQ(moveable.table(0x04, 0x2C).substr(0, 16), "01ff00cd3f020100");
});

// As LINK 4.00 and 5.20 have it, whose far pointers go through entries: an empty piece at its beginning does not change how a segment is reached.
CB_TEST("link.ne.a_moveable_segment_that_begins_with_nothing_is_reached_by_an_entry", [] {
    Object nothing("n");
    nothing.segment("NONE", "CODE", 0);
    const File f = file("format windows dll option packcode=1 ", {caller("callee"), nothing.done(), callee()});
    CB_CHECK_EQ(f.word(0x1C), 3u);
    CB_CHECK_EQ(f.relocations(1), "03000100ff000100");
    CB_CHECK_EQ(f.table(0x04, 0x2C).substr(0, 16), "01ff00cd3f020100");
});

// As LINK 5.60 has it: an empty segment has no record and no number, wherever it stands.
CB_TEST("link.ne.an_empty_segment_is_not_in_the_file", [] {
    const auto empty = [](std::string_view name, std::string_view symbol) {
        Object o(name);
        const int text = o.segment(name, "CODE", 0);
        o.defines(symbol, text, 0);
        return o.done();
    };
    const std::string directives = "format windows dll option packcode=0 segment type data fixed segment type code fixed ";
    const File without = file(directives, {caller("callee"), callee()});
    const File f = file(directives, {caller("callee"), empty("NONE", "nothing"), callee(), empty("LAST", "end")});
    CB_CHECK_EQ(f.word(0x1C), 3u);
    CB_CHECK_EQ(f.word(0x0E), 3u);
    CB_CHECK_EQ(f.relocations(1), "0300010002000100");                  // (the callee's segment is the second all the same)
    CB_CHECK(f.bytes == without.bytes);
    CB_CHECK_EQ(file(directives, {caller("nothing"), empty("NONE", "nothing"), callee()}).relocations(1), "0300010002000000");       // the beginning of the next
    // behind the last one there is nothing to load
    Object o("a");
    const int text = o.segment("ONE", "CODE", 5), end = o.external("end");
    o.data(text, Bytes{0xB8, 0, 0, 0, 0});
    o.refers(1, 3, end);
    CB_CHECK_THROWS_AS(linking::Fault, (void)file(directives, {o.done(), empty("LAST", "end")}));
});

CB_TEST("link.ne.imports", [] {
    const File f = file("format windows dll import far_one KERNEL.5 import two USER.Two ", {caller("far_one")});
    CB_CHECK_EQ(f.word(0x1E), 2u);
    CB_CHECK_EQ(f.relocations(1), "0301010001000500");
    CB_CHECK_EQ(file("format windows dll import two USER.Two ", {caller("two")}).relocations(1), "0302010001000100");
});

CB_TEST("link.ne.a_call_in_the_segment_becomes_a_near_one", [] {
    Object o("a");
    const int text = o.segment("ONE", "CODE", 8);
    const int other = o.external("self");
    o.defines("self", text, 0);
    o.data(text, Bytes{0x55, 0x90, 0x9A, 0, 0, 0, 0, 0xCB});
    o.refers(3, 3, other);
    const Bytes object = o.done();
    CB_CHECK_EQ(file("format windows dll ", {object}).segment_bytes(1), "55900ee8faff90cb");
    CB_CHECK_EQ(file("format windows dll ", {object}).segment(1), "8 c70 8");       // (no relocations)
    CB_CHECK_EQ(file("format windows dll option nofarcalls ", {object}).relocations(1), "03000300ff000100");
});

CB_TEST("link.ne.a_near_call_leaves_the_instruction_before_it", [] {
    const auto made = [](Bytes code, std::initializer_list<std::uint32_t> calls) {
        Object o("a");
        const int text = o.segment("ONE", "CODE", static_cast<std::uint32_t>(code.size()));
        const int self = o.external("self");
        o.defines("self", text, 0);
        o.data(text, code);
        for (const std::uint32_t at : calls) o.refers(at, 3, self);
        return file("format windows dll ", {o.done()}).segment_bytes(1);
    };
    // mov ax,9000h: its last byte is no nop (and the file ends at an even place)
    CB_CHECK_EQ(made({0xB8, 0x00, 0x90, 0x9A, 0, 0, 0, 0, 0xCB}, {4}), "b800900e3ee8f8ffcb00");
    // the nop between two calls in a row is ours
    CB_CHECK_EQ(made({0x55, 0x55, 0x9A, 0, 0, 0, 0, 0x9A, 0, 0, 0, 0, 0xCB}, {3, 8}), "55550ee8faff360e3ee8f4ffcb00");
});

CB_TEST("link.ne.a_name_with_a_paragraph_of_its_own", [] {
    Object o("a");
    const int text = o.code("TEXT", Bytes{0xBA, 2, 0, 0x9A, 3, 0, 4, 0, 0xCB});
    const int huge = o.external("huge");
    o.refers(1, 2, huge);
    o.refers(4, 3, huge);
    o.defines_in_memory("huge", 0xA0, 5);
    const Bytes object = o.done(text);
    // (the loader has nothing to do for either)
    CB_CHECK_EQ(file("format windows ", {object}).segment_bytes(1), "baa000" "9a0800a000" "cb00");
    CB_CHECK_EQ(file("format windows option likelink ", {object}).segment_bytes(1), "ba0200" "cc03000400" "cb");
});

CB_TEST("link.ne.exports", [] {
    const File f = file("format windows dll export callee.3, caller resident ", {caller("callee"), callee()});
    CB_CHECK_EQ(f.table(0x26, 0x28), "015400000663616c6c6572010000");
    CB_CHECK_THROWS_AS(linking::Fault, file("format windows dll export nobody ", {callee()}));
    CB_CHECK_THROWS_AS(linking::Fault, file("format windows dll export caller.3, callee.3 ", {caller("callee"), callee()}));
});

CB_TEST("link.ne.details_of_microsofts_link", [] {
    Object o("a");
    const int data = o.segment("_DATA", "DATA", 5);
    o.group("DGROUP", {data});
    o.data(data, Bytes{1, 2, 0, 0});
    const Bytes object = o.done();
    CB_CHECK_EQ(file("format windows dll ", {object}).segment(1).substr(0, 1), "4");
    const File f = file("format windows dll option likelink ", {object});
    CB_CHECK_EQ(f.segment(1).substr(0, 1), "2");                        // (zeros at the end are not in the file)
    CB_CHECK_EQ(f.segment(1).back(), '5');
    CB_CHECK_EQ(f.word(2), 0x3C05u);                                    // version 5.60
});

CB_TEST("link.ne.too_much_data", [] {
    Object o("a");
    const int data = o.segment("_DATA", "DATA", 60000);
    o.group("DGROUP", {data});
    const Bytes object = o.done();
    CB_CHECK(!file("format windows dll option heapsize=5533 ", {object}).bytes.empty());
    CB_CHECK_THROWS_AS(linking::Fault, file("format windows dll option heapsize=5534 ", {object}));
});

CB_TEST("link.ne.a_selector_of_what_may_move", [] {
    Object o("a");
    const int text = o.code("ONE", Bytes{0xB8, 0, 0, 0xCB});
    const int other = o.external("callee");
    o.record(0x9D, {0xC8, 1, 0x56, static_cast<std::uint8_t>(other)});
    static_cast<void>(text);
    const Bytes made = o.done();
    CB_CHECK_EQ(file("format windows dll option packcode=0 ", {made, callee()}).relocations(1), "02000100ff000100");                    // by its entry
    CB_CHECK_EQ(file("format windows dll option packcode=0, selectorfixups ", {made, callee()}).relocations(1), "0200010002000000");
});

// `entryoffsets`, as LINK 4.00 and 5.00 have it: an offset that the object marks as the loader's (location 5) goes through an entry, with what stands at the
// place; another one is written in. The objects of an assembler have no such mark: there it is the offset of an entry that the module asks for.
CB_TEST("link.ne.offsets_for_the_loader", [] {
    const auto module = [](int location, std::uint8_t behind) {
        Object o("a");
        const int text = o.code("ONE", Bytes{0xB8, behind, 0, 0xCB});
        const int other = o.external("callee");
        o.refers(1, location, other);
        static_cast<void>(text);
        return o.done();
    };
    const std::string by_entry = "format windows dll option packcode=0, entryoffsets ";
    const File left = file(by_entry, {module(5, 0), callee()});
    CB_CHECK_EQ(left.relocations(1), "05000100ff000100");
    CB_CHECK_EQ(left.segment_bytes(1), "b8ffffcb");
    CB_CHECK_EQ(left.table(0x04, 0x2C).substr(0, 16), "01ff00cd3f020100");
    CB_CHECK_EQ(file(by_entry, {module(5, 1), callee()}).table(0x04, 0x2C).substr(0, 16), "01ff00cd3f020200");  // (callee + 1)
    const File there = file(by_entry, {module(1, 0), callee()});
    CB_CHECK_EQ(there.segment_bytes(1), "b80100cb");
    CB_CHECK_EQ(there.segment(1), "4 c70 4");                           // (no relocations)
    CB_CHECK_EQ(file(by_entry + "export callee.1 ", {module(1, 0), callee()}).relocations(1), "05000100ff000100");
    CB_CHECK_EQ(file(by_entry + "export callee.1 ", {module(1, 1), callee()}).segment_bytes(1), "b80200cb");    // (behind the entry)
    CB_CHECK_EQ(file("format windows dll option packcode=0 ", {module(5, 0), callee()}).segment_bytes(1), "b80100cb");                  // (as LINK 5.60)
});

// An export that the object asks for says how many words of parameters it has.
CB_TEST("link.ne.the_parameters_of_an_export", [] {
    Object o("a");
    o.defines("callee", o.code("ONE", Bytes{0xCB}), 0);
    Bytes words{0x80, 0xA0, 2, 5, 6};
    for (const char c : std::string_view("callee")) words.push_back(static_cast<std::uint8_t>(c));
    words.push_back(0);
    o.record(0x88, words);
    const Bytes made = o.done();
    CB_CHECK_EQ(file("format windows dll ", {made}).table(0x04, 0x2C).substr(0, 16), "01ff2bcd3f010000");
    CB_CHECK_EQ(file("format windows dll option upperexports ", {made}).table(0x04, 0x2C).substr(0, 16), "01ff03cd3f010000");           // (as LINK)
});
