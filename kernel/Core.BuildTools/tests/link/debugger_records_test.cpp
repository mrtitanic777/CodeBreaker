// What a program for Windows NT has for debuggers. The expected records are those of LINK 2.50 before CVPACK.
#include "build/link/debugger_records.hpp"

#include <compare>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/link/portable_executable.hpp"
#include "core/testing.hpp"
#include "small_coff.hpp"
#include "small_objects.hpp"

using namespace small_objects;

namespace {

enum Kind : std::uint32_t { kModule = 0x120, kTypes = 0x121, kPublics = 0x123, kSymbols = 0x124, kLines = 0x127, kLibraries = 0x128, kSections = 0x12D };
constexpr std::uint32_t kNoModule = 0xFFFF;

struct Entry {
    std::uint32_t type = 0;
    Bytes bytes;
};
// What the directory for debuggers names.
std::vector<Entry> entries(const Bytes& file) {
    constexpr std::size_t kDirectory = 0x78 + 6 * 8, kSectionHeads = 0xF8, kSectionHead = 40, kEntry = 28;
    const std::size_t header = linking::number_at(file, 0x3C, 4);
    const std::uint32_t address = linking::number_at(file, header + kDirectory, 4), size = linking::number_at(file, header + kDirectory + 4, 4);
    std::vector<Entry> out;
    for (std::size_t s = header + kSectionHeads; size != 0 && s < header + kSectionHeads + kSectionHead * linking::number_at(file, header + 6, 2); s += kSectionHead) {
        const std::uint32_t from = linking::number_at(file, s + 12, 4);
        if (address < from || address >= from + linking::number_at(file, s + 16, 4)) continue;
        for (std::size_t e = linking::number_at(file, s + 20, 4) + address - from, i = 0; i < size / kEntry; ++i, e += kEntry) {
            const auto begin = file.begin() + linking::number_at(file, e + 24, 4);
            out.push_back({linking::number_at(file, e + 12, 4), Bytes(begin, begin + linking::number_at(file, e + 16, 4))});
        }
    }
    return out;
}

struct Where {
    std::uint32_t kind = 0, module = 0;
    auto operator<=>(const Where&) const = default;
};
using Parts = std::map<Where, Bytes>;
Parts parts(const Bytes& view) {
    Parts out;
    const std::uint32_t directory = linking::number_at(view, 4, 4);
    for (std::uint32_t i = 0; i < linking::number_at(view, directory + 4, 4); ++i) {
        const std::size_t e = directory + 16 + 12 * i;
        const auto begin = view.begin() + linking::number_at(view, e + 4, 4);
        out[{linking::number_at(view, e, 2), linking::number_at(view, e + 2, 2)}] = Bytes(begin, begin + linking::number_at(view, e + 8, 4));
    }
    return out;
}

Bytes program(std::vector<Bytes> objects, const std::string& more = "") {
    const auto made = linked("debug codeview all format windows nt name t.exe option rdata, likelink32, start=start " + more, std::move(objects));
    return linking::portable_executable(*made.program, Bytes(0x80), {}, 0);
}
struct Number {
    std::uint32_t value = 0;
    int size = 0;
};
Bytes numbers(std::initializer_list<Number> all) {
    Bytes out;
    for (const auto& [v, size] : all) linking::put(out, v, size);
    return out;
}

// Two functions of one file, a variable, and a symbol that names the second function.
Bytes object_with_lines() {
    CoffObject o;
    o.file("a.c");
    const int symbols = o.section(".debug$S", CoffObject::kForDebuggers, numbers({{1, 4}, {0, 4}, {0, 2}}));
    const int types = o.section(".debug$T", CoffObject::kForDebuggers, numbers({{1, 4}, {6, 2}, {1, 2}, {0x74, 4}}));
    static_cast<void>(types);
    const int code = o.section(".text", CoffObject::kCode, Bytes(0x20, std::uint8_t{0xC3}), 16);
    const int data = o.section(".data", CoffObject::kData, Bytes{1, 2, 3, 4}, 4);
    o.function("start", code, 0, 0x10, 7, {{4, 1}});
    o.function("other", code, 0x10, 0x10, 20, {});
    o.symbol("value", data, 0);
    const std::uint32_t it = o.symbol("it", code, 0x10, CoffObject::kStatic);
    o.refers(symbols, 4, it, CoffObject::kFromSection);
    o.refers(symbols, 8, it, CoffObject::kSectionNumber);
    return o.done();
}

}  // namespace

CB_TEST("link.debug.a_program_says_nothing_unasked", [] {
    const auto made = linked("format windows nt option rdata, likelink32, start=start ", {object_with_lines()});
    CB_CHECK(entries(linking::portable_executable(*made.program, Bytes(0x80), {}, 0)).empty());
});

CB_TEST("link.debug.modules_names_symbols_and_lines", [] {
    CoffObject second;
    second.symbol("helper", second.section(".text", CoffObject::kCode, Bytes{0xC3}, 16), 0);
    const std::vector<Entry> all = entries(program({object_with_lines(), second.done()}));
    CB_CHECK_EQ(all.size(), 2u);
    CB_CHECK_EQ(all.at(0).type, 4u);                                    // the program's name, then CodeView
    CB_CHECK_EQ(all.at(1).type, 2u);
    CB_CHECK(cb::as_text(all.at(0).bytes).substr(12).starts_with("t.exe"));
    CB_CHECK(cb::as_text(all.at(1).bytes).starts_with("NB05"));
    const Parts p = parts(all.at(1).bytes);

    // The last module is number 1.
    Bytes module = numbers({{0, 2}, {0, 2}, {1, 2}, {0x5643, 2}, {1, 2}, {0, 2}, {0, 4}, {0x20, 4}});
    linking::put_text(module, "1.obj");
    CB_CHECK(p.at({kModule, 2}) == module);
    CB_CHECK_EQ(linking::number_at(p.at({kModule, 1}), 12, 4), 0x20u);

    // Names from the last letter to the first; .data is the third section, behind .rdata with the directory.
    Bytes names = numbers({{1, 4}});
    const auto name = [&](std::string_view text, std::uint32_t section, std::uint32_t offset) {
        cb::append(names, numbers({{static_cast<std::uint32_t>(11 + text.size()), 2}, {0x203, 2}, {offset, 4}, {section, 2}, {0, 2}}));
        linking::put_text(names, text);
    };
    name("value", 3, 0);
    name("start", 1, 0);
    name("other", 1, 0x10);
    CB_CHECK(p.at({kPublics, 2}) == names);

    CB_CHECK(p.at({kSymbols, 2}) == numbers({{1, 4}, {0x10, 4}, {1, 2}}));
    CB_CHECK(!p.contains({kSymbols, 1}));
    CB_CHECK(p.at({kTypes, 2}) == numbers({{1, 4}, {6, 2}, {1, 2}, {0x74, 4}}));

    // One file, one stretch of code: 0 to 1Fh, with three lines.
    Bytes lines = numbers({{1, 2}, {1, 2}, {0x14, 4}, {0, 4}, {0x1F, 4}, {1, 2}, {0, 2}, {1, 2}, {0, 2}, {0x28, 4}, {0, 4}, {0x1F, 4}});
    linking::put_text(lines, "a.c");
    cb::append(lines, numbers({{1, 2}, {3, 2}, {0, 4}, {4, 4}, {0x10, 4}, {7, 2}, {8, 2}, {20, 2}, {0, 2}}));
    CB_CHECK(p.at({kLines, 2}) == lines);

    CB_CHECK(p.at({kLibraries, kNoModule}) == Bytes{0});
    CB_CHECK_EQ(linking::number_at(p.at({kSections, kNoModule}), 0, 2), 5u);        // (.reloc as well, and one for what has no section)
});

// A damaged object is refused, or what is damaged is left out: no byte of it leads the reader or the writer astray.
CB_TEST("link.debug.damaged_objects", [] {
    const Bytes whole = object_with_lines();
    int refused = 0, taken = 0;
    const auto attempt = [&](Bytes object) {
        try {
            const auto made = linked("debug codeview all format windows nt name t.exe option rdata, likelink32, start=start ", {std::move(object)});
            static_cast<void>(linking::portable_executable(*made.program, Bytes(0x80), {}, 0));
            ++taken;
        } catch (const linking::Fault&) {
            ++refused;
        }
    };
    constexpr std::size_t kHeader = 20, kSection = 40, kLinesPlace = 28, kLinesCount = 34, kSymbol = 18;
    const std::size_t code = kHeader + 2 * kSection, symbols = linking::number_at(whole, 8, 4), count = linking::number_at(whole, 12, 4);
    // Where the lines are, and how many: outside of the file.
    for (const std::uint32_t place : {static_cast<std::uint32_t>(whole.size()) - 1, 0x7FFFFFFFu, 0xFFFFFFFFu}) {
        Bytes o = whole;
        linking::put_at(o, code + kLinesPlace, place, 4);
        attempt(std::move(o));
    }
    Bytes many = whole;
    linking::put_at(many, code + kLinesCount, 0xFFFF, 2);
    attempt(std::move(many));
    CB_CHECK_EQ(taken, 4);                                              // (without lines)
    // Every double word of the symbols and of the records behind them (.file, .bf, .lf, .ef, functions).
    for (std::size_t at = symbols; at + 4 <= symbols + count * kSymbol; ++at)
        for (const std::uint32_t v : {0xFFFFFFFFu, 0x7FFFFFFFu, static_cast<std::uint32_t>(whole.size())}) {
            Bytes o = whole;
            linking::put_at(o, at, v, 4);
            attempt(std::move(o));
        }
    // More records behind the last symbol than there are, and an object that ends early.
    Bytes last = whole;
    last[symbols + count * kSymbol - 1] = 0xFF;
    attempt(std::move(last));
    for (std::size_t size = kHeader; size < whole.size(); size += 7) attempt(Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size)));
    CB_CHECK(refused > 0 && taken > 4);
});

// What belongs to a function that another module has as well goes with it.
CB_TEST("link.debug.functions_that_are_there_twice", [] {
    const auto object = [](std::uint32_t mark) {
        CoffObject o;
        const int f = o.apart("shared", 2, Bytes(8, std::uint8_t{0xC3}));
        if (mark == 1) o.symbol("start", o.section(".text", CoffObject::kCode, Bytes{0xC3}), 0);
        const int s = o.section(".debug$S", CoffObject::kForDebuggers | CoffObject::kApart, numbers({{1, 4}, {mark, 4}}));
        o.goes_with(".debug$S", s, f);
        return o.done();
    };
    const Parts p = parts(entries(program({object(1), object(2)}, "")).at(1).bytes);
    CB_CHECK(p.at({kSymbols, 2}) == numbers({{1, 4}, {1, 4}}));
    CB_CHECK(!p.contains({kSymbols, 1}));
});

// The records of the frames are sorted by address, and each says where its function is.
CB_TEST("link.debug.frames", [] {
    constexpr std::uint16_t kFromBase = 7;
    CoffObject o;
    const int code = o.section(".text", CoffObject::kCode, Bytes(0x20, std::uint8_t{0xC3}), 16);
    const int frames = o.section(".debug$F", CoffObject::kForDebuggers, numbers({{0, 4}, {5, 4}, {0, 4}, {0, 4}, {0, 4}, {6, 4}, {0, 4}, {0, 4}}));
    o.symbol("start", code, 0);
    o.refers(frames, 0, o.symbol("late", code, 0x10), kFromBase);
    o.refers(frames, 16, o.symbol("early", code, 4), kFromBase);
    const std::vector<Entry> all = entries(program({o.done()}));
    CB_CHECK_EQ(all.size(), 3u);
    CB_CHECK_EQ(all.at(1).type, 3u);
    CB_CHECK(all.at(1).bytes == numbers({{0x1004, 4}, {6, 4}, {0, 4}, {0, 4}, {0x1010, 4}, {5, 4}, {0, 4}, {0, 4}}));
});
