// Debug information in linked programs (build/front/code_view_packing.hpp): what LINK 2.0 (32 bits) and LINK 5.60 (16 bits) leave in the same programs.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "build/front/code_view_packing.hpp"
#include "build/own_compiler.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

namespace stdfs = std::filesystem;
using cb::build::tools::Bits;

std::uint32_t number(std::string_view bytes, std::size_t at, int size = 4) {
    std::uint32_t v = 0;
    for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes.at(at + static_cast<std::size_t>(i)))) << (8 * i);
    return v;
}
int times(std::string_view in, std::string_view what) {
    int n = 0;
    for (std::size_t at = in.find(what); at != std::string_view::npos; at = in.find(what, at + 1)) ++n;
    return n;
}

struct Information {
    explicit Information(const std::string& program) {
        if (program.size() < 8 || program.compare(program.size() - 8, 4, "NB09") != 0) return;
        start = program.size() - number(program, program.size() - 4);
        all = program.substr(start);
    }
    // All parts of a kind.
    std::vector<std::string> parts(std::uint32_t kind) const {
        std::vector<std::string> out;
        if (all.empty()) return out;
        const std::size_t directory = number(all, 4);
        for (std::size_t i = 0; i < number(all, directory + 4); ++i) {
            const std::size_t entry = directory + 16 + 12 * i;
            if (number(all, entry, 2) == kind) out.push_back(all.substr(number(all, entry + 4), number(all, entry + 8)));
        }
        return out;
    }
    std::string part(std::uint32_t kind) const {
        const auto all_of_it = parts(kind);
        return all_of_it.size() == 1 ? all_of_it[0] : std::string();
    }
    std::string all;
    std::size_t start = 0;
};
constexpr std::uint32_t kSymbols = 0x125, kLines = 0x127, kGlobals = 0x129, kTypes = 0x12B, kFiles = 0x133, kStatics = 0x134;

struct Program {
    Program(std::string_view name, Bits bits, const std::vector<std::string>& link) : path(cb::testing::work_path("front-code-view-test") / name) {
        std::error_code error;
        stdfs::remove_all(path, error);
        stdfs::create_directories(path);
        const std::string node = "struct Node { struct Node *next; int v; };\n";
        cb::fs::write_text(path / "a.c", node + "int g; static struct Node first;\nstatic int inner(struct Node *n) { return n->v; }\nint f(int x)\n{\n    int y = x * 2;\n    first.v = y;\n    return inner(&first) + g;\n}\n");
        cb::fs::write_text(path / "b.c", node + "struct Node other; int _acrtused, f(int);\nint main(void) { other.v = 1; return f(other.v); }\n");
        cb::fs::write_text(path / "a.def", "LIBRARY a\nEXETYPE WINDOWS\n");   // (a library: it needs no beginning)
        const auto compiled = cb::build::tools::compile_c(bits, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "/Gs", "a.c", "b.c"}, path);
        CB_CHECK_EQ(compiled.exit_code, 0);
        const auto linked = cb::build::tools::link_c(bits, link, path);
        CB_CHECK(linked.out.find("not packed") == std::string::npos);
        bytes = cb::fs::read_text(path / "a.exe");
    }
    stdfs::path path;
    std::string bytes;
};

}  // namespace

CB_TEST("front_code_view_packing.a_program_of_32_bits", [] {
    const Program p("pe", Bits::ThirtyTwo, {"/nologo", "/debug", "/entry:main", "/subsystem:console", "/out:a.exe", "a.obj", "b.obj"});
    const Information has(p.bytes);
    // each type once, though two objects have it
    const std::string types = has.part(kTypes);
    CB_CHECK_EQ(times(types, "\x04Node"), 1);
    CB_CHECK_EQ(times(types, "\x04next"), 1);
    const std::string globals = has.part(kGlobals), statics = has.part(kStatics);
    CB_CHECK_EQ(times(globals, "\x01g"), 1);
    CB_CHECK_EQ(times(globals, "\x05other"), 1);
    CB_CHECK_EQ(times(globals, std::string("\x0E\0\0\4", 4)), 2);       // f and main: where they are
    CB_CHECK_EQ(times(statics, std::string("\x0E\0\0\4", 4)), 1);       // inner
    CB_CHECK_EQ(times(statics, std::string("\x0E\0\1\4", 4)), 1);       // first
    CB_CHECK_EQ(has.parts(kSymbols).size(), 2u);
    // the lines are the source's: the file by its name, the numbers from its beginning
    const auto lines = has.parts(kLines);
    CB_CHECK_EQ(lines.size(), 2u);
    CB_CHECK_EQ(times(has.part(kFiles), "\x03" "a.c"), 1);
    std::string numbers;
    for (const std::string& l : lines) {
        if (l.find("\x03" "a.c") == std::string::npos) continue;
        const std::size_t table = number(l, number(l, 4) + 4), count = number(l, table + 2, 2);
        for (std::size_t i = 0; i < count; ++i) numbers += std::to_string(number(l, table + 4 + 4 * count + 2 * i, 2)) + " ";
    }
    CB_CHECK(numbers.starts_with("3 5 6 7 8 "));   // (whether the last brace has a line of its own is the compiler's)
    // the program's header says where the information is and how long
    const std::size_t header = number(p.bytes, 0x3C);
    CB_CHECK(number(p.bytes, header + 24 + 96 + 6 * 8) != 0);
    std::string entry;
    for (const std::size_t n : {p.bytes.size() - has.start, std::size_t{0}, has.start})
        if (n != 0)
            for (int i = 0; i < 4; ++i) entry += static_cast<char>(n >> 8 * i);
    const std::size_t at = p.bytes.find(entry.substr(4));
    CB_CHECK(at != std::string::npos && at >= 8 && p.bytes.compare(at - 8, 4, entry.substr(0, 4)) == 0);
});

CB_TEST("front_code_view_packing.a_program_of_16_bits", [] {
    const Program p("ne", Bits::Sixteen, {"/NOLOGO", "/CO", "/NOI", "/NOD", "a+b,a.exe,nul,,a;"});
    const Information has(p.bytes);
    CB_CHECK_EQ(times(has.part(kTypes), "\x04Node"), 1);
    CB_CHECK_EQ(times(has.part(kGlobals), "\x05other"), 1);
    CB_CHECK_EQ(times(has.part(kStatics), std::string("\x0E\0\0\4", 4)), 1);
    CB_CHECK_EQ(times(has.part(kFiles), "\x03" "a.c"), 1);
    // without the switch there is none
    CB_CHECK(Information(Program("ne-plain", Bits::Sixteen, {"/NOLOGO", "/NOI", "/NOD", "a+b,a.exe,nul,,a;"}).bytes).all.empty());
});

namespace {

// How many records of a kind a table has, from its first record on; and whether one goes over the end of a page.
struct Counted {
    int records = 0;
    bool goes_over = false;
};
Counted count(std::string_view table, std::size_t from, std::uint32_t kind) {
    constexpr std::size_t kPage = 0x1000;
    Counted out;
    for (std::size_t at = from; at + 4 <= table.size();) {
        const std::size_t size = number(table, at, 2) + 2;
        if (size == 2) break;
        out.records += number(table, at + 2, 2) == kind ? 1 : 0;
        out.goes_over |= (at - from) / kPage != (at - from + size - 1) / kPage;
        at += size;
    }
    return out;
}

}  // namespace

// Fillers at the end of a page are for the tables of names; a module's own symbols go on over it. Of a function that two modules have one is told of.
CB_TEST("front_code_view_packing.pages_and_functions_that_are_there_twice", [] {
    const Program p("pages", Bits::Sixteen, {"/NOLOGO", "/CO", "/NOI", "/NOD", "a+b,a.exe,nul,,a;"});       // (its folder and a.def)
    std::string many = "inline int twice(int x) { return 2 * x; }\n";
    for (int i = 0; i < 150; ++i) many += "int function_with_a_long_name_" + std::to_string(i) + "(int first, int second) { return first - second; }\n";
    cb::fs::write_text(p.path / "c.cpp", many + "int c(int x) { return twice(x); }\n");
    cb::fs::write_text(p.path / "d.cpp", "inline int twice(int x) { return 2 * x; }\nextern \"C\" { int _acrtused; }\nint d(int x) { return twice(x); }\n");
    CB_CHECK_EQ(cb::build::tools::compile_c(Bits::Sixteen, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "/Gs", "c.cpp", "d.cpp"}, p.path).exit_code, 0);
    CB_CHECK_EQ(cb::build::tools::link_c(Bits::Sixteen, {"/NOLOGO", "/CO", "/NOI", "/NOD", "c+d,c.exe,nul,,a;"}, p.path).exit_code, 0);
    const Information has(cb::fs::read_text(p.path / "c.exe"));
    constexpr std::uint32_t kFiller = 0x402;
    constexpr std::size_t kSignature = 4, kTableHead = 16;
    const std::vector<std::string> symbols = has.parts(kSymbols);
    std::string all;
    bool goes_over = false;
    for (const std::string& s : symbols) {
        all += s;
        CB_CHECK_EQ(count(s, kSignature, kFiller).records, 0);
        goes_over |= count(s, kSignature, kFiller).goes_over;
    }
    CB_CHECK(goes_over);
    if (cb::env::flag("CB_NEW_LINKER")) CB_CHECK_EQ(times(all, "\x05twice"), 1);      // (x86link leaves both, Microsoft's has one)
    const Counted names = count(std::string_view(has.part(kGlobals)).substr(0, kTableHead + number(has.part(kGlobals), 4)), kTableHead, kFiller);
    CB_CHECK(names.records > 0 && !names.goes_over);
});

// With the C library 16 bytes of 0 stand before the code of a program for DOS: an object that no debugger is told of. (That a.obj asks for it is enough.)
CB_TEST("front_code_view_packing.a_program_for_dos", [] {
    const stdfs::path path = cb::testing::work_path("front-code-view-test") / "dos";
    std::error_code error;
    stdfs::remove_all(path, error);
    stdfs::create_directories(path);
    cb::fs::write_text(path / "a.c", "int _acrtused;\nint main(void)\n{\n    return 7;\n}\n");
    CB_CHECK_EQ(cb::build::tools::compile_c(Bits::Sixteen, {"/c", "/nologo", "/Z7", "/Od", "/Gs", "a.c"}, path).exit_code, 0);
    // (where the program starts: a segment of one RETF, and a stack)
    const auto record = [](char kind, std::string_view body) { return std::string{kind, static_cast<char>(body.size() + 1), '\0'} + std::string(body) + '\0'; };
    using namespace std::string_view_literals;
    cb::fs::write_text(path / "start.obj", record('\x80', "\5start"sv) + record('\x96', "\0\5_TEXT\4CODE\5STACK"sv) + record('\x98', "\x48\1\0\2\3\1"sv) + record('\x98', "\x74\0\2\4\4\1"sv)
                                               + record('\xA0', "\1\0\0\xCB"sv) + record('\x8A', "\xC0\x50\1\0\0"sv));
    constexpr std::size_t kPage = 16;
    const auto linked = cb::build::tools::link_c(Bits::Sixteen, {"/NOLOGO", "/CO", "/NOD", "a+start,a.exe,nul,;"}, path);
    CB_CHECK_EQ(linked.exit_code, 0);
    const std::string program = cb::fs::read_text(path / "a.exe");
    CB_CHECK_EQ(program.substr(kPage * number(program, 8, 2), kPage), std::string(kPage, '\0'));
    CB_CHECK_EQ(times(Information(program).part(kFiles), "\x03" "a.c"), 1);
    if (!cb::env::flag("CB_NEW_LINKER")) return;
    // A .com file is loaded as it is: Microsoft's LINK writes a file of its own beside it. (Without the C library and its start.)
    CB_CHECK_EQ(cb::build::tools::compile_c(Bits::Sixteen, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "/Gs", "a.c"}, path).exit_code, 0);
    CB_CHECK_EQ(cb::build::tools::link_c(Bits::Sixteen, {"/NOLOGO", "/CO", "/TINY", "/NOD", "a+start,b.com,nul,;"}, path).exit_code, 0);
    CB_CHECK_EQ(cb::build::tools::link_c(Bits::Sixteen, {"/NOLOGO", "/TINY", "/NOD", "a+start,c.com,nul,;"}, path).exit_code, 0);
    CB_CHECK(cb::fs::read_text(path / "b.com") == cb::fs::read_text(path / "c.com"));
    CB_CHECK(!stdfs::exists(path / "c.dbg"));
    const Information beside(cb::fs::read_text(path / "b.dbg"));
    CB_CHECK_EQ(beside.start, 4u);                                      // (the time)
    CB_CHECK_EQ(times(beside.part(kFiles), "\x03" "a.c"), 1);
});

CB_TEST("front_code_view_packing.what_is_not_whole_stays", [] {
    const Program p("cut", Bits::ThirtyTwo, {"/nologo", "/debug", "/entry:main", "/subsystem:console", "/out:a.exe", "a.obj", "b.obj"});
    std::vector<std::uint8_t> program(p.bytes.begin(), p.bytes.end());
    const auto packed = program;
    CB_CHECK_EQ(cb::build::front::pack_code_view(program), std::string());       // (it is packed)
    CB_CHECK(program == packed);
    program = {'N', 'B', '0', '5', 0, 0, 0, 0, 'N', 'B', '0', '5', 0xFF, 0, 0, 0};
    const auto broken = program;
    CB_CHECK(!cb::build::front::pack_code_view(program).empty());
    program = broken;
    program[12] = 16;
    CB_CHECK(!cb::build::front::pack_code_view(program).empty());
    CB_CHECK_EQ(program.size(), broken.size());
});

namespace {

// A module's lines: each file with the numbers of its lines, a bar between places that do not follow each other.
std::string files_and_lines(std::string_view l) {
    std::string out;
    for (std::size_t i = 0; i < number(l, 0, 2); ++i) {
        const std::size_t file = number(l, 4 + 4 * i), runs = number(l, file, 2), name = file + 4 + 12 * runs;
        out += (i == 0 ? "" : "; ") + std::string(l.substr(name + 1, number(l, name, 1))) + ":";
        for (std::size_t r = 0; r < runs; ++r) {
            const std::size_t table = number(l, file + 4 + 4 * r), count = number(l, table + 2, 2);
            if (r != 0) out += " |";
            for (std::size_t n = 0; n < count; ++n) out += " " + std::to_string(number(l, table + 4 + 4 * count + 2 * n, 2));
            // (what the header of the file says of a place: from its first line on, to its last byte)
            const std::size_t range = file + 4 + 4 * runs + 8 * r;
            CB_CHECK_EQ(number(l, range), number(l, table + 4));
            CB_CHECK(number(l, range + 4) >= number(l, table + 4 * count));
        }
    }
    return out;
}

}  // namespace

// Functions in a header, statements in a file read inside of a function, #line, and functions the linker may leave out: as LINK 2.0 has them.
CB_TEST("front_code_view_packing.lines_of_several_files", [] {
    const auto path = cb::testing::work_path("front-code-view-test") / "files";
    std::error_code error;
    stdfs::remove_all(path, error);
    stdfs::create_directories(path);
    cb::fs::write_text(path / "h.h", "static int inh(int a)\n{\n    g += a;\n    return a * 2;\n}\n");
    cb::fs::write_text(path / "part.h", "\n\n\n    g = 5;\n    g += 7;\n");     // (4 is the function's own first line too)
    cb::fs::write_text(path / "a.c", "int g, _acrtused;\n#include \"h.h\"\nint two(void)\n{\n#include \"part.h\"\n    return g;\n}\nint main(void)\n{\n    g = inh(two());\n"
                                     "#line 40 \"other.y\"\n    g--;\n#line 3 \"a.c\"\n    return g;\n}\n");
    cb::fs::write_text(path / "b.c", "int p(void) { return 1; }\nint q(void) { return 2; }\n");
    cb::fs::write_text(path / "a.def", "LIBRARY a\nEXETYPE WINDOWS\n");
    const auto lines = [&](Bits bits, const std::vector<std::string>& compile, const std::vector<std::string>& link) {
        CB_CHECK_EQ(cb::build::tools::compile_c(bits, compile, path).exit_code, 0);
        const auto linked = cb::build::tools::link_c(bits, link, path);
        CB_CHECK_EQ(linked.exit_code == 0 ? std::string() : linked.out, std::string());
        // (LINK numbers the modules from the last to the first, x86link the other way round)
        std::vector<std::string> all;
        for (const std::string& l : Information(cb::fs::read_text(path / "a.exe")).parts(kLines)) all.push_back(files_and_lines(l) + "\n");
        std::ranges::sort(all);
        std::string out;
        for (const std::string& l : all) out += l;
        return out;
    };
    const std::string both = "b.c: 1 2\nh.h: 2 3 4 5; a.c: 4 | 6 7 9 10 | 3 4; part.h: 4 5; other.y: 40\n";
    const std::vector<std::string> link_32{"/nologo", "/debug", "/entry:main", "/subsystem:console", "/out:a.exe", "a.obj", "b.obj"};
    CB_CHECK_EQ(lines(Bits::ThirtyTwo, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "a.c", "b.c"}, link_32), both);
    CB_CHECK(lines(Bits::ThirtyTwo, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "/Gy", "b.c", "a.c"}, link_32).find("h.h: 2 3 4 5; a.c: 4 ") != std::string::npos);
    const std::vector<std::string> link_16{"/NOLOGO", "/CO", "/NOI", "/NOD", "a+b,a.exe,nul,,a;"};
    CB_CHECK_EQ(lines(Bits::Sixteen, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "/Gs", "a.c", "b.c"}, link_16), both);
});

// The jumps to functions of a DLL have names too, and get their places after all modules: they stand over nobody else's.
CB_TEST("front_code_view_packing.names_of_a_dll_and_a_library", [] {
    const auto path = cb::testing::work_path("front-code-view-test") / "dll";
    std::error_code error;
    stdfs::remove_all(path, error);
    stdfs::create_directories(path);
    cb::fs::write_text(path / "d.c", "__declspec(dllexport) int __stdcall far_one(int a) { return a; }\n__declspec(dllexport) int __stdcall far_two(int a) { return a; }\n");
    cb::fs::write_text(path / "l.c", "int __stdcall far_two(int);\nint near_one(int a) { return far_two(a) + 1; }\n");
    cb::fs::write_text(path / "m.c", "int __stdcall far_one(int); int near_one(int);\nint main(void) { return far_one(1) + near_one(2); }\n");
    CB_CHECK_EQ(cb::build::tools::compile_c(Bits::ThirtyTwo, {"/c", "/nologo", "/Zl", "/Z7", "d.c", "l.c", "m.c"}, path).exit_code, 0);
    CB_CHECK_EQ(cb::build::tools::link_c(Bits::ThirtyTwo, {"/nologo", "/dll", "/noentry", "/out:d.dll", "/implib:d.lib", "d.obj"}, path).exit_code, 0);
    CB_CHECK_EQ(cb::build::tools::library_c(Bits::ThirtyTwo, {"/nologo", "/out:l.lib", "l.obj"}, path).exit_code, 0);
    const auto linked = cb::build::tools::link_c(Bits::ThirtyTwo, {"/nologo", "/debug", "/entry:main", "/subsystem:console", "/out:a.exe", "m.obj", "l.lib", "d.lib"}, path);
    CB_CHECK_EQ(linked.exit_code == 0 ? linked.out : "failed: " + linked.out, std::string());
    const std::string names = Information(cb::fs::read_text(path / "a.exe")).part(0x12A);
    for (const char* const name : {"\x05_main", "\x09_near_one", "\x0A_far_one@4", "\x0A_far_two@4"}) CB_CHECK_EQ(times(names, name), 1);
});

// A module that uses a precompiled header (/Yu) says only where the types of its first numbers are: in the module that made the header (/Yc).
CB_TEST("front_code_view_packing.types_of_a_precompiled_header", [] {
    constexpr std::uint32_t kMark = 0x12345678, kPrecompiledTypes = 0x12F, kOwnTypes = 0x121;
    const auto put = [](std::vector<std::uint8_t>& to, std::initializer_list<std::uint32_t> words) {
        for (const std::uint32_t w : words) to.insert(to.end(), {static_cast<std::uint8_t>(w), static_cast<std::uint8_t>(w >> 8)});
    };
    std::vector<std::uint8_t> maker, user;
    put(maker, {1, 0, 6, 0x1, 1, 0x74});                                // 1000h: const int
    put(maker, {6, 0x14, kMark & 0xFFFF, kMark >> 16});                 // the end of the header
    put(maker, {6, 0x2, 0xA, 0x1000});                                  // 1002h: a pointer to it
    put(user, {1, 0, 12, 0x13, 0x1000, 1, kMark & 0xFFFF, kMark >> 16, 0});
    put(user, {6, 0x2, 0xA, 0x1000});                                   // 1001h: the same pointer
    const auto program = [&](std::uint32_t mark_of_user) {
        std::vector<std::uint8_t> theirs = user, out{'N', 'B', '0', '5', 0, 0, 0, 0};
        theirs[12] = static_cast<std::uint8_t>(mark_of_user);
        const std::size_t first = out.size(), second = first + maker.size(), directory = second + theirs.size();
        out.insert(out.end(), maker.begin(), maker.end());
        out.insert(out.end(), theirs.begin(), theirs.end());
        out[4] = static_cast<std::uint8_t>(directory);
        const auto low = [](std::size_t v) { return static_cast<std::uint32_t>(v); };
        put(out, {16, 12, 2, 0, 0, 0, 0, 0});
        put(out, {kOwnTypes, 1, low(second), 0, low(theirs.size()), 0});
        put(out, {kPrecompiledTypes, 2, low(first), 0, low(maker.size()), 0});
        out.insert(out.end(), {'N', 'B', '0', '5'});
        put(out, {low(out.size()) + 4, 0});
        return out;
    };
    std::vector<std::uint8_t> packed = program(kMark & 0xFF);
    CB_CHECK_EQ(cb::build::front::pack_code_view(packed), "");
    const std::string types = Information(std::string(packed.begin(), packed.end())).part(kTypes);
    CB_CHECK_EQ(number(types, 4), 2u);                                  // const int and the pointer, once each
    std::vector<std::uint8_t> other = program(0);
    CB_CHECK_EQ(cb::build::front::pack_code_view(other), "the types of a precompiled header are not there");
});
