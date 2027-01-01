// Programs and libraries made by one command, from the source to the linked file (build/own_compiler.hpp).
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "build/front/link_command.hpp"
#include "build/own_compiler.hpp"
#include "build/rc/compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace rc = cb::build::rc;
using cb::build::tools::Bits;
using cb::build::tools::compile_c;
using cb::build::tools::link_c;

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

// What LINK says of a library's exports.
std::string made_with(const std::string& stem) { return "   Creating library " + stem + ".lib and object " + stem + ".exp ...\n"; }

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

// The names and kinds of all of them, in their order.
std::string sections_of(const std::string& program) {
    const std::size_t header = number(program, 0x3C);
    const std::size_t sections = header + 24 + number(program, header + 20, 2);
    std::string out;
    for (std::size_t i = 0; i < number(program, header + 6, 2); ++i) {
        const std::string name = program.substr(sections + 40 * i, 8);
        out += std::format("{}{} {:X}", out.empty() ? "" : ", ", name.c_str(), number(program, sections + 40 * i + 36));
    }
    return out;
}

}  // namespace

CB_TEST("front_link.a_library_and_a_program_that_uses_it", [] {
    const Folder f("library");
    f.write("a.c", "__declspec(dllexport) int __stdcall twice(int a) { return a * 2; }\n__declspec(dllexport) int counter = 7;\n"
                   "int plain(int a) { return a + counter; }\nint __stdcall start(void *h, int why, void *r) { return 1; }\n");
    f.write("a.def", "LIBRARY a ; its name\nEXPORTS\n plain @5\n");
    CB_CHECK_EQ(f.run({"/LD", "/Zl", "a.c", "a.def", "/link", "/entry:start"}), std::string("a.c\n") + made_with("a"));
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
        CB_CHECK_EQ(f.run(all), std::string("a.c\n") + made_with("a"));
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
    // (the map names nothing that is not in the program)
    kept({"/MAP:a.map"});
    CB_CHECK(f.read("a.map").find("_by_data") != std::string::npos && f.read("a.map").find("_leaf") == std::string::npos && f.read("a.map").find("_root") == std::string::npos);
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

// (measured with LINK 2.50: what a section says of reading, writing and running takes the place of its own; CODE and DATA change nothing)
CB_TEST("front_link.sections_have_the_attributes_they_are_given", [] {
    const Folder f("sections");
    f.write("a.c", "#pragma data_seg(\".shared\")\nint counter = 5;\n#pragma data_seg()\nint other = 6;\nint __stdcall start(void *h, int r, void *p) { return counter + other; }\n");
    const auto kinds = [&](const std::string& definitions, std::vector<std::string> more = {}) {
        f.write("a.def", "LIBRARY a\n" + definitions);
        std::vector<std::string> all = {"/LD", "/Zl", "a.c", "a.def", "/link", "/entry:start"};
        all.insert(all.end(), more.begin(), more.end());
        CB_CHECK_EQ(f.run(all), std::string("a.c\n   Creating library a.lib and object a.exp ...\n"));
        const std::string library = f.read("a.dll");
        return std::vector<std::uint32_t>{kind_of_section(library, ".text"), kind_of_section(library, ".data"), kind_of_section(library, ".shared")};
    };
    CB_CHECK(kinds("CODE EXECUTE\nDATA SHARED\nSECTIONS\n .shared READ WRITE SHARED\n .data READ WRITE\n") == std::vector<std::uint32_t>{0x60000020, 0xC0000040, 0xD0000040});
    CB_CHECK(kinds("SECTIONS .shared SHARED\n") == std::vector<std::uint32_t>{0x60000020, 0xC0000040, 0xD0000040});
    CB_CHECK(kinds("SEGMENTS\n .shared CLASS 'x' READ\n .text READ WRITE EXECUTE\n") == std::vector<std::uint32_t>{0xE0000020, 0xC0000040, 0x40000040});
    CB_CHECK(kinds("", {"/section:.shared,RWS"}) == std::vector<std::uint32_t>{0x60000020, 0xC0000040, 0xD0000040});
    f.write("b.def", "LIBRARY b\nSECTIONS\n .shared FOO\n");
    CB_CHECK(f.run({"/LD", "/Zl", "a.c", "b.def", "/link", "/entry:start"}, 2).find("LNK1118: syntax error in \"SECTIONS\" statement") != std::string::npos);
    CB_CHECK(f.run({"/LD", "/Zl", "a.c", "nix.lib", "/link", "/entry:start"}, 2).find("LINK : error LNK1104: cannot open file \"nix.lib\"") != std::string::npos);
});

// (measured with LINK 2.50: the numbers go on after the highest one given, in the order of the names; what has a number is asked for by it)
CB_TEST("front_link.exports_have_the_numbers_of_LINK", [] {
    const Folder f("exports32");
    f.write("a.c", "__declspec(dllexport) int zz(void) { return 1; }\nint a(void) { return 1; }\nint b(void) { return 2; }\nint c(void) { return 3; }\nint d(void) { return 4; }\nint __stdcall start(void *h, int r, void *p) { return 1; }\n");
    f.write("a.def", "LIBRARY a\nEXPORTS\n d\n b @1 NONAME\n a @2\n");
    CB_CHECK_EQ(f.run({"/LD", "/Zl", "a.c", "a.def", "/link", "/entry:start"}), std::string("a.c\n") + made_with("a"));
    const std::string library = f.read("a.dll");
    const auto raw = [&](std::uint32_t address) {
        const std::size_t pe = number(library, 0x3C);
        for (std::size_t s = pe + 24 + (number(library, pe + 20) & 0xFFFF);; s += 40)
            if (address >= number(library, s + 12) && address < number(library, s + 12) + number(library, s + 16)) return address - number(library, s + 12) + number(library, s + 20);
    };
    const std::size_t table = raw(number(library, number(library, 0x3C) + 24 + 96));
    CB_CHECK_EQ(number(library, table + 16), 1u);
    CB_CHECK_EQ(number(library, table + 20), 4u);
    std::string said;
    for (std::uint32_t i = 0; i < number(library, table + 24); ++i) {
        const std::size_t name = raw(number(library, raw(number(library, table + 32)) + 4 * i));
        said += library.substr(name, library.find('\0', name) - name) + "@" + std::to_string(1 + (number(library, raw(number(library, table + 36)) + 2 * i) & 0xFFFF)) + " ";
    }
    CB_CHECK_EQ(said, std::string("a@2 d@3 zz@4 "));

    f.write("u.c", "int a(void); int b(void); int d(void); int start(void) { return a() + b() + d(); }\n");
    CB_CHECK_EQ(f.run({"/Zl", "/Gy", "u.c", "a.lib", "/link", "/entry:start", "/subsystem:console"}), std::string("u.c\n"));
    const std::string program = f.read("u.exe");
    CB_CHECK(program.find(std::string("\1\0\0\x80", 4)) != std::string::npos && program.find(std::string("\2\0\0\x80", 4)) != std::string::npos);
    CB_CHECK(program.find(std::string("\0d\0", 3)) != std::string::npos);

    // (what only code that was left out asks for is not taken from the DLL)
    f.write("w.c", "int a(void); int zz(void); int never(void) { return zz(); }\nint start(void) { return a(); }\n");
    f.run({"/Zl", "/Gy", "w.c", "a.lib", "/link", "/entry:start", "/subsystem:console"});
    CB_CHECK(f.read("w.exe").find("zz") == std::string::npos);
    f.run({"/Zl", "/Gy", "w.c", "a.lib", "/link", "/entry:start", "/subsystem:console", "/opt:noref"});
    CB_CHECK(f.read("w.exe").find("zz") != std::string::npos);
    f.run({"/Zl", "/Gy", "w.c", "a.lib", "/link", "/entry:start", "/subsystem:console", "/incremental:yes"});
    CB_CHECK(f.read("w.exe").find("zz") != std::string::npos);
});

// (measured with Visual C++ 1.52c)
CB_TEST("front_link.pascal_variables_have_pascal_names", [] {
    const Folder f("pascal");
    f.write("a.c", "extern int _pascal One; int plain; int _cdecl withc; int * _pascal ptr; int (_pascal *fp)(int); int _pascal far Two = 3; int _pascal arr[3];\nint f(void) { return One + plain + withc + *ptr + fp(1) + Two + arr[1]; }\n");
    const auto has = [&](const std::string& name) { return f.read("a.obj").find(static_cast<char>(name.size()) + name) != std::string::npos; };
    f.run({"/c", "a.c"}, 0, Bits::Sixteen);
    for (const char* n : {"ONE", "_plain", "_withc", "PTR", "_fp", "TWO", "ARR", "_f"}) CB_CHECK(has(n));
    f.run({"/c", "/Gc", "a.c"}, 0, Bits::Sixteen);
    for (const char* n : {"ONE", "PLAIN", "_withc", "PTR", "FP", "TWO", "ARR", "F"}) CB_CHECK(has(n));
    f.write("b.c", "extern int _pascal One; extern int One;\n");
    CB_CHECK(f.run({"/c", "b.c"}, 2, Bits::Sixteen).find("C2373: 'One' : redefinition; different type modifiers") != std::string::npos);
});

// (measured with Visual C++ 1.52c: only a name of extern "C" shows it, the others are decorated as without the word)
CB_TEST("front_link.pascal_variables_in_cplusplus", [] {
    const Folder f("pascal-cpp");
    f.write("a.cpp", "int _pascal x = 1; extern \"C\" int _pascal z = 3; extern \"C\" { extern int _pascal w; } struct S { static int _pascal m; }; int _pascal S::m = 3;\nint use() { extern int _pascal loc; return x + z + w + loc + S::m; }\n");
    const auto has = [&](const std::string& name) { return f.read("a.obj").find(static_cast<char>(name.size()) + name) != std::string::npos; };
    f.run({"/c", "a.cpp"}, 0, Bits::Sixteen);
    for (const char* n : {"?x@@3HA", "Z", "W", "?loc@@3HA", "?m@S@@2HA"}) CB_CHECK(has(n));
    for (const char* text : {"extern int _pascal a; int a;\n", "extern int a; int _pascal a;\n", "extern \"C\" { extern int _pascal a; int a; }\n", "struct S { static int a; }; int _pascal S::a = 1;\n"}) {
        f.write("b.cpp", text);
        CB_CHECK(f.run({"/c", "b.cpp"}, 2, Bits::Sixteen).find("C2373: 'a' : redefinition; different type modifiers") != std::string::npos);
    }
    f.write("c.cpp", "extern int _pascal a; int a; extern \"C\" int b = 1;\n");
    f.run({"/c", "/Gc", "c.cpp"}, 0, Bits::Sixteen);
    CB_CHECK(f.read("c.obj").find("\001B") != std::string::npos);
});

CB_TEST("front_link.an_inline_function_may_be_in_every_object", [] {
    const Folder f("inline");
    f.write("a.c", "int _acrtused; _inline int common(int a) { return a + 0x1234; }\nint other(int (*)(int));\nint start(void) { return common(1) + other(common); }\n");
    f.write("b.c", "_inline int common(int a) { return a + 0x1234; }\nint other(int (*f)(int)) { return f(1) + common(2) + (f == common); }\n");
    for (const char* how : {"/Od", "/Ox", "/Gy"}) CB_CHECK_EQ(f.run({"/Zl", how, "a.c", "b.c", "/link", "/entry:start", "/subsystem:console"}), std::string("a.c\nb.c\n"));
    f.write("c.def", "LIBRARY c\nEXETYPE WINDOWS\n");
    for (const char* how : {"/Od", "/Ox"}) {
        f.run({"/c", "/Zl", "/Gs", how, "a.c", "b.c"}, 0, Bits::Sixteen);
        CB_CHECK_EQ(link_c(Bits::Sixteen, {"a+b,c.dll,nul,,c;"}, f.path).out, std::string());
    }
});

CB_TEST("front_link.link_is_called_without_cl", [] {
    const Folder f("line");
    const auto linked = [&](Bits bits, const std::vector<std::string>& arguments, int expected = 0) {
        const auto run = link_c(bits, arguments, f.path);
        CB_CHECK_EQ(run.exit_code, expected);
        return run.out;
    };
    f.write("a.c", "int BAR(void);\nint start(void) { return BAR(); }\n");
    f.write("b.c", "int BAR(void) { return 2; }\n");
    f.run({"/c", "/Zl", "a.c", "b.c"});
    f.write("a.rsp", "a.obj b.obj\r\n/entry:start /subsystem:console\r\n/out:\"c.exe\"\r\n");
    CB_CHECK_EQ(linked(Bits::ThirtyTwo, {"/nologo", "@a.rsp"}), std::string());
    CB_CHECK(f.has("c.exe"));

    // (LINK 5.60 takes no notice of case unless it is told to, as cl tells it)
    f.write("d.c", "int far pascal __export WndProc(int a) { return a; }\nint bar(void);\nint _acrtused;\nint main(void) { return bar(); }\n");
    f.write("d.def", "LIBRARY d\nEXETYPE WINDOWS\nEXPORTS WndProc @1\n\x1A");
    f.run({"/c", "/Zl", "/Gs", "d.c", "b.c"}, 0, Bits::Sixteen);
    CB_CHECK_EQ(linked(Bits::Sixteen, {"/NOLOGO", "d", "+b,p.dll,nul,,d;", "what comes now is not read"}), std::string());
    CB_CHECK(f.has("p.dll"));
    const std::string first = f.read("p.dll");
    f.write("d.rsp", "d+\r\nb /NOE\r\np.dll\r\n\r\n\r\nd.def;\r\nmore\r\n");
    CB_CHECK_EQ(linked(Bits::Sixteen, {"@d.rsp"}), std::string());
    CB_CHECK_EQ(f.read("p.dll"), first);
    const std::string said = linked(Bits::Sixteen, {"/NOI", "d+b,r.dll,,,d;"}, 2);
    CB_CHECK(said.find("LINK : error L2022: WndProc : export undefined\n") != std::string::npos && said.find(" : error L2029: '_bar' : unresolved external\n") != std::string::npos);
    CB_CHECK(linked(Bits::Sixteen, {"d+b,s.exe;"}, 2).find("LINK : fatal error L4038: program has no starting address\n") != std::string::npos);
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
// (`kept`: LINK, too, refuses the module without any data, L2002: its functions load the number of the data segment)
CB_TEST("front_link.exports_of_16_bits_are_numbered_as_by_LINK", [] {
    const Folder f("numbers16");
    f.write("a.c", "#define F(n) int __far __pascal __export n(void) { return 1; }\nint kept = 5;\nF(Zeta) F(Alpha) F(Mid) F(Beta) F(Gamma) F(Aaa) F(Third) F(Other)\n");
    f.write("a.def", "LIBRARY T\nEXETYPE WINDOWS\nCODE MOVEABLE DISCARDABLE\nSEGMENTS\n A_TEXT PRELOAD\n NOSUCH FIXED\nEXPORTS\n THIRD\n OTHER @2\n NN=BETA @9\n");
    f.run({"/c", "/Zl", "/GD", "/ALw", "/Gs", "a.c"}, 0, Bits::Sixteen);
    CB_CHECK_EQ(link_c(Bits::Sixteen, {"/NOI", "a,a.dll,nul,,a;"}, f.path).out, std::string());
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
// Texts in a segment of the class of the code: it stands among the code and is not the library's own data. Another module only says where they are.
CB_TEST("front_link.data_in_a_segment_of_a_class_of_its_own", [] {
    const Folder f("data-class");
    f.write("a.c", "#pragma data_seg(\"TEXTS\", \"MCODE\")\n#pragma data_seg()\n"
                   "char __based(__segname(\"TEXTS\")) one[] = \"first\"; char __based(__segname(\"TEXTS\")) two[] = \"second\";\nint near_one = 0x1234;\n"
                   "char __far * __far __pascal __export where(void) { return two; }\n");
    f.write("b.c", "extern char __based(__segname(\"TEXTS\")) two[];\nchar __far *at = two;\nint __far __pascal __export letter(void) { return two[1]; }\n");
    f.write("c.c", "int __far __pascal __export last(void) { return 5; }\n");
    f.write("a.def", "LIBRARY a\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE\nDATA PRELOAD SINGLE\nEXPORTS\n WHERE @1\n LETTER @2\n LAST @3\n");
    f.run({"/c", "/Zl", "/GD", "/AM", "/Gs", "/NC", "MCODE", "a.c", "b.c", "c.c"}, 0, Bits::Sixteen);
    CB_CHECK_EQ(link_c(Bits::Sixteen, {"/NOI", "/NOD", "/NOPACKC", "a+b+c,a.dll,a.map,,a;"}, f.path).out, std::string());
    const std::string program = f.read("a.dll"), map = f.read("a.map");
    CB_CHECK(map.find("TEXTS") != std::string::npos);
    const std::size_t header = number(program, 0x3C), count = number(program, header + 0x1C, 2), own = number(program, header + 0x0E, 2);
    const std::size_t table = header + number(program, header + 0x22, 2), shift = number(program, header + 0x32, 2);
    const auto entry = [&](std::size_t segment, std::size_t at) { return number(program, table + 8 * (segment - 1) + at, 2); };
    const auto bytes = [&](std::size_t segment) { return program.substr(std::size_t{entry(segment, 0)} << shift, entry(segment, 2)); };
    std::size_t texts = 0;
    for (std::size_t s = 1; s <= count; ++s)
        if (bytes(s).find(std::string("first\0second", 12)) != std::string::npos) texts = s;
    CB_CHECK_EQ(texts, 2u);                     // (behind the code of its module, before that of the next)
    CB_CHECK_EQ(bytes(own), std::string("\x34\x12\x06\0\xFF\xFF", 6));     // (the pointer's offset, and its segment for the loader)
    CB_CHECK_EQ(entry(texts, 4) & 1u, 0u);      // (code, as its class says)
    CB_CHECK_EQ(count, 5u);
    CB_CHECK_EQ(own, 5u);
    // Three far addresses lead to it: in both functions, and in the pointer among the data. (Places that want the same are one chain.)
    int found = 0;
    for (std::size_t s = 1; s <= count; ++s) {
        if ((entry(s, 4) & 0x100) == 0) continue;
        const std::size_t behind = (std::size_t{entry(s, 0)} << shift) + entry(s, 2);
        for (std::size_t i = 0; i < number(program, behind, 2); ++i) {
            const std::size_t r = behind + 2 + 8 * i;
            if ((number(program, r + 1, 1) & 3) != 0 || number(program, r + 4, 1) != texts) continue;
            for (std::size_t at = number(program, r + 2, 2); at != 0xFFFF && found < 9; at = number(bytes(s), at, 2)) ++found;
        }
    }
    CB_CHECK_EQ(found, 3);
});

CB_TEST("front_link.a_library_of_16_bits", [] {
    const Folder f("library16");
    f.write("a.c", "int kept = 5;\nextern int __far __pascal Tick(int);\nint __far __pascal __export Other(int a) { return a + kept; }\nint __far __cdecl __export Third(void) { return Tick(3); }\n");
    f.write("a.def", "LIBRARY Lib16\nDESCRIPTION 'a test'\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE DISCARDABLE\nDATA PRELOAD MOVEABLE SINGLE\nHEAPSIZE 1024\nIMPORTS\n TICK=KERNEL.13\nEXPORTS\n OTHER @4\n _Third @2 RESIDENTNAME ; a comment\n");
    f.run({"/c", "/Zl", "/GD", "/ALw", "/Gs", "a.c"}, 0, Bits::Sixteen);
    const std::string said = link_c(Bits::Sixteen, {"/NOI", "/NOSUCH", "a,a.dll,nul,,a;"}, f.path).out;
    CB_CHECK_EQ(said, std::string("LINK : warning L4017: /NOSUCH : unrecognized option name; option ignored\n"));
    // (cl gives Microsoft's libraries, which are not there)
    CB_CHECK(f.run({"/GD", "/ALw", "/Gs", "a.c", "a.def"}, 2, Bits::Sixteen).find("LINK : fatal error L4051: ") != std::string::npos);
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

// (measured with Visual C++ 2.0 and 4.0: C knows _alloca without a declaration, with /Za too, C++ does not)
CB_TEST("front_link._alloca_is_done_in_the_function", [] {
    const Folder f("alloca");
    for (const char* declared : {"", "void *_alloca(unsigned);", "extern void *__cdecl _alloca(unsigned);"}) {
        f.write("a.c", std::string(declared) + "int u(char *, int);\nint f(int n) { char *p; if (p = _alloca(n)) return u(p, n); return 0; }\n");
        for (const char* how : {"/Od", "/O1", "/O2", "/Ox"}) {
            CB_CHECK(f.run({"/c", "/W3", how, "a.c"}).find("C4013") == std::string::npos);
            CB_CHECK(f.read("a.obj").find("__alloca_probe") != std::string::npos);
        }
    }
});

// (measured with Visual C++ 2.0, C and C++ the same: the texts that stay; what is left out has no room for its variables either)
// (its room would be taken again with each turn of the caller's loop, and given back at the caller's end only)
CB_TEST("front_link.a_function_with__alloca_is_not_put_into_its_caller", [] {
    const Folder f("alloca-expanded");
    const std::string caller = "int many(int n) { int i, sum = 0; for (i = 0; i < n; ++i) sum += work(i); return sum; }\n";
    f.write("a.c", "void *_alloca(unsigned);\nstatic int __inline work(int n) { char *p = _alloca(n + 1); p[n] = 3; return p[n]; }\n" + caller);
    f.write("b.c", "static int __inline work(int n) { return n * 3 + 1; }\n" + caller);
    for (const char* const expands : {"/Ob1", "/Ob2"}) {
        f.run({"/c", "/O2", expands, "a.c", "b.c"});
        CB_CHECK(f.read("a.obj").find("_work") != std::string::npos);
        CB_CHECK(f.read("b.obj").find("_work") == std::string::npos);
    }
});

// (measured with LINK 2.0, which also says the functions' declarations)
CB_TEST("front_link.an_export_that_fits_two_functions", [] {
    const Folder f("export-two");
    f.write("a.cpp", "int f(int a) { return a; }\nint f(char *a) { return *a; }\nint g(int a) { return a; }\nextern \"C\" int k(int a) { return a + 1; }\nint k(char *p) { return *p; }\n");
    CB_CHECK_EQ(compile_c(Bits::ThirtyTwo, {"/c", "/nologo", "/Zl", "a.cpp"}, f.path).exit_code, 0);
    const auto link = [&](const std::string& what) { return link_c(Bits::ThirtyTwo, {"/nologo", "/dll", "/noentry", "/out:a.dll", what, "a.obj"}, f.path); };
    const std::string fits = " : warning LNK4022: cannot find unique match for symbol \"f\"\n : warning LNK4002: ?f@@YAHH@Z defined in a.obj\n : warning LNK4002: ?f@@YAHPAD@Z defined in a.obj\n"
                             "LINK : error LNK1152: cannot resolve one or more undecorated symbols\nLINK : error LNK1141: failure during build of exports file\n";
    for (const char* const what : {"/export:f", "/export:x=f"}) {
        const auto run = link(what);
        CB_CHECK_EQ(run.out, fits);
        CB_CHECK_EQ(run.exit_code, 38);
        CB_CHECK(!f.has("a.dll"));
    }
    for (const char* const what : {"/export:g", "/export:k", "/export:x=k"}) CB_CHECK_EQ(link(what).exit_code, 0);
});

// (measured with LINK 2.0)
CB_TEST("front_link.a_program_without_a_beginning", [] {
    const Folder f("no-entry");
    f.write("a.c", "int k;\n");
    CB_CHECK_EQ(compile_c(Bits::ThirtyTwo, {"/c", "/nologo", "/Zl", "a.c"}, f.path).exit_code, 0);
    const auto run = link_c(Bits::ThirtyTwo, {"/nologo", "a.obj"}, f.path);
    CB_CHECK_EQ(run.out, std::string("LINK : error LNK1561: entry point must be defined\n"));
    CB_CHECK_EQ(run.exit_code, 94);
    CB_CHECK(link_c(Bits::ThirtyTwo, {"/nologo", "/subsystem:console", "a.obj"}, f.path).out.find("LNK2001: unresolved external symbol \"_mainCRTStartup\"") != std::string::npos);
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/dll", "/noentry", "a.obj"}, f.path).exit_code, 0);
});

CB_TEST("front_link.what_the_linker_of_16_bits_does_not_do_is_said", [] {
    const Folder f("not-done-16");
    f.write("a.c", "int main(void) { return 0; }\n");
    CB_CHECK_EQ(compile_c(Bits::Sixteen, {"/c", "/nologo", "a.c"}, f.path).exit_code, 0);
    const auto said = [&](const std::string& options) { return link_c(Bits::Sixteen, {"/NOLOGO", options, "/NOD", "a,a.exe,nul,;"}, f.path).out; };
    CB_CHECK(said("/LINE").find("LINK : warning: /LINE : not done by this linker: the map has no line numbers\n") != std::string::npos);
    CB_CHECK(said("/CO").find("not done") == std::string::npos);
    CB_CHECK(said("/BATCH").find("not done") == std::string::npos);
    CB_CHECK(said("/NOGROUP").find("LINK : fatal error L1002: /NOGROUP : not done by this linker") != std::string::npos);
    // (a .res is an object file to it)
    CB_CHECK(compile_c(Bits::Sixteen, {"/nologo", "a.c", "none.res"}, f.path).out.find("LINK : fatal error L1093: none.res : object file not found") != std::string::npos);
});

// LINK 5.60 minds a program without a start only when it is for Windows.
CB_TEST("front_link.a_program_of_16_bits_without_a_start", [] {
    const Folder f("no-start-16");
    f.write("a.c", "int start(void) { return 1; }\n");
    f.write("b.c", "int nothere(void);\nint start(void) { return nothere(); }\n");
    f.write("w.def", "NAME W\nEXETYPE WINDOWS\nSTACKSIZE 4096\n");
    f.run({"/c", "/nologo", "/Zl", "/Gs", "a.c", "b.c"}, 0, Bits::Sixteen);
    const auto linked = [&](const std::string& option, const std::string& files, int exit_code) {
        const auto run = link_c(Bits::Sixteen, {"/NOLOGO", "/NOD", option, files}, f.path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        return run.out;
    };
    const std::string no_stack = "LINK : warning L4021: no stack segment\n", no_start = "LINK : warning L4038: program has no starting address\n";
    CB_CHECK_EQ(linked("/BATCH", "a,a.exe,nul,;", 0), no_stack + no_start);
    CB_CHECK(f.has("a.exe"));
    CB_CHECK_EQ(linked("/STACK:100", "a,a.exe,nul,;", 0), no_start);
    CB_CHECK_EQ(linked("/TINY", "a,a.com,nul,;", 0), "LINK : warning L4055: start address not equal to 0x100 for /TINY\n");
    CB_CHECK_EQ(linked("/BATCH", "a,w.exe,nul,,w.def;", 2), "LINK : fatal error L4038: program has no starting address\n");
    CB_CHECK(!f.has("w.exe"));
    CB_CHECK(linked("/BATCH", "b,b.exe,nul,;", 2).ends_with("unresolved external\n" + no_start + "\nThere was 1 error detected\n"));
});

// As LINK 5.60 has it: what only a function that is left out calls stays, and /NOPACKFUNCTIONS leaves out nothing.
CB_TEST("front_link.functions_of_16_bits_nobody_calls", [] {
    const Folder f("not-called-16");
    f.write("a.c", "int _acrtused;\nint leaf(void) { return 0x1234; }\nint dead(void) { return leaf() + 0x5678; }\nint main(void) { return 0; }\n");
    f.write("s.asm", ".model small\n.stack 100h\n.code\nextrn _main:near\nstart: call _main\nmov ah, 4Ch\nint 21h\nend start\n");
    f.run({"/c", "/nologo", "/Zl", "/Gsy", "/Ox", "/Ob0", "a.c", "s.asm"}, 0, Bits::Sixteen);
    const auto has = [&](const std::string& option, std::string_view number) {
        CB_CHECK_EQ(link_c(Bits::Sixteen, {"/NOLOGO", option, "/NOD", "a+s,a.exe,nul,;"}, f.path).exit_code, 0);
        return f.read("a.exe").find(number) != std::string::npos;
    };
    for (const char* const option : {"/BATCH", "/PACKF"}) CB_CHECK(has(option, "\x34\x12") && !has(option, "\x78\x56"));
    CB_CHECK(has("/NOPACKF", "\x34\x12") && has("/NOPACKF", "\x78\x56"));
});

// (measured with 1.52c: it makes far what it stands directly before)
CB_TEST("front_link._export_is_far_in_16_bits", [] {
    const Folder f("export-16");
    const auto returns_far = [&](const std::string& source) {
        f.write("a.c", source + "\n");
        f.run({"/c", "/Zl", "/Od", "/f-", "a.c"}, 0, Bits::Sixteen);
        const std::string object = f.read("a.obj");
        return object.find("\xC9\xCB") != std::string::npos || object.find("\x5D\xCB") != std::string::npos;
    };
    CB_CHECK(returns_far("int _export f(int a) { return a; }"));
    CB_CHECK(returns_far("char * _export f(char *a) { return a; }"));
    CB_CHECK(returns_far("int _export _pascal f(void) { return 1; }\nint _export g(int a) { return a; }"));
    CB_CHECK(!returns_far("char _export *f(char *a) { return a; }"));
    CB_CHECK(!returns_far("int f(int a) { return a; }"));
    f.write("b.c", "int _near _export f(int a) { return a; }\n");
    CB_CHECK(f.run({"/c", "b.c"}, 2, Bits::Sixteen).find("C2217") != std::string::npos);
    // (what is said once must be said each time)
    for (const char* const word : {"_export", "_far", "_pascal"})
        for (const bool is_first : {true, false}) {
            f.write("c.c", std::string("int ") + (is_first ? word : "") + " f(int a);\nint " + (is_first ? "" : word) + " f(int a) { return a; }\n");
            CB_CHECK(f.run({"/c", "c.c"}, 2, Bits::Sixteen).find("c.c(2) : error C2373: 'f' : redefinition; different type modifiers") != std::string::npos);
        }
    f.write("e.c", "int __stdcall f(int a);\nint f(int a) { return a; }\n");
    CB_CHECK(f.run({"/c", "e.c"}, 2).find("C2373") != std::string::npos);
    f.write("d.c", "int _far f(int a);\nint _export f(int a) { return a; }\nint g(int a);\nint _cdecl g(int a) { return f(a); }\n");
    f.run({"/c", "d.c"}, 0, Bits::Sixteen);
});

CB_TEST("front_link.what_nothing_comes_to_is_left_out", [] {
    const Folder f("never");
    const auto made = [&](std::string body, const char* how, const std::string& name, Bits bits) {
        for (std::size_t at = 0; (at = body.find('#', at)) != std::string::npos;) body.replace(at, 2, "\"seen" + body.substr(at + 1, 1) + "\"");
        f.write(name.c_str(), std::string(name == "a.cpp" ? "extern \"C\"" : "extern") + " int N(char *);\nint v;\nint k(void) { " + body + " return 0; }\n");
        f.run({"/c", how, name}, 0, bits);
        const std::string object = f.read("a.obj");
        std::string out;
        for (const char* text : {"seenA", "seenB", "seenC"})
            if (object.find(text) != std::string::npos) out += text[4];
        return out;
    };
    const std::vector<std::pair<std::string, std::string>> measured = {
        {"while (0) { N(#A); }", ""},
        {"for (; 0; ) { N(#A); }", ""},
        {"for (N(#A); 0; N(#B)) { N(#C); }", "A"},
        {"do { N(#A); } while (0);", "A"},
        {"if (0 && N(#A)) N(#B);", ""},
        {"if (1 || N(#A)) N(#B); else N(#C);", "B"},
        {"if (N(#A) && 0) N(#B);", "A"},
        {"if (v && 0) N(#B);", ""},
        {"if (v || 1) N(#A); else N(#B);", "A"},
        {"return 1; N(#A);", ""},
        {"goto x; N(#A); x: N(#B);", "B"},
        {"switch (2) { case 1: N(#A); break; case 2: N(#B); }", "AB"},
        {"switch (v) { N(#A); case 1: N(#B); break; N(#C); }", "B"},
        {"for (;;) { N(#A); } N(#B);", "A"},
        {"while (1) { if (v) break; } N(#B);", "B"},
        {"if (0) { while (v) N(#A); } else N(#B);", "B"},
        {"if (0) { static char *t = #A; N(t); }", "A"},
        {"if (!\"x\") N(#A);", "A"},
        {"{ const int c = 0; if (c) N(#A); }", ""},
        {"while (v) { continue; N(#A); }", ""},
        {"if (0) { q: N(#A); }", ""},
        {"if (0) { q: N(#A); } if (v) goto q;", "A"},
        {"switch (v) { case 1: if (0) { case 2: N(#A); } }", "A"},
        {"if (0) switch (v) { case 1: N(#A); }", ""},
    };
    for (const auto& [body, stays] : measured) {
        CB_CHECK_EQ(body + made(body, "/O2", "a.c", Bits::ThirtyTwo), body + stays);
        CB_CHECK_EQ(body + made(body, "/O2", "a.cpp", Bits::ThirtyTwo), body + stays);
        made(body, "/Ox", "a.c", Bits::Sixteen);
    }
    CB_CHECK_EQ(made("if (0) N(#A);", "/Od", "a.c", Bits::ThirtyTwo), "A");
    // (1.52c keeps the texts, in the order they are written)
    CB_CHECK_EQ(made("if (0) { N(#A); while (v) N(#B); } N(#C);", "/Ox", "a.c", Bits::Sixteen), "ABC");
    CB_CHECK_EQ(made("return 1; N(#A);", "/Ox", "a.c", Bits::Sixteen), "A");
    CB_CHECK_EQ(made("if (0 && N(#A)) N(#B);", "/Ox", "a.c", Bits::Sixteen), "B");
});

// (as LINK 2.50 makes them of the same sources)
CB_TEST("front_link.sections_are_in_the_order_of_LINK", [] {
    const Folder f("order");
    f.write("a.c", "__declspec(dllexport) int __stdcall twice(int a) { return a * 2; }\n__declspec(dllexport) int __stdcall thrice(int a) { return a * 3; }\n"
                   "int __stdcall start(void *h, int why, void *r) { return 1; }\n");
    f.write("b.c", "#pragma data_seg(\"AA\")\nint aa = 1;\n#pragma data_seg(\"zz\")\nint zz = 2;\n#pragma data_seg()\nint one = 5, big[100];\nconst int k = 7;\n"
                   "#pragma code_seg(\"CODE2\")\nint second(int a) { return a + aa; }\n#pragma code_seg()\nint __stdcall twice(int);\n"
                   "__declspec(dllimport) int __stdcall thrice(int);\nint start(void) { return twice(one) + thrice(k) + second(zz) + big[one]; }\n");
    f.write("c.c", "int start(void) { return 3; }\n");
    f.run({"/LD", "/Zl", "a.c", "/link", "/entry:start"});
    f.run({"/Zl", "b.c", "a.lib", "/link", "/entry:start", "/subsystem:console"});
    f.run({"/Zl", "c.c", "/link", "/entry:start", "/subsystem:console"});
    CB_CHECK_EQ(sections_of(f.read("a.dll")), std::string(".text 60000020, .edata 40000040, .reloc 42000040"));
    CB_CHECK_EQ(sections_of(f.read("c.exe")), std::string(".text 60000020, .reloc 42000040"));
    f.run({"/Zl", "c.c", "/link", "/entry:start", "/subsystem:console", "/fixed"});
    CB_CHECK_EQ(sections_of(f.read("c.exe")), std::string(".text 60000020"));
    const std::string program = f.read("b.exe");
    CB_CHECK_EQ(sections_of(program), std::string("CODE2 60000020, .text 60000020, .bss C0000080, .rdata 40000040, .data C0000040, .idata C0000040, zz C0000040, AA C0000040, .reloc 42000040"));
    // Sizes of data with and without a value, the start of the data; and a jump only for the function that is called by its own name.
    const std::size_t header = number(program, 0x3C) + 24;
    CB_CHECK_EQ(number(program, header + 8), 0xC00u);
    CB_CHECK_EQ(number(program, header + 12), 0x200u);
    CB_CHECK_EQ(number(program, header + 24), 0x3000u);
    std::size_t jumps = 0;
    for (std::size_t at = 0; (at = program.find("\xFF\x25", at)) != std::string::npos; ++at) ++jumps;
    CB_CHECK_EQ(jumps, std::size_t{1});
});

// (LINK 2.50's words and what it ends with, each measured)
CB_TEST("front_link.link_ends_with_the_number_of_its_last_error", [] {
    const Folder f("exit-codes");
    f.write("a.c", "int nowhere(int);\nint start(void) { return nowhere(1); }\n");
    f.write("b.c", "int start(void) { return 0; }\n");
    f.write("c.c", "int start(void) { return 1; }\n");
    f.run({"/c", "/Zl", "a.c", "b.c", "c.c"});
    f.write("text.obj", "garbage\n");
    f.write("short.obj", f.read("b.obj").substr(0, 40));
    f.write("bad.def", "EXPORTS\n start FUNNY\n");
    f.write("odd.def", "RUBBISH\n");
    const auto link = [&](std::vector<std::string> arguments, int exit_code, std::string_view said) {
        arguments.insert(arguments.begin(), {"/nologo", "/entry:start", "/subsystem:console", "/out:t.exe"});
        std::error_code error;
        stdfs::remove(f.path / "t.exe", error);
        const auto run = link_c(Bits::ThirtyTwo, arguments, f.path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        CB_CHECK_EQ(run.out.substr(0, said.empty() ? std::string::npos : said.size()), std::string(said));
        CB_CHECK_EQ(f.has("t.exe"), exit_code == 0);
    };
    link({"b.obj"}, 0, "");
    link({"a.obj"}, 24, "a.obj : error LNK2001: unresolved external symbol \"_nowhere\"\nt.exe : error LNK1120: 1 unresolved externals\n");
    link({"a.obj", "/force"}, 0, "a.obj : error LNK2001: unresolved external symbol \"_nowhere\"\n");
    link({"a.obj", "/force:unresolved"}, 0, "a.obj : error LNK2001");
    link({"a.obj", "/force:multiple"}, 24, "a.obj : error LNK2001");
    link({"b.obj", "c.obj"}, 64, "c.obj : error LNK2005: _start already defined in b.obj\nt.exe : error LNK1169");
    link({"b.obj", "c.obj", "/force"}, 0, "c.obj : warning LNK4006");
    link({"b.obj", "c.obj", "/force:unresolved"}, 64, "c.obj : error LNK2005");
    link({"none.obj"}, 9, "LINK : error LNK1104: cannot open file \"none.obj\"\n");
    link({"b.obj", "none.lib"}, 9, "LINK : error LNK1104: cannot open file \"none.lib\"\n");
    link({"text.obj"}, 34, "text.obj : error LNK1136: invalid or corrupt file\n");
    link({"short.obj"}, 10, "short.obj : error LNK1106: invalid file or disk full: cannot seek to 0x");
    link({"b.obj", "/base:zz"}, 43, "LINK : error LNK1147: invalid number specified with option \"/base:zz\"\n");
    link({"b.obj", "/stack:zz"}, 43, "LINK : error LNK1147");
    link({"b.obj", "/opt:zz"}, 21, "LINK : error LNK1117: syntax error in option \"opt:zz\"\n");
    link({"b.obj", "/force:zz"}, 21, "LINK : error LNK1117");
    link({"b.obj", "/incremental:zz"}, 21, "LINK : error LNK1117");
    link({"b.obj", "/section:"}, 21, "LINK : error LNK1117: syntax error in option \"section:\"\n");
    link({"b.obj", "/section:.data,Q"}, 35, "LINK : error LNK1137: invalid argument specified with /SECTION\n");
    link({"b.obj", "/def:none.def"}, 38, "LINK : error LNK1104: cannot open file \"none.def\"\nLINK : error LNK1141: failure during build of exports file\n");
    link({"b.obj", "/def:bad.def"}, 38, "bad.def : error LNK1122: invalid keyword \"FUNNY\"\nLINK : error LNK1141");
    link({"b.obj", "/def:odd.def"}, 0, "odd.def : warning LNK4017: RUBBISH statement not supported; ignored\n");
    link({"b.obj", "/align:3"}, 0, "LINK : warning LNK4043: invalid /ALIGN value 3 (must be power of 2); assumed default\n");
    link({"b.obj", "/version:zz"}, 0, "LINK : warning LNK4010: invalid version number zz; default version assumed\n");
    link({"b.obj", "/machine:zz"}, 0, "LINK : warning LNK4012: invalid value \"zz\", must be IX86, MIPS, or M68K; option ignored\n");
    link({"b.obj", "/subsystem:strange"}, 0, "LINK : warning LNK4011: unknown subsystem strange; default assumed\n");
    // (LINK of 16 bits ends with 2 whatever it was)
    f.write("text16.obj", "garbage\n");
    const auto of_16 = link_c(Bits::Sixteen, {"/NOLOGO", "text16,t16.exe,nul,;"}, f.path);
    CB_CHECK_EQ(of_16.exit_code, 2);
    CB_CHECK_EQ(of_16.out, std::string("text16.obj : fatal error L1101: invalid object module\n"));
    // cl ends with 2 whatever LINK did
    f.run({"/Zl", "a.obj", "/link", "/entry:start", "/subsystem:console"}, 2);
});

// (measured with LINK 2.50)
CB_TEST("front_link.the_description_is_among_the_constants", [] {
    const Folder f("description");
    f.write("a.c", "int start(void) { return 0; }\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto constants = [&](std::string_view line) {
        f.write("a.def", line);
        CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", "/def:a.def", "/out:a.exe", "a.obj"}, f.path).exit_code, 0);
        const std::string program = f.read("a.exe");
        const std::size_t header = number(program, 0x3C), sections = header + 24 + number(program, header + 20, 2);
        for (std::size_t at = sections; at < sections + 40 * number(program, header + 6, 2); at += 40)
            if (program.compare(at, 7, std::string(".rdata\0", 7)) == 0) return program.substr(number(program, at + 20), number(program, at + 8));
        return std::string("none");
    };
    CB_CHECK_EQ(constants("DESCRIPTION 'abc def'\nEXPORTS\n start\n"), std::string("abc def"));
    CB_CHECK_EQ(constants("DESCRIPTION \"abc\"\n"), std::string("\"abc\""));
    CB_CHECK_EQ(constants("DESCRIPTION abc def ; more\n"), std::string("abc def "));
    CB_CHECK_EQ(constants("DESCRIPTION 'it''s' more\n"), std::string("it''s"));
    CB_CHECK_EQ(constants("DESCRIPTION 'one'\nDESCRIPTION 'two'\n"), std::string("two"));
    CB_CHECK_EQ(constants("DESCRIPTION\n"), std::string("none"));
});

// What LINK does and this one can't yet is refused.
CB_TEST("front_link.options_that_are_not_done_are_errors", [] {
    const Folder f("refused");
    f.write("c.c", "int start(void) { return 3; }\n");
    for (const char* const option : {"/profile", "/mac:init", "/merge:.idata=.text"})
        CB_CHECK(f.run({"/Zl", "c.c", "/link", "/entry:start", option}, 2).find("is not supported") != std::string::npos);
    CB_CHECK(f.run({"/Zl", "c.c", "/link", "/entry:start", "/unknown"}).find("LNK4044") != std::string::npos);
});

// (all of these as LINK 2.50 has them)
CB_TEST("front_link.sections_are_merged", [] {
    const Folder f("merged");
    f.write("a.c", "const int c = 5; int v = 6; int z;\nint start(void) { z = c; return z + v; }\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto sections = [&](std::vector<std::string> options) {
        options.insert(options.begin(), {"/nologo", "/entry:start", "/subsystem:console", "/out:a.exe", "a.obj"});
        CB_CHECK_EQ(link_c(Bits::ThirtyTwo, options, f.path).exit_code, 0);
        return sections_of(f.read("a.exe"));
    };
    CB_CHECK_EQ(sections({}), std::string(".text 60000020, .bss C0000080, .rdata 40000040, .data C0000040, .reloc 42000040"));
    CB_CHECK_EQ(sections({"/merge:.rdata=.data"}), std::string(".text 60000020, .bss C0000080, .data C0000040, .reloc 42000040"));
    CB_CHECK_EQ(sections({"/merge:.data=.rdata"}), std::string(".text 60000020, .bss C0000080, .rdata 40000040, .reloc 42000040"));
    CB_CHECK_EQ(sections({"/merge:.rdata=.data", "/merge:.data=.text"}), std::string(".text 60000020, .bss C0000080, .reloc 42000040"));
    CB_CHECK_EQ(sections({"/merge:.rdata=.mine", "/merge:.none=.data"}), std::string(".text 60000020, .bss C0000080, .data C0000040, .mine 40000040, .reloc 42000040"));
    // (the code away from the first place: the headers are still as long as they are)
    CB_CHECK_EQ(sections({"/merge:.text=.data"}), std::string(".bss C0000080, .rdata 40000040, .data C0000040, .reloc 42000040"));
    const std::string program = f.read("a.exe");
    CB_CHECK_EQ(number(program, number(program, 0x3C) + 84), number(program, 0x3C) + 248 + 4 * 40 > 0x200 ? 0x400u : 0x200u);
    // jumps to a DLL's functions, and data behind them
    f.write("d.c", "__declspec(dllexport) int far_away(void) { return 1; }\n");
    f.run({"/LD", "/Zl", "d.c", "/link", "/noentry"});
    f.write("b.c", "int far_away(void);\nconst int many[100] = {1};\nint start(void) { return far_away() + many[1]; }\n");
    f.run({"/c", "/Zl", "b.c"});
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", "/merge:.rdata=.text", "b.obj", "d.lib"}, f.path).exit_code, 0);
    const std::string jumping = f.read("b.exe");
    const std::size_t code = number(jumping, number(jumping, 0x3C) + 248 + 20), jump = jumping.find("\xFF\x25", code);
    CB_CHECK(jump != std::string::npos && jump < code + 0x40);
});

CB_TEST("front_link.functions_are_put_in_the_order_of_a_file", [] {
    const Folder f("ordered");
    f.write("a.c", "int one(void) { return 0x1111; }\nint two(void) { return 0x2222; }\nint start(void) { return one() + two(); }\n");
    f.write("order.txt", "; the first\ntwo ; is this\nnix\nstart\n");
    f.run({"/c", "/Zl", "/Gy", "a.c"});
    const auto made = link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", "/order:@order.txt", "/comment:hello", "/comment:you", "a.obj"}, f.path);
    CB_CHECK_EQ(made.out, std::string("order.txt : warning LNK4037: \"_nix\" does not exist; ignored\n"));
    const std::string program = f.read("a.exe");
    CB_CHECK(program.find("\x22\x22") < program.find("\x11\x11"));
    CB_CHECK(program.find(std::string("hello\0you", 9)) < number(program, number(program, 0x3C) + 84));
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/order:@none.txt", "a.obj"}, f.path).exit_code, 9);
});

CB_TEST("front_link.a_program_for_dos_and_one_for_posix", [] {
    const Folder f("stub");
    f.write("a.c", "int start(void) { return 1; }\n");
    f.run({"/c", "/Zl", "a.c"});
    std::string stub = "MZ" + std::string(0x4E, '\0') + "STUB";
    stub[0x18] = 0x40;
    f.write("s.exe", stub);
    f.write("bad.exe", "MZ");
    const auto link = [&](const char* option) { return link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:posix", option, "a.obj"}, f.path); };
    CB_CHECK_EQ(link("/stub:s.exe").exit_code, 0);
    const std::string program = f.read("a.exe");
    CB_CHECK_EQ(program.substr(0x50, 4), std::string("STUB"));
    CB_CHECK_EQ(number(program, 0x3C), 0x58u);
    CB_CHECK_EQ(number(program, 0x58 + 92, 2), 7u);
    CB_CHECK_EQ(link("/stub:bad.exe").out, std::string("LINK : error LNK1132: invalid format for MS-DOS stub file \"bad.exe\"\n"));
});

CB_TEST("front_link.a_device_of_windows", [] {
    const Folder f("device");
    f.write("a.c", "#pragma data_seg(\"_LDATA\")\nint DDB = 1;\n#pragma data_seg()\n#pragma code_seg(\"_LTEXT\")\nint start(void) { return DDB; }\n");
    f.write("a.def", "VXD DEVICE\nSEGMENTS\n _LTEXT CLASS 'LCODE' PRELOAD\n _LDATA CLASS 'LCODE' PRELOAD\nEXPORTS\n _DDB @1\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto link = [&](std::vector<std::string> more) {
        more.insert(more.begin(), {"/nologo", "/vxd", "/out:device.386", "a.obj"});
        CB_CHECK_EQ(link_c(Bits::ThirtyTwo, more, f.path).out, std::string());
        const std::string device = f.read("device.386");
        const std::size_t header = number(device, 0x3C), objects = header + number(device, header + 0x40);
        CB_CHECK_EQ(device.substr(header, 2), std::string("LE"));
        return std::format("{:X} {} {}", number(device, header + 0x10), number(device, header + 0x44), device.substr(objects + 20, 4));
    };
    CB_CHECK_EQ(link({"/def:a.def"}), std::string("28000 1 LCOD"));
    CB_CHECK_EQ(link({"/exetype:dynamic", "/opt:noref"}), std::string("38000 2 _LTE"));
});

// (as LINK 2.50: an assembler writes the start of a program so)
CB_TEST("front_link.an_object_says_where_it_starts", [] {
    const Folder f("object-entry");
    f.write("a.c", "#pragma comment(linker, \"-entry:go\")\nint first(void) { return 1; }\nint go(void) { return 5; }\nint other(void) { return 6; }\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto start = [&](std::vector<std::string> more) {
        more.insert(more.begin(), {"/nologo", "/subsystem:console", "a.obj"});
        CB_CHECK_EQ(link_c(Bits::ThirtyTwo, more, f.path).out, std::string());
        const std::string program = f.read("a.exe");
        return number(program, number(program, 0x3C) + 0x28);
    };
    const std::size_t by_object = start({});
    CB_CHECK(by_object != 0);
    CB_CHECK_EQ(start({"/entry:go"}), by_object);
    CB_CHECK_EQ(start({"/noentry"}), by_object);
    CB_CHECK(start({"/entry:other"}) != by_object);         // (the command goes first)
});

CB_TEST("front_link.an_exp_file_says_the_exports", [] {
    const Folder f("exp");
    f.write("a.c", "int one(void) { return 1; }\nint two(void) { return 2; }\nint value = 3;\n");
    f.write("a.def", "LIBRARY a\nDESCRIPTION 'about it'\nEXPORTS\n one @5\n two @7 NONAME\n value DATA\n far=OTHER.name\n");
    f.run({"/c", "/Zl", "a.c"});
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/dll", "/noentry", "/def:a.def", "a.obj"}, f.path).out.substr(0, made_with("a").size()), made_with("a"));
    const auto table = [&] {
        const std::string dll = f.read("a.dll");
        const std::size_t at = dll.find(std::string("a.dll\0", 6));
        return at == std::string::npos ? std::string() : dll.substr(at, 0x60);
    };
    const std::string first = table();
    CB_CHECK(first.find("OTHER.name") != std::string::npos);
    std::error_code error;
    stdfs::remove(f.path / "a.dll", error);
    stdfs::remove(f.path / "a.lib", error);
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/noentry", "/export:one", "a.obj", "a.exp"}, f.path).out.find("LINK : warning LNK4077: exports file \"a.exp\" used; ignoring other export specifications\n"), std::size_t{0});
    CB_CHECK(!first.empty() && table() == first && !f.has("a.lib"));
    CB_CHECK(f.read("a.dll").find("about it") != std::string::npos);
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/dll", "/noentry", "/export:one,@3", "/export:two,@3", "a.obj"}, f.path).exit_code, 38);
});

// (measured with LINK 2.50 in 60 cases; /DLL changes nothing when /OUT is there)
CB_TEST("front_link.the_name_in_the_table_of_exports", [] {
    const Folder f("module-name");
    f.write("a.c", "int __stdcall start(void *h, int r, void *p) { return 0; }\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto has_name = [&](const std::string& definition, const std::string& output, const std::string& name) {
        f.write("a.def", definition + "\nEXPORTS\n start\n");
        link_c(Bits::ThirtyTwo, {"/nologo", "/subsystem:console", "/entry:start", "/out:" + output, "/def:a.def", "a.obj"}, f.path);
        return f.has(output.c_str()) && f.read(output.c_str()).find(std::string("\0", 1) + name + std::string("\0", 1)) != std::string::npos;
    };
    CB_CHECK(has_name("LIBRARY h", "q.exe", "h.exe"));
    CB_CHECK(has_name("LIBRARY h", "q.xyz", "h.xyz"));
    CB_CHECK(has_name("LIBRARY h.dll", "q.exe", "h.dll"));
    CB_CHECK(has_name("NAME h", "q.dll", "h.EXE"));
});

CB_TEST("front_link.variables_nobody_uses_are_left_out", [] {
    const Folder f("unused-variables");
    f.write("a.c", "int used[100], alone[5000], lost[7000];\nint nobody(void) { return lost[1]; }\nint start(void) { return used[1]; }\n");
    f.run({"/c", "/Zl", "/Gy", "a.c"});
    const auto size = [&](const char* option) {
        link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", option, "a.obj"}, f.path);
        const std::string program = f.read("a.exe");
        const std::size_t header = number(program, 0x3C);
        return number(program, header + 24 + number(program, header + 20, 2) + 40 + 8);        // (.bss is the second)
    };
    CB_CHECK_EQ(size("/opt:ref"), 400u);
    CB_CHECK_EQ(size("/opt:noref"), 48400u);
});

CB_TEST("front_link.an_object_that_is_not_there_is_said_in_links_words", [] {
    const Folder f("missing");
    f.write("a.c", "int start(void) { return 0; }\n");
    CB_CHECK(f.run({"/Zl", "a.c", "nothere.obj", "/link", "/entry:start", "/subsystem:console"}, 2).find("LINK : error LNK1104: cannot open file \"nothere.obj\"") != std::string::npos);
    CB_CHECK(f.run({"/Zl", "a.c", "nothere.obj"}, 2, Bits::Sixteen).find("LINK : fatal error L1093: nothere.obj : object file not found") != std::string::npos);
});

// (measured with Visual C++ 1.52c and 2.0)
CB_TEST("front_link.what_is_declared_again_must_mean_the_same", [] {
    const Folder f("again");
    struct Case { const char* text; int error_16; int error_32; bool is_cpp_only = false; };      // (-1: not asked)
    const auto check = [&](const Case& c, bool is_cpp, Bits bits, int error) {
        const char* const name = is_cpp ? "a.cpp" : "a.c";
        f.write(name, c.text);
        const std::string said = f.run({"/c", name}, error != 0 ? 2 : 0, bits);
        CB_CHECK_EQ(said.find("error"), error != 0 ? said.find(std::format("error C{}", error)) : std::string::npos);
    };
    for (const Case& c : {
             Case{"extern int v;\nint _far v;\n", 2373, -1}, Case{"extern int _far v;\nint v;\n", 2373, -1},
             Case{"extern int _near v;\nint v;\n", 0, -1}, Case{"extern int _huge v;\nint _far v;\n", 2373, -1},
             Case{"extern int v[];\nint _far v[3];\n", 2373, -1}, Case{"extern int _export v;\nint v;\n", 0, -1},
             Case{"extern int v;\nint _export v;\n", 2373, -1}, Case{"extern int _far *v;\nint *v;\n", 2373, -1},
             Case{"extern int (_far *v)(void);\nint (*v)(void);\n", 2373, -1}, Case{"extern int _far *v;\nlong *v;\n", 2371, -1},
             Case{"extern const int v;\nint v;\n", 2373, 2373}, Case{"extern const int *v;\nint *v;\n", 2373, 2373},
             Case{"extern const int v[3];\nint v[3];\n", 2373, 2373}, Case{"extern int *const v;\nint *v;\n", 0, 0},
             Case{"extern double v;\nint v;\n", 2371, 2371}, Case{"int f(int);\nint _far f(int a){return a;}\n", 2373, -1},
             Case{"int _pascal f(int);\nint f(int a){return a;}\n", 2373, -1}, Case{"int __stdcall f(int);\nint f(int a){return a;}\n", -1, 2373},
             Case{"int f(int);\nint __stdcall f(int a){return a;}\n", -1, 2373}, Case{"int f(int);\nint _export f(int a){return a;}\n", 2373, -1},
             Case{"struct S{void _far f();};\nvoid S::f(){}\n", 2373, -1, true}, Case{"struct S{void _pascal f();};\nvoid S::f(){}\n", 0, -1, true},
             Case{"struct S{void __stdcall f();};\nvoid S::f(){}\n", -1, 0, true}, Case{"struct S{void f();};\nvoid __stdcall S::f(){}\n", -1, 2373, true},
             Case{"struct S{static int v;};\nint _far S::v;\n", 2373, -1, true}, Case{"class _export S{void f();};\nvoid S::f(){}\n", 0, -1, true}})
        for (const bool is_cpp : {false, true}) {
            if (c.is_cpp_only && !is_cpp) continue;
            if (c.error_16 >= 0) check(c, is_cpp, Bits::Sixteen, c.error_16);
            if (c.error_32 >= 0) check(c, is_cpp, Bits::ThirtyTwo, c.error_32);
        }
    // in C integers of one size go together, in 32 bits with a sign or without
    for (const Case& c : {Case{"extern short v;\nint v;\n", 0, 2371}, Case{"extern unsigned v;\nint v;\n", 2371, 0},
                          Case{"extern long *v;\nint *v;\n", 2371, 0}, Case{"long f(int);\nint f(int a){return a;}\n", 2371, 0}}) {
        check(c, false, Bits::Sixteen, c.error_16);
        check(c, false, Bits::ThirtyTwo, c.error_32);
    }
});

// (measured with LINK 2.50)
CB_TEST("front_link.exports_are_found_by_their_plain_names", [] {
    const Folder f("plain-exports");
    f.write("a.cpp", "char v = 1; int f(int a) { return a; } struct S { int m(); }; int S::m() { return 1; }\n");
    f.run({"/c", "/Zl", "a.cpp"});
    f.write("t.def", "LIBRARY t\nEXPORTS\n v @ 5 NONAME\n f @ 2\n m\n");
    const auto link = [&](std::vector<std::string> more) {
        std::vector<std::string> arguments = {"/nologo", "/dll", "/noentry", "/out:t.dll", "a.obj"};
        arguments.insert(arguments.end(), more.begin(), more.end());
        return link_c(Bits::ThirtyTwo, arguments, f.path);
    };
    const auto made = link({"/def:t.def"});
    CB_CHECK_EQ(made.out, made_with("t"));
    CB_CHECK_EQ(made.exit_code, 0);
    const std::string library = f.read("t.dll");
    CB_CHECK(library.find(std::string("\0f\0m\0", 5)) != std::string::npos);
    CB_CHECK(library.find("?f@@") == std::string::npos);
    // the names that LINK 2.50 looks for at the end of the table of imports
    const std::string imports = f.read("t.lib");
    CB_CHECK(imports.find(std::string("\0NULL_IMPORT_DESCRIPTOR", 23)) != std::string::npos && imports.find("t_IMPORT_DESCRIPTOR") != std::string::npos);
    CB_CHECK(imports.find("__NULL_IMPORT_DESCRIPTOR") == std::string::npos);
    const std::size_t entry = imports.find(".idata$2");         // (its section and a name for it, or LINK 2.50 misses the table's first entry)
    CB_CHECK(entry != std::string::npos && imports.find(".idata$2", entry + 1) != std::string::npos);

    std::error_code error;
    stdfs::remove(f.path / "t.dll", error);
    const auto none = link({"/export:nix", "/export:f", "/export:nox"});
    CB_CHECK_EQ(none.out, std::string("LINK : error LNK2001: unresolved external symbol \"nix\"\nLINK : error LNK2001: unresolved external symbol \"nox\"\n"
                                      "t.lib : error LNK1120: 2 unresolved externals\nLINK : error LNK1141: failure during build of exports file\n"));
    CB_CHECK_EQ(none.exit_code, 38);
    CB_CHECK(!f.has("t.dll"));
});

CB_TEST("front_link.a_default_library_may_be_left_out", [] {
    const Folder f("nodefaultlib");
    f.write("a.c", "#pragma comment(lib, \"nowhere1.lib\")\nint start(void) { return 0; }\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto link = [&](const char* option) { return link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", option, "a.obj"}, f.path); };
    CB_CHECK_EQ(link("/nodefaultlib:NOWHERE1").exit_code, 0);
    CB_CHECK_EQ(link("/nodefaultlib:nowhere1.lib").out, std::string());
    CB_CHECK_EQ(link("/nodefaultlib:nowhere2.lib").out, std::string("LINK : error LNK1104: cannot open file \"nowhere1.lib\"\n"));
    // one that is there, with nothing in it that the program needs
    f.write("d.c", "__declspec(dllexport) int f(int a) { return a + 1; }\n");
    f.run({"/LD", "/Zl", "d.c", "/Fenowhere1.dll", "/link", "/noentry"});
    CB_CHECK_EQ(link("/nodefaultlib:nowhere2.lib").out, std::string());
});

// The start code of Visual C++'s MSVCRT.LIB does so: it defines __onexit itself and calls the DLL's through its address.
CB_TEST("front_link.the_address_of_an_import_is_not_that_of_the_programs_own_function", [] {
    const Folder f("own-and-imported");
    f.write("d.c", "__declspec(dllexport) int f(int a) { return a + 1; }\n");
    CB_CHECK_EQ(f.run({"/LD", "/Zl", "d.c", "/link", "/noentry"}), std::string("d.c\n") + made_with("d"));
    f.write("a.c", "__declspec(dllimport) int f(int);\nint g(void) { return f(1); }\n");
    f.write("b.c", "int g(void);\nint f(int a) { return a + g(); }\nint start(void) { return f(2); }\n");
    f.run({"/c", "/Zl", "a.c", "b.c"});
    for (const bool is_own_first : {true, false}) {
        const auto made = link_c(Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", "/out:t.exe", is_own_first ? "b.obj" : "a.obj", is_own_first ? "a.obj" : "b.obj", "d.lib"}, f.path);
        CB_CHECK_EQ(made.out, std::string());
        CB_CHECK_EQ(made.exit_code, 0);
        CB_CHECK(f.read("t.exe").find("d.dll") != std::string::npos);
    }
});

CB_TEST("front_link.a_res_file_brings_its_resources_with_their_languages", [] {
    const Folder f("res");
    const auto res = [&](const char* name, const std::string& script) {
        rc::Options options;
        options.is_32 = true;
        const auto made = rc::compile(script, "s.rc", options, [](const std::string&) { return std::optional<cb::Bytes>(); });
        f.write(name, std::string(made.res->begin(), made.res->end()));
    };
    res("a.res", "9 RCDATA { \"one\" }\nLANGUAGE 7, 1\n9 RCDATA { \"two\" }\n");
    res("b.res", "8 RCDATA { \"other\" }\n");
    res("twice.res", "8 RCDATA { 1 }\n8 RCDATA { 2 }\n");
    f.write("a.c", "int start(void) { return 1; }\n");
    f.run({"/c", "/Zl", "a.c"});
    const auto link = [&](const std::vector<std::string>& files) {
        std::vector<std::string> all{"/nologo", "/entry:start", "/subsystem:console", "/out:t.exe", "a.obj"};
        all.insert(all.end(), files.begin(), files.end());
        return link_c(Bits::ThirtyTwo, all, f.path);
    };
    CB_CHECK_EQ(link({"a.res"}).out, std::string());
    const std::string program = f.read("t.exe");
    CB_CHECK(program.find("one") != std::string::npos && program.find("two") != std::string::npos);
    // (the directory of the languages: two numbers, German in German and English in English)
    CB_CHECK(program.find(std::string("\0\0\x02\0\x07\x04\0\0", 8)) != std::string::npos);
    CB_CHECK_EQ(link({"a.res", "b.res"}).out, std::string("b.res : warning LNK4059: a.res already specified; additional resource file ignored\n"));
    CB_CHECK_EQ(link({"a.res", "a.res"}).out, std::string("a.res : warning LNK4042: object specified more than once; extras ignored\n"));
    CB_CHECK(link({"twice.res"}).exit_code != 0);
});

// (measured with Visual C++ 1.52c)
// (measured with LINK 2.50)
// LINK 2.50 makes a library and an .exp file for every definition file, also when nothing is exported.
CB_TEST("front_link.definitions_without_exports", [] {
    const Folder f("no-exports");
    f.write("a.c", "int f(void) { return 1; }\n");
    f.write("a.def", "STACKSIZE 65536\n");
    f.run({"/c", "/Zl", "a.c"}, 0, Bits::ThirtyTwo);
    const auto run = link_c(Bits::ThirtyTwo, {"/nologo", "/machine:ix86", "/subsystem:console", "/entry:f", "/def:a.def", "a.obj"}, f.path);
    CB_CHECK_EQ(run.out, "   Creating library a.lib and object a.exp ...\n");
    CB_CHECK_EQ(run.exit_code, 0);
    CB_CHECK(f.read("a.lib").starts_with("!<arch>\n"));
    CB_CHECK(f.read("a.exp").find("a_EXPORTS") != std::string::npos);
    // CL gives the program its first file's name, LINK takes that of the definitions.
    f.write("b.def", "NAME other\n");
    const std::string named = "a.exp : warning LNK4070: /OUT:other.EXE directive in .EXP differs from output filename \"a.exe\"; ignoring directive\n";
    CB_CHECK_EQ(f.run({"/Zl", "a.c", "b.def", "/link", "/subsystem:console", "/entry:f"}), "a.c\n   Creating library a.lib and object a.exp ...\n" + named);
    CB_CHECK(f.read("a.exe").starts_with("MZ"));
});

CB_TEST("front_link.a_dll_of_resources_only", [] {
    const Folder f("resources-only");
    rc::Options options;
    options.is_32 = true;
    const auto resources = rc::compile("1 RCDATA { \"abc\" }\n", "a.rc", options, [](const std::string&) { return std::optional<cb::Bytes>(); });
    f.write("a.res", std::string(resources.res->begin(), resources.res->end()));
    const std::string unsaid = "LINK : warning LNK4068: /MACHINE not specified; defaulting to IX86\n";
    const auto run = link_c(Bits::ThirtyTwo, {"/nologo", "/dll", "/noentry", "a.res"}, f.path);
    CB_CHECK_EQ(run.out, unsaid);
    CB_CHECK_EQ(run.exit_code, 0);
    const std::string made = f.read("a.dll");
    CB_CHECK(made.find(".rsrc") != std::string::npos);
    CB_CHECK_EQ(number(made, number(made, 0x3C) + 0x28), std::size_t{0});           // no beginning
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/machine:ix86", "/dll", "/noentry", "a.res"}, f.path).out, std::string());
    // /NOENTRY is for DLLs only.
    CB_CHECK_EQ(link_c(Bits::ThirtyTwo, {"/nologo", "/noentry", "a.res"}, f.path).out, unsaid + "LINK : error LNK1561: entry point must be defined\n");
});

CB_TEST("front_link.far_data_of_more_than_64_kb_takes_several_segments", [] {
    const Folder f("huge");
    const auto segments = [&](const char* text) {
        f.write("a.c", text);
        f.run({"/c", "/AM", "/G2s", "/Ox", "a.c"}, 0, Bits::Sixteen);
        const std::string object = f.read("a.obj");
        int count = 0;
        while (object.find("\x07" "A" + std::to_string(5 + count) + "_DATA") != std::string::npos) ++count;
        return count;
    };
    CB_CHECK_EQ(segments("char _huge v[70000L] = { 1 };\n"), 2);
    CB_CHECK_EQ(segments("char _huge v[70000L] = { 1 }; int _far w[5] = { 1 };\n"), 2);         // (behind the first one's rest)
    CB_CHECK_EQ(segments("char _far a[40000U] = {1}; char _far b[30000] = {2}; char _far c[100] = {3};\n"), 2);
    CB_CHECK_EQ(segments("int _huge v[65536L] = { 1 }; int _far w = 1;\n"), 3);
    f.write("a.c", "struct S { char a[3]; } _huge v[50000L] = {{1}};\n");
    CB_CHECK(f.run({"/c", "/AM", "a.c"}, 2, Bits::Sixteen).find("error C2900: 'v' : huge array cannot be aligned to segment boundary") != std::string::npos);
    // (1.52c makes a wrong address of it)
    f.write("a.c", "extern char _huge v[70000L];\nchar _huge *p = &v[66000L];\n");
    CB_CHECK(f.run({"/c", "/AM", "a.c"}, 2, Bits::Sixteen).find("a.c(2) : error") != std::string::npos);
});
