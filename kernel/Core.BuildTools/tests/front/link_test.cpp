// Programs and libraries made by one command, from the source to the linked file (build/own_compiler.hpp).
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "build/front/link_command.hpp"
#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

namespace stdfs = std::filesystem;
using cb::build::tools::Bits;
using cb::build::tools::compile_c;

struct Folder {
    explicit Folder(std::string_view name) : path(cb::testing::work_path("front-link-test") / name) {
        std::error_code error;
        stdfs::remove_all(path, error);
        stdfs::create_directories(path);
    }
    std::string run(const std::vector<std::string>& arguments, int exit_code = 0, Bits bits = Bits::ThirtyTwo) const {
        const auto run = compile_c(bits, arguments, path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        return run.out;
    }
    void write(const char* name, std::string_view text) const { cb::fs::write_text(path / name, text); }
    std::string read(const char* name) const { return cb::fs::read_text(path / name); }
    bool has(const char* name) const { return stdfs::exists(path / name); }
    stdfs::path path;
};

std::uint32_t number(const std::string& bytes, std::size_t at, int size = 4) {
    std::uint32_t v = 0;
    for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes.at(at + static_cast<std::size_t>(i)))) << (8 * i);
    return v;
}
// What a section of a program may do (0: there is no such section).
std::uint32_t kind_of_section(const std::string& program, std::string name) {
    name.resize(8);
    const std::size_t header = number(program, 0x3C);
    const std::size_t sections = header + 24 + number(program, header + 20, 2);
    for (std::size_t i = 0; i < number(program, header + 6, 2); ++i)
        if (program.compare(sections + 40 * i, 8, name) == 0) return number(program, sections + 40 * i + 36);
    return 0;
}

}  // namespace

CB_TEST("front_link.a_library_and_a_program_that_uses_it", [] {
    const Folder f("library");
    f.write("a.c", "__declspec(dllexport) int __stdcall twice(int a) { return a * 2; }\n__declspec(dllexport) int counter = 7;\n"
                   "int plain(int a) { return a + counter; }\nint __stdcall start(void *h, int why, void *r) { return 1; }\n");
    f.write("a.def", "LIBRARY a ; its name\nEXPORTS\n plain @5\n");
    CB_CHECK_EQ(f.run({"/LD", "/Zl", "a.c", "a.def", "/link", "/entry:start"}), std::string("a.c\n"));
    const std::string library = f.read("a.dll");
    for (const std::string name : {"_twice@4", "counter", "plain"}) CB_CHECK(library.find('\0' + name + '\0') != std::string::npos);
    CB_CHECK(f.has("a.lib") && !f.has("a.imp"));
    // (it is a DLL)
    CB_CHECK((number(library, number(library, 0x3C) + 22, 2) & 0x2000) != 0);

    f.write("b.c", "__declspec(dllimport) int __stdcall twice(int);\n__declspec(dllimport) extern int counter;\nint plain(int);\n"
                   "int start(void) { return twice(counter) + plain(1); }\n");
    CB_CHECK_EQ(f.run({"/Zl", "/O2", "/Feuse", "b.c", "a.lib", "/link", "/entry:start", "/subsystem:console"}), std::string("b.c\n"));
    const std::string program = f.read("use.exe");
    CB_CHECK(program.find("a.dll") != std::string::npos && program.find("_twice@4") != std::string::npos);
    CB_CHECK_EQ(number(program, number(program, 0x3C) + 92, 2), 3u);
});

CB_TEST("front_link.data_that_is_only_read_stays_apart", [] {
    const Folder f("rdata");
    f.write("a.c", "int _except_list;\nint _except_handler3(void) { return 1; }\nint v = 1;\nint start(void) { __try { v++; } __except (1) { return 2; } return v; }\n");
    CB_CHECK_EQ(f.run({"/Zl", "a.c", "/link", "/entry:start", "/subsystem:console"}), std::string("a.c\n"));
    const std::uint32_t kind = kind_of_section(f.read("a.exe"), ".rdata");
    CB_CHECK(kind != 0 && (kind & 0x80000000u) == 0);
});

// Reserved and used at once, of the stack and of the heap: LINK's own numbers, and those given.
CB_TEST("front_link.stack_and_heap", [] {
    const Folder f("stack");
    f.write("a.c", "int start(void) { return 0; }\n");
    const auto sizes = [&](std::vector<std::string> more) {
        std::vector<std::string> all = {"/Zl", "a.c"};
        all.insert(all.end(), more.begin(), more.end());
        all.insert(all.end(), {"/link", "/entry:start", "/subsystem:console"});
        if (more.empty()) all.push_back("/heap:0x30000,0x3000");
        CB_CHECK_EQ(f.run(all), std::string("a.c\n"));
        const std::string program = f.read("a.exe");
        const std::size_t at = number(program, 0x3C) + 0x60;
        return std::vector<std::uint32_t>{number(program, at), number(program, at + 4), number(program, at + 8), number(program, at + 12)};
    };
    CB_CHECK(sizes({"/F", "20000"}) == std::vector<std::uint32_t>{20000, 0x1000, 0x100000, 0x1000});
    CB_CHECK(sizes({}) == std::vector<std::uint32_t>{0x100000, 0x1000, 0x30000, 0x3000});
});

CB_TEST("front_link.what_is_missing_is_said", [] {
    const Folder f("missing");
    f.write("a.c", "int other(void);\nint start(void) { return other(); }\n");
    const std::string said = f.run({"/Zl", "a.c", "/link", "/entry:start", "/subsystem:console"}, 2);
    CB_CHECK(said.find("_other") != std::string::npos && said.find("Open Watcom") == std::string::npos);
    CB_CHECK(f.run({"/Zl", "a.c", "/link", "/nosuch"}, 2).find("LNK4044") != std::string::npos);
    f.run({"/Zl", "a.c"}, 2, Bits::Sixteen);
});

// (measured with LINK 2.50: with /Gy what nothing refers to is left out, and what only such a function refers to; /DEBUG keeps it unless /OPT:REF is said)
CB_TEST("front_link.functions_nobody_calls_are_left_out", [] {
    const Folder f("unused");
    f.write("a.c", "int leaf(void) { return 0x12345671; }\nint root(void) { return leaf() + 0x12345672; }\nint by_data(void) { return 0x12345673; }\nint (*table[2])(void) = {by_data, 0};\n"
                   "static int called(void) { return 0x12345674; }\nint again(int k) { return k ? again(k - 1) : 0x12345675; }\nint exported(void) { return 0x12345676; }\nint start(void) { return called(); }\n");
    const auto kept = [&](std::vector<std::string> more) {
        std::vector<std::string> all = {"/Zl", "/Gy", "/Od", "a.c", "/link", "/entry:start", "/subsystem:console", "/export:exported"};
        all.insert(all.end(), more.begin(), more.end());
        CB_CHECK_EQ(f.run(all), std::string("a.c\n"));
        const std::string program = f.read("a.exe");
        std::string out;
        for (char n = 1; n <= 6; ++n)
            if (program.find(std::string(1, static_cast<char>(0x70 + n)) + "\x56\x34\x12") != std::string::npos) out += static_cast<char>('0' + n);
        return out;
    };
    CB_CHECK_EQ(kept({}), "346");
    CB_CHECK_EQ(kept({"/OPT:REF"}), "346");
    CB_CHECK_EQ(kept({"/OPT:NOREF"}), "123456");
    CB_CHECK_EQ(kept({"/DEBUG"}), "123456");
    CB_CHECK_EQ(kept({"/DEBUG", "/OPT:REF"}), "346");
    CB_CHECK_EQ(kept({"/INCLUDE:_leaf"}), "1346");
});

CB_TEST("front_link.a_name_defined_twice_is_an_error", [] {
    const Folder f("twice");
    f.write("a.c", "int twice(void) { return 1; }\nint start(void) { return twice(); }\n");
    f.write("b.c", "int twice(void) { return 2; }\n");
    const std::string first = "a.c\nb.c\nb.obj : error LNK2005: _twice already defined in a.obj\na.exe : error LNK1169: one or more multiply defined symbols found\n";
    CB_CHECK_EQ(f.run({"/Zl", "a.c", "b.c", "/link", "/entry:start", "/subsystem:console"}, 2), first);
    CB_CHECK_EQ(f.run({"/Zl", "/Gy", "a.c", "b.c", "/link", "/entry:start", "/subsystem:console"}, 2), first);
    CB_CHECK_EQ(f.run({"/Zl", "/Gy", "a.c", "b.c", "/link", "/entry:start", "/subsystem:console", "/OPT:NOREF"}, 2), first);
    CB_CHECK(!f.has("a.exe"));
    CB_CHECK_EQ(f.run({"/Zl", "a.c", "b.c", "/link", "/entry:start", "/subsystem:console", "/FORCE"}), std::string("a.c\nb.c\nb.obj : warning LNK4006: _twice already defined in a.obj; second definition ignored\n"));
    CB_CHECK(f.has("a.exe"));
    CB_CHECK_EQ(f.run({"/Zl", "a.obj", "a.obj", "/link", "/entry:start", "/subsystem:console"}), std::string("a.obj : warning LNK4042: object specified more than once; extras ignored\n"));
    f.write("c.c", "int nowhere(void);\nint start(void) { return nowhere(); }\n");
    CB_CHECK_EQ(f.run({"/Zl", "c.c", "/link", "/entry:start", "/subsystem:console"}, 2), std::string("c.c\nc.obj : error LNK2001: unresolved external symbol \"_nowhere\"\nc.exe : error LNK1120: 1 unresolved externals\n"));
    const std::string both = f.run({"/Zl", "/AS", "a.c", "b.c"}, 2, Bits::Sixteen);
    CB_CHECK(both.find("b.obj : error L2025: _twice : symbol defined more than once\n") != std::string::npos);
});

// (the numbers LINK 2.50 of Visual C++ 2.0 writes)
CB_TEST("front_link.the_versions_in_a_program", [] {
    const Folder f("versions");
    f.write("a.c", "int start(void) { return 0; }\n");
    f.run({"/Zl", "a.c", "/link", "/entry:start", "/subsystem:console"});
    const std::string program = f.read("a.exe");
    const std::size_t at = number(program, 0x3C) + 0x18;
    CB_CHECK_EQ(program.substr(at + 2, 2), std::string("\2\62", 2));
    CB_CHECK_EQ(program.substr(at + 0x28, 4), std::string("\1\0\0\0", 4));
    CB_CHECK_EQ(program.substr(at + 0x30, 4), std::string("\3\0\12\0", 4));
});

CB_TEST("front_link.numbers_are_asked_for", [] {
    const Folder f("numbers");
    f.write("a.c", "extern double x; double y; void f(void) { y = x; }\n");
    f.write("b.c", "double *f(double *p) { return p + 1; }\n");
    f.run({"/c", "a.c", "b.c"});
    CB_CHECK(f.read("a.obj").find("__fltused") != std::string::npos);
    CB_CHECK(f.read("b.obj").find("__fltused") == std::string::npos);
});

// (measured with LINK 5.60: the numbers follow its table of names, not the order in which they are given)
CB_TEST("front_link.exports_of_16_bits_are_numbered_as_by_LINK", [] {
    const Folder f("numbers16");
    f.write("a.c", "#define F(n) int __far __pascal __export n(void) { return 1; }\nF(Zeta) F(Alpha) F(Mid) F(Beta) F(Gamma) F(Aaa) F(Third) F(Other)\n");
    f.write("a.def", "LIBRARY T\nEXETYPE WINDOWS\nCODE MOVEABLE DISCARDABLE\nSEGMENTS\n A_TEXT PRELOAD\n NOSUCH FIXED\nEXPORTS\n THIRD\n OTHER @2\n NN=BETA @9\n");
    f.run({"/Zl", "/GD", "/ALw", "/Gs", "a.c", "a.def"}, 0, Bits::Sixteen);
    const std::string all = f.read("a.dll"), ne = all.substr(number(all, 0x3C) & 0xFFFF);
    const auto word = [&](std::size_t at) { return number(ne, at) & 0xFFFF; };
    const auto names = [&](const std::string& from) {
        std::string out;
        for (std::size_t at = 0; at < from.size() && from[at] != 0; at += static_cast<unsigned char>(from[at]) + 3u) {
            const std::size_t length = static_cast<unsigned char>(from[at]);
            out += from.substr(at + 1, length) + "@" + std::to_string(number(from, at + 1 + length) & 0xFFFF) + " ";
        }
        return out;
    };
    CB_CHECK_EQ(names(ne.substr(word(0x26))), "T@0 ZETA@1 BETA@3 ALPHA@4 GAMMA@5 AAA@6 MID@7 THIRD@8 ");
    CB_CHECK_EQ(names(all.substr(number(ne, 0x2C))).substr(0, 8), "a.exe@0 ");
    CB_CHECK_EQ(word(2), 0x3C05u);
    CB_CHECK_EQ(word(word(0x22) + 4) & 0x1050u, 0x1050u);     // (what the list does not say of a segment is as CODE says)
});

// A library for Windows 3.1, as LINK 5.60 makes it of the same definition file.
CB_TEST("front_link.a_library_of_16_bits", [] {
    const Folder f("library16");
    f.write("a.c", "int kept = 5;\nextern int __far __pascal Tick(int);\nint __far __pascal __export Other(int a) { return a + kept; }\nint __far __cdecl __export Third(void) { return Tick(3); }\n");
    f.write("a.def", "LIBRARY Lib16\nDESCRIPTION 'a test'\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE DISCARDABLE\nDATA PRELOAD MOVEABLE SINGLE\nHEAPSIZE 1024\nIMPORTS\n TICK=KERNEL.13\nEXPORTS\n OTHER @4\n _Third @2 RESIDENTNAME ; a comment\n");
    // (Microsoft's libraries are not there: that is a warning, and nothing here needs them)
    const std::string said = f.run({"/Zl", "/GD", "/ALw", "/Gs", "a.c", "a.def", "/link", "/NOSUCH"}, 0, Bits::Sixteen);
    CB_CHECK(said.starts_with("a.c\nLINK : warning L4017: /NOSUCH : unrecognized option name; option ignored\n"));
    const std::string all = f.read("a.dll"), ne = all.substr(number(all, 0x3C) & 0xFFFF);
    const auto word = [&](std::size_t at) { return number(ne, at) & 0xFFFF; };
    CB_CHECK_EQ(ne.substr(0, 2), "NE");
    CB_CHECK_EQ(word(0x0C), 0x8009u);        // a library with one data segment, for protected mode
    CB_CHECK_EQ(word(0x10), 1024u);
    CB_CHECK_EQ(word(0x32), 9u);             // sectors of 512 bytes
    CB_CHECK_EQ(word(0x3E), 0x30Au);
    const std::size_t segments = word(0x22);
    CB_CHECK_EQ(word(0x1C), 2u);
    CB_CHECK_EQ(word(segments + 4) & 0xF0F0u, 0x1050u);          // code: preload, moveable, discardable
    CB_CHECK_EQ(word(segments + 12) & 0xF0F1u, 0x71u);           // data: preload, moveable, shared
    const std::string resident = ne.substr(word(0x26), word(0x28) - word(0x26));
    CB_CHECK(resident.find(std::string("\5LIB16\0\0\6_THIRD\2\0", 16)) != std::string::npos);
    CB_CHECK(all.find(std::string("\6a test\0\0", 9)) != std::string::npos && all.find(std::string("\5OTHER\4\0", 8)) != std::string::npos);
    CB_CHECK(f.run({"/Zl", "/GD", "a.c", "/link", "/DOS"}, 2, Bits::Sixteen).find("L1001: DOS : option name ambiguous") != std::string::npos);
    CB_CHECK(f.run({"/Zl", "/GD", "a.c", "/link", "/HIGH"}, 2, Bits::Sixteen).find("L1002") != std::string::npos);
});
