// The whole of the front end: a command line in, object files out (build/front/compile.hpp).
#include <format>
#include <map>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen32/codegen32.hpp"
#include "build/codegen32/whole.hpp"
#include "build/front/compile.hpp"
#include "build/front/cplusplus/cplusplus.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

using Bytes = std::vector<std::uint8_t>;

struct Done {
    int exit_code = 0;
    std::string out;
    std::map<std::string, Bytes> written;
};

Done run(const std::vector<std::string>& arguments, const std::map<std::string, std::string>& files, Machine machine = Machine::Bits16, bool with_code_of_32 = false) {
    Done done;
    Host host;
    host.read = [&](const std::string& path) -> std::optional<std::string> {
        const auto at = files.find(path);
        return at == files.end() ? std::nullopt : std::optional(at->second);
    };
    host.write = [&](const std::string& path, const Bytes& bytes) {
        done.written[path] = bytes;
        return true;
    };
    host.generators_16.optimizing = [](cb::build::codegen16::Function& f) { return cb::build::codegen16::generate(f); };
    host.generators_32.optimizing = [](cb::build::codegen16::Function&) {
        cb::build::codegen16::Result r;
        r.why = "not here";
        return r;
    };
    if (with_code_of_32) {
        namespace codegen32 = cb::build::codegen32;
        host.generators_32.optimizing = [](cb::build::codegen16::Function& f) { return codegen32::generate(f); };
        host.generators_32.whole = [](codegen32::whole::Function& f) { return codegen32::whole::generate(f); };
        host.generators_32.is_whole_better = [](codegen32::whole::Function& f) { return codegen32::whole::is_better_in_loops(f); };
    }
    host.cpp = [](Unit& unit, const std::string& path) { return cplusplus::make_cpp_parts(unit, path); };
    const Compiled made = compile(CommandLine::parse(arguments, machine, host.read), host);
    done.exit_code = made.exit_code;
    done.out = made.out;
    return done;
}

// The kinds of an OMF file's records; "!" for one whose bytes do not add up to 0.
struct Record {
    int kind = 0;
    std::string body;
};
std::vector<Record> records(const Bytes& b) {
    std::vector<Record> out;
    for (std::size_t at = 0; at + 3 <= b.size();) {
        const std::size_t size = b[at + 1] + b[at + 2] * 256u, end = at + 3 + size;
        if (size == 0 || end > b.size()) return {};
        unsigned sum = 0;
        for (std::size_t i = at; i < end; ++i) sum += b[i];
        out.push_back({(sum & 0xFF) == 0 ? b[at] : -1, std::string(b.begin() + static_cast<std::ptrdiff_t>(at + 3), b.begin() + static_cast<std::ptrdiff_t>(end - 1))});
        at = end;
    }
    return out;
}
// The line numbers of an OMF file, as "line@offset".
std::string lines_of(const std::vector<Record>& all) {
    std::string out;
    const auto word = [](const std::string& s, std::size_t at) { return static_cast<unsigned char>(s[at]) | static_cast<unsigned char>(s[at + 1]) << 8; };
    for (const Record& r : all)
        if (r.kind == 0x94)
            for (std::size_t at = 2; at + 4 <= r.body.size(); at += 4) out += std::format("{}{}@{:x}", out.empty() ? "" : " ", word(r.body, at), word(r.body, at + 2));
    return out;
}
std::vector<std::string> bodies(const std::vector<Record>& all, int kind) {
    std::vector<std::string> out;
    for (const Record& r : all)
        if (r.kind == kind) out.push_back(r.body);
    return out;
}
unsigned word(const std::string& s, std::size_t at) { return static_cast<unsigned char>(s.at(at)) | static_cast<unsigned>(static_cast<unsigned char>(s.at(at + 1))) << 8; }
// The kinds of the records with debug information, by the number of their segment.
std::string debug_records(const std::vector<Record>& all, char segment) {
    std::string bytes, out;
    for (const Record& r : all)
        if (r.kind == 0xA1 && r.body.at(0) == segment) bytes += r.body.substr(5);
    for (std::size_t at = 4; at + 4 <= bytes.size(); at += 2 + word(bytes, at)) out += std::format("{}{:x}", out.empty() ? "" : " ", word(bytes, at + 2));
    return out;
}
bool has(const std::vector<Record>& all, int kind, const std::string& text) {
    for (const Record& r : all)
        if (r.kind == kind && r.body.find(text) != std::string::npos) return true;
    return false;
}

}  // namespace

bool has(const Bytes& object, std::string_view name) { return std::string(object.begin(), object.end()).find(name) != std::string::npos; }

// (measured: a number that is worked with, not a variable of that kind alone)
CB_TEST("front_compile.floating_numbers_are_asked_for", [] {
    const auto asks = [](const char* text, Machine m, const char* o = "/Zl") { return has(run({"/c", o, "a.c"}, {{"a.c", text}}, m).written.at("a.obj"), "__fltused"); };
    {
        const Machine m = Machine::Bits16;      // (32 bits: link_test.cpp, which has their generator)
        for (const char* s : {"extern double x; double y; void f(void) { y = x; }", "double f(void), x; void g(void) { x = f(); }", "float *p; float f(void) { return *p; }", "double f(void); void g(void) { f(); }", "float (*p)(void); void g(void) { (void)p(); }", "void g(char *, ...); void f(void) { g(\"x\", 1.0); }"}) {
            CB_CHECK(asks(s, m));
            CB_CHECK(!asks(s, m, "/NF"));
        }
        for (const char* s : {"float x = 1.0f;", "extern double x; int f(void) { return sizeof(x); }", "struct s { double d; } a, b; void f(void) { a = b; }", "double *f(double *p) { return p + 1; }", "int f(void) { return (int)1.5; }"})
            CB_CHECK(!asks(s, m));
    }
});

// (measured with Visual C++ 1.52c)
CB_TEST("front_compile.what_is_exported_with_ga_and_gd", [] {
    const auto exports = [](std::vector<std::string> switches) {
        switches.insert(switches.end(), {"/c", "/Zl", "a.c"});
        return has(run(switches, {{"a.c", "int __far __pascal __export f(int a) { return a; }"}}).written.at("a.obj"), std::string("\xA0\2\0\1F", 5));
    };
    CB_CHECK(exports({}) && exports({"/GD"}) && exports({"/Gw"}) && exports({"/GA", "/GEe"}));
    CB_CHECK(!exports({"/GA"}) && !exports({"/GA", "/GEs"}));
    const std::map<std::string, std::string> source = {{"a.c", "int a;"}};
    CB_CHECK(run({"/c", "/GA", "/Gw", "a.c"}, source).out.find("D2016 : '/GA' and '/Gw'") != std::string::npos);
    CB_CHECK(run({"/c", "/GEr", "a.c"}, source).out.find("D4007") != std::string::npos);
    CB_CHECK_EQ(run({"/c", "/GEf", "a.c"}, source).out, "a.c\n");
});

// Every switch a module's rebuild gives (subsystems/Build/src/own_front.cpp makes them of wcc's).
CB_TEST("front_compile.the_switches_of_a_rebuild_are_known", [] {
    const auto said = [](Machine machine, std::vector<std::string> more) {
        std::vector<std::string> all = {"/c", "/Zl", "/w", "/Gs", "/J", "/D__WATCOMC__", "a.c"};
        all.insert(all.end(), more.begin(), more.end());
        std::string out;
        for (const std::string& s : CommandLine::parse(all, machine, [](const std::string&) { return std::optional<std::string>(); }).said) out += s + "\n";
        return out;
    };
    for (const char* s : {"/AS", "/AM", "/AC", "/AL", "/AH", "/AMw", "/ALw", "/Gd", "/Gz", "/Os", "/Oh", "/Ot", "/Od", "/Ox", "/O1", "/Oi", "/Oy-", "/NF", "/Gw", "/FPi87", "/NTCODE3", "/NCMCODE", "/G0", "/G1", "/G2", "/G3", "/G4", "/G5"})
        CB_CHECK_EQ(said(Machine::Bits16, {s}), "");
    for (const char* s : {"/NF", "/Gd", "/Gz", "/Os", "/Oh", "/Ot", "/Od", "/Ox", "/O1", "/Oi", "/Oy-", "/G3", "/G4", "/G5"}) CB_CHECK_EQ(said(Machine::Bits32, {s}), "");
    CB_CHECK(CommandLine::parse({"/c", "/Gz", "a.c"}, Machine::Bits16, [](const std::string&) { return std::optional<std::string>(); }).target.convention == Convention::Stdcall);
});

CB_TEST("front_compile.the_command_line", [] {
    const auto read = [](const std::string& name) -> std::optional<std::string> { return name == "more" ? std::optional<std::string>("/DB#2 \"/Ia b\"\n/W3 y.cpp") : std::nullopt; };
    const CommandLine c = CommandLine::parse({"/c", "/AM", "-G2s", "/Oxs", "/D", "A", "@more", "/UC", "/Foout\\", "/Zi", "x.c", "/link", "/NOD"}, Machine::Bits16, read);
    CB_CHECK(c.target.model == Model::Medium);
    CB_CHECK(c.definitions == (std::vector<std::string>{"A=1", "B=2", "!C"}));
    CB_CHECK(c.include_folders == std::vector<std::string>{"a b"});
    CB_CHECK_EQ(c.warning_level, 3);
    CB_CHECK(c.line_numbers);
    CB_CHECK_EQ(c.sources.size(), std::size_t{2});
    CB_CHECK(c.sources[0].language == Language::Cpp && c.sources[1].language == Language::C);
    CB_CHECK_EQ(c.object_of(c.sources[1]), std::string("out\\x.obj"));
    CB_CHECK(c.link.arguments == std::vector<std::string>{"/NOD"} && c.only_compiles);
    CB_CHECK(c.link.arguments == std::vector<std::string>{"/NOD"});
    CB_CHECK(c.module.libraries == (std::vector<std::string>{"MLIBCE", "OLDNAMES.LIB"}));
    CB_CHECK(CommandLine::parse({"/Zl", "x.c"}, Machine::Bits16, read).module.libraries.empty());
});

// The variable CL stands before the arguments; what is linked keeps its order; the libraries follow the switches.
CB_TEST("front_compile.the_command_line_of_a_link", [] {
    const auto nothing = [](const std::string&) -> std::optional<std::string> { return std::nullopt; };
    const CommandLine c = CommandLine::parse({"b.c", "x.obj", "u.lib", "a.cpp", "p.def", "/Feprog", "/MTd", "/F", "8192", "/DA=2"}, Machine::Bits32, nothing, "/DA /W4");
    CB_CHECK(c.definitions == (std::vector<std::string>{"_MT=1", "_DEBUG=1", "A=1", "A=2"}));
    CB_CHECK_EQ(c.warning_level, 4);
    CB_CHECK(!c.only_compiles && c.link.pieces.size() == 3 && c.link.pieces[1].path == "x.obj" && !c.link.pieces[1].source && c.link.pieces[2].source == std::size_t{1});
    CB_CHECK(c.link.libraries == std::vector<std::string>{"u.lib"} && c.link.definitions == "p.def" && c.link.program == "prog" && c.link.stack == 8192);
    CB_CHECK(c.module.libraries == (std::vector<std::string>{"LIBCMTD", "OLDNAMES"}));
    const auto libraries = [&](const std::vector<std::string>& a) { return CommandLine::parse(a, Machine::Bits16, nothing).module.libraries; };
    CB_CHECK(libraries({"/AM", "/FPi87", "a.c"}) == (std::vector<std::string>{"MLIBC7", "OLDNAMES.LIB"}));
    CB_CHECK(libraries({"/AH", "/FPa", "a.c"}) == (std::vector<std::string>{"LLIBCA", "OLDNAMES.LIB"}));
    CB_CHECK(libraries({"/MT", "a.c"}) == (std::vector<std::string>{"OLDNAMES.LIB", "LLIBCMT.LIB"}) && libraries({"/MD", "a.c"}).empty());
});

CB_TEST("front_compile.preprocesses_only", [] {
    const Done d = run({"/EP", "/DN=3", "a.c"}, {{"a.c", "#include \"b.h\"\nint a[N];\n"}, {"b.h", "int b;\n"}});
    CB_CHECK_EQ(d.exit_code, 0);
    CB_CHECK(d.written.empty());
    CB_CHECK(d.out.find("int b;") != std::string::npos && d.out.find("int a[3];") != std::string::npos);
});

CB_TEST("front_compile.an_object_file_of_16_bits", [] {
    const Done d = run({"/c", "/AM", "/G2s", "/Oxs", "a.c"}, {{"a.c", "extern int far_off(int); int given = 5; int open; static char text[] = \"words\";\nint f(int a) { return far_off(a + given) + text[a] + open; }\n"}});
    CB_CHECK_EQ(d.exit_code, 0);
    CB_CHECK_EQ(d.written.size(), std::size_t{1});
    const std::vector<Record> all = records(d.written.at("a.obj"));
    CB_CHECK(!all.empty());
    for (const Record& r : all) CB_CHECK(r.kind > 0);
    CB_CHECK_EQ(all.front().kind, 0x80);                // THEADR
    CB_CHECK_EQ(all.back().kind, 0x8A);                 // MODEND
    CB_CHECK(has(all, 0x96, "A_TEXT"));                 // LNAMES
    CB_CHECK(has(all, 0x90, "_f") && has(all, 0x90, "_given"));     // PUBDEF
    CB_CHECK(has(all, 0x8C, "_far_off"));               // EXTDEF
    CB_CHECK(has(all, 0xB0, "_open"));                  // COMDEF
    CB_CHECK(has(all, 0xA0, "words"));                  // LEDATA
    CB_CHECK(has(all, 0x88, "MLIBCE"));                 // COMENT
});

// Microsoft C 8 writes the same numbers for this, and a line 0 at each function's `ret` besides.
CB_TEST("front_compile.the_lines_of_16_bit_code", [] {
    const std::string source = R"(int total;
int f(int n)
{
    int i;
    for (i = 0; i < n; i++) {
        if (i == 3)
            continue;
        total += i;
    }
    switch (n) {
    case 1:
        total = 4;
        break;
    default:
        total = 5;
    }
    while (n)
        n--;
    return total;
}
int g(int a)
{
    return a + 1;
}
)";
    const auto made = [&](std::vector<std::string> switches) {
        switches.insert(switches.end(), {"/c", "/AS", "/G2s", "a.c"});
        const Done d = run(switches, {{"a.c", source}});
        CB_CHECK_EQ(d.exit_code, 0);
        return records(d.written.at("a.obj"));
    };
    const std::vector<Record> plain = made({"/Od", "/Zd"}), optimized = made({"/Ox", "/Zd"});
    CB_CHECK_EQ(lines_of(plain), std::string("3@0 5@6 6@e 7@17 8@1a 9@21 10@30 12@36 13@3c 15@3f 16@45 17@53 18@56 19@63 20@69 22@6e 23@74 24@7d"));
    CB_CHECK(lines_of(optimized).starts_with("3@0 5@3 6@c 8@11 5@15 16@1a"));
    // (they change no byte of the code)
    CB_CHECK(bodies(plain, 0xA0) == bodies(made({"/Od"}), 0xA0));
    CB_CHECK(bodies(optimized, 0xA0) == bodies(made({"/Ox"}), 0xA0));
    CB_CHECK(lines_of(made({"/Od"})).empty());
});

// A statement has the line where it ends, one with others in it where its head ends, an `else` its own.
CB_TEST("front_compile.lines_of_long_statements", [] {
    const std::string source = R"(int f(int n,
      int m)
{
    int i = n
        + 1,
        j = 2;
    if (n
        == m
       )
        i = 3;
    else
        i = j
            + 4;
    for (j = 0;
         j < 5;
         j++)
        i += j;
    return i
        + j;
}
)";
    const Done d = run({"/c", "/AS", "/G2s", "/Od", "/Zd", "a.c"}, {{"a.c", source}});
    CB_CHECK_EQ(d.exit_code, 0);
    CB_CHECK_EQ(lines_of(records(d.written.at("a.obj"))), std::string("3@0 5@6 6@f 9@14 10@1f 11@24 13@27 16@30 17@38 19@4b 20@54"));
});

// Microsoft C 8 writes the same records for these, but in another order; its linker and CVPACK read ours.
CB_TEST("front_compile.what_a_debugger_is_told", [] {
    const std::string source = R"(typedef struct point { int x, y : 3; struct point *next; } spot;
static const spot start = {1, 2};
long far_off[70000 / 4 / 2];
int f(int a, spot *p) {
    static char seen;
    { long b = a; a += (int)b; }
    return a + p->x + seen + start.x;
}
)";
    const auto made = [&](std::vector<std::string> switches) {
        switches.insert(switches.end(), {"/c", "/AM", "/G2s", "/Od", "a.c"});
        const Done d = run(switches, {{"a.c", source}});
        CB_CHECK_EQ(d.exit_code, 0);
        return records(d.written.at("a.obj"));
    };
    const std::vector<Record> plain = made({}), told = made({"/Z7"});
    for (const Record& r : told) CB_CHECK(r.kind > 0);
    CB_CHECK(has(told, 0x88, "\1CV") && !has(plain, 0x88, "\1CV"));
    CB_CHECK(has(told, 0x96, "$$SYMBOLS") && has(told, 0x96, "DEBTYP"));
    CB_CHECK_EQ(debug_records(told, 5), std::string("9 105 100 100 101 107 100 6 6 101 102 4 4 1"));
    CB_CHECK_EQ(debug_records(told, 6), std::string("5 206 2 204 201 8 1 3"));
    CB_CHECK(!lines_of(told).empty());
    CB_CHECK(bodies(plain, 0xA0) == bodies(told, 0xA0));        // (no byte of the code is another)
    CB_CHECK(debug_records(made({"/Zi"}), 6) == debug_records(told, 6));
    CB_CHECK(debug_records(made({"/Zd"}), 5).empty());

    const Done d = run({"/c", "/Z7", "a.c"}, {{"a.c", "struct s { int a; } given = {5};\n"}}, Machine::Bits32);
    CB_CHECK_EQ(d.exit_code, 0);
    const Bytes& b = d.written.at("a.obj");
    const std::string s(b.begin(), b.end());
    for (const std::string& part : {std::string(".debug$S"), std::string(".debug$T"), std::string("\x05given", 6), std::string("\x01s", 2)}) CB_CHECK(s.find(part) != std::string::npos);
});

// What stands alone and has no value anybody wants makes no code.
CB_TEST("front_compile.a_place_alone_as_a_statement", [] {
    const std::string source = R"(int arr[4]; int f(void);
int g(int n) { SOME for (START n; n--;) ; return n; }
)";
    const auto code = [&](const std::string& some, const std::string& start) {
        std::string s = source;
        s.replace(s.find("SOME"), 4, some);
        s.replace(s.find("START"), 5, start);
        const Done d = run({"/c", "/AM", "a.c"}, {{"a.c", s}});
        CB_CHECK_EQ(d.out, std::string("a.c\n"));
        return bodies(records(d.written.at("a.obj")), 0xA0).at(0);
    };
    CB_CHECK(code("\"text\"; arr; f; (void)\"other\";", "\"start\",") == code("", ""));
    CB_CHECK(code("n; arr[1]; ((char *)arr)[n];", "") == code("", ""));
});

// Debug information is no use of a constant that nothing else names.
CB_TEST("front_compile.unused_constants_and_a_debugger", [] {
    const auto size = [](const std::string& name) {
        const Done d = run({"/c", "/AM", name, "a.cpp"}, {{"a.cpp", "static const int lonely = 5; const long used = 7; const long *p = &used;\nint f() { return 1; }\n"}});
        CB_CHECK_EQ(d.out, std::string("a.cpp\n"));
        return bodies(records(d.written.at("a.obj")), 0xA0);
    };
    CB_CHECK(size("/Z7") == size("/W3"));
});

// The linker stops reading a file on its first way at a mark, which may not stand before what it has to see then.
CB_TEST("front_compile.the_end_of_the_first_pass", [] {
    const std::map<std::string, std::string> files{{"a.c", "int f(int a) { return a; }\n"}};
    const std::string mark("\0\xA2\1", 3);
    CB_CHECK(has(records(run({"/c", "a.c"}, files).written.at("a.obj")), 0x88, mark));
    CB_CHECK(!has(records(run({"/c", "/Gy", "a.c"}, files).written.at("a.obj")), 0x88, mark));
});

// As Microsoft C 8 has them: no two modules may have one of a name, a static one's name is this module's alone, and where a far one goes is the linker's choice.
CB_TEST("front_compile.functions_by_themselves", [] {
    const Done d = run({"/c", "/AM", "/G2s", "/Ox", "/Gy", "a.c"}, {{"a.c", "static int s(int a) { return a + 2; }\nint f(int a) { return s(a) * 3; }\nint _near n(int a) { return f(a); }\n"}});
    CB_CHECK_EQ(d.exit_code, 0);
    const std::vector<Record> all = records(d.written.at("a.obj"));
    CB_CHECK(!has(all, 0x90, "_f") && !has(all, 0x96, "_s"));
    CB_CHECK(has(all, 0xCA, "_s"));                     // LLNAMES
    const std::vector<std::string> apart = bodies(all, 0xC2);   // COMDAT
    CB_CHECK_EQ(apart.size(), std::size_t{3});
    CB_CHECK(apart.at(0).starts_with(std::string("\4\1\2\0\0\0", 6)));
    CB_CHECK(apart.at(1).starts_with(std::string("\0\1\2\0\0\0", 6)));
    CB_CHECK(apart.at(2).starts_with(std::string("\0\0\0\0\0\0\0\1", 8)));
    // (a far function may be in another segment: it is called as such)
    CB_CHECK(apart.at(1).find("\x9A") != std::string::npos && apart.at(2).find("\x9A") != std::string::npos);
});

// A number whose low half is FFFFh, or 0 on the other side, leaves the high halves to say it; and what a variable gets before the comma of a test
// needs no place in the frame.
CB_TEST("front_compile.longs_compared_by_their_high_halves", [] {
    const auto code = [](const std::string& body) {
        const Done d = run({"/c", "/AM", "/O1", "/Oh", "a.c"}, {{"a.c", "extern long f(int); extern unsigned long u(int); extern int g;\nint t(int h) { long v; unsigned long w; " + body + " return 2; }\n"}});
        std::string all;
        if (d.exit_code == 0)
            for (const std::string& b : bodies(records(d.written.at("a.obj")), 0xA0)) all += b.substr(3);
        return all;
    };
    const auto has_bytes = [](const std::string& all, std::string_view what) { return all.find(what) != std::string::npos; };
    constexpr std::string_view kLowWithAll = "\x3D\xFF\xFF", kLowWithNothing = "\x0B\xC0", kHighWithMinusOne = "\x83\xFA\xFF", kHighWithFive = "\x83\xFA\x05", kRoom = "\x83\xEC";
    for (const char* test : {"v > -1", "v <= -1", "-1 < v"}) {
        const std::string all = code(std::string("v = f(h); if (") + test + ") return 1;");
        CB_CHECK(has_bytes(all, kHighWithMinusOne) && !has_bytes(all, kLowWithAll));
    }
    for (const char* test : {"v >= 0x50000L", "v < 0x50000L"}) {
        const std::string all = code(std::string("v = f(h); if (") + test + ") return 1;");
        CB_CHECK(has_bytes(all, kHighWithFive) && !has_bytes(all, kLowWithNothing));
    }
    CB_CHECK(!has_bytes(code("w = u(h); if (w > 0xFFFFL) return 1;"), kLowWithAll));
    CB_CHECK(has_bytes(code("v = f(h); if (v > 0x5FFFEL) return 1;"), "\x3D\xFE\xFF"));   // (here the low half has its say)
    for (const char* body : {"v = f(h); g = (int)v; if (v > -1 && (v = f(h), v == 0)) return 1;", "if (h && (v = f(h), v == 0)) return 1;", "if (v = f(h), v > 5) return (int)v;"}) {
        const std::string all = code(body);
        CB_CHECK(!all.empty() && !has_bytes(all, kRoom));
    }
});

// The marks on both sides of the start-up code's table come first: LINK keeps the order of segments it first sees. None of them is in DGROUP.
CB_TEST("front_compile.the_table_of_constructors_of_16_bits", [] {
    const auto segments = [](const std::string& path, const std::string& text) {
        const Done d = run({"/c", "/AL", path}, {{path, text}});
        CB_CHECK_EQ(d.exit_code, 0);
        const std::vector<Record> all = records(d.written.at("a.obj"));
        std::vector<std::string> names{""};
        for (const std::string& b : bodies(all, 0x96))
            for (std::size_t i = 0; i < b.size(); i += 1 + static_cast<unsigned char>(b[i])) names.push_back(b.substr(i + 1, static_cast<unsigned char>(b[i])));
        std::string out;
        for (const std::string& b : bodies(all, 0x98))
            if (const std::string name = names.at(static_cast<unsigned char>(b.at(3))); name.starts_with("XI")) out += std::format("{}:{}:{} ", name, names.at(static_cast<unsigned char>(b.at(4))), word(b, 1));
        // (the group: its name, then FF and a segment each: _DATA, CONST and _BSS)
        CB_CHECK_EQ(bodies(all, 0x9A).at(0).size(), std::size_t{7});
        return out;
    };
    CB_CHECK_EQ(segments("a.cpp", "struct S { S(); int a; }; S s;\n"), "XIFCB:DATA:0 XIFU:DATA:4 XIFL:DATA:0 XIFM:DATA:0 XIFCE:DATA:0 ");
    CB_CHECK_EQ(segments("a.cpp", "#pragma init_seg(lib)\nstruct S { S(); int a; }; S s;\n"), "XIFCB:DATA:0 XIFU:DATA:0 XIFL:DATA:4 XIFM:DATA:0 XIFCE:DATA:0 ");
    CB_CHECK_EQ(segments("a.c", "int s = 5;\n"), "");
});

// The library goes through the table from its end, so a file has one entry. For each _fatexit there is room in a table of the library's.
CB_TEST("front_compile.objects_of_a_file_are_made_in_their_order", [] {
    const std::string source = "int value(int); struct S { S(int); ~S(); int a; }; S a(1); int b = value(2); S c(3);\n";
    for (const auto& [model, table] : std::map<std::string, std::string>{{"/AS", "XOF"}, {"/AM", "XO"}, {"/AC", "XOF"}, {"/AL", "XO"}}) {
        const std::vector<Record> all = records(run({"/c", model, "a.cpp"}, {{"a.cpp", source}}).written.at("a.obj"));
        std::vector<std::string> names{""};
        for (const std::string& b : bodies(all, 0x96))
            for (std::size_t i = 0; i < b.size(); i += 1 + static_cast<unsigned char>(b[i])) names.push_back(b.substr(i + 1, static_cast<unsigned char>(b[i])));
        std::map<std::string, unsigned> sizes;
        for (const std::string& b : bodies(all, 0x98)) sizes[names.at(static_cast<unsigned char>(b.at(3)))] = word(b, 1);
        CB_CHECK_EQ(sizes.at("XIFU"), 4u);
        CB_CHECK_EQ(sizes.at(table), 8u);
        CB_CHECK_EQ(sizes.at(table + "B") + sizes.at(table + "E"), 0u);
    }
});

// The names 1.52c gives the same sources (and 2.0 and 4.0 the last one): an object file of ours has to link with one of theirs.
CB_TEST("front_compile.names_with_near_and_far", [] {
    const auto lacks = [](const std::string& model, const std::string& source, const std::vector<std::string>& names, Machine machine = Machine::Bits16) {
        std::vector<std::string> arguments{"/c", "a.cpp"};
        if (!model.empty()) arguments.insert(arguments.begin(), model);
        const Done d = run(arguments, {{"a.cpp", source + "\n"}}, machine);
        if (d.exit_code != 0) return d.out;
        std::string out;
        for (const std::string& n : names)
            if (!has(d.written.at("a.obj"), n)) out += n + " ";
        return out;
    };
    // a class or an enum given back: whether the function is far
    const std::string results = "struct S { int a; S(const S&); S left(int) const; }; S __far far_one(); S __near near_one(); const int __far number(); int f(S& s) { return s.left(1).a + far_one().a + near_one().a + number(); }";
    CB_CHECK_EQ(lacks("/AS", results, {"?left@S@@QBC?AU1@H@Z", "?far_one@@ZA?EUS@@XZ", "?near_one@@YA?AUS@@XZ", "?number@@ZA?BHXZ"}), "");
    CB_CHECK_EQ(lacks("/AM", results, {"?left@S@@RBC?EU1@H@Z", "?far_one@@ZA?EUS@@XZ", "?near_one@@YA?AUS@@XZ", "?number@@ZA?BHXZ"}), "");
    CB_CHECK_EQ(lacks("/AC", results, {"?left@S@@QFC?AU1@H@Z", "?far_one@@ZA?EUS@@XZ", "?near_one@@YA?AUS@@XZ", "?number@@ZA?BHXZ"}), "");
    // a conversion with a * or & written in its name is no member's call, one by a typedef is
    const std::string conversions = "typedef char* P; struct S { int a; operator const char*() const; operator int(); operator long&(); }; struct T { operator P(); }; int f(S& s, T& t) { long& l = s; P p = t; return *(const char*)s + (int)l + *p + (int)s; }";
    CB_CHECK_EQ(lacks("/AM", conversions, {"??BS@@RBAPBDXZ", "??BS@@RACHXZ", "??BS@@RAAAAJXZ", "??BT@@RACPADXZ"}), "");
    // memory from the heap the pointer can reach
    const std::string heaps = "int __near* n() { return new __near int; } int __far* f() { return new __far int; } void g(int __near* p, int __far* q) { delete p; delete q; }";
    for (const char* const model : {"/AM", "/AL"}) CB_CHECK_EQ(lacks(model, heaps, {"??2@ZAPAXI@Z", "??2@ZAPEXI@Z", "??3@ZAXPAX@Z", "??3@ZAXPEX@Z"}), "");
    // what stands behind the last * belongs to what is given back
    const std::string constant = "int* const d(); const int* volatile h(); int f() { return *d() + *h(); }";
    CB_CHECK_EQ(lacks("/AM", constant, {"?d@@ZAQAHXZ", "?h@@ZARBHXZ"}), "");
    const std::string addresses = "int* const d(); const int* volatile h(); int* const (*pd)() = d; const int* volatile (*ph)() = h;";
    CB_CHECK_EQ(lacks("", addresses, {"?d@@YAQAHXZ", "?h@@YARBHXZ"}, Machine::Bits32), "");
});

// A class is near or far as its bases, and its own pointers to tables as the class: what MFC 2.5 has its tables among the code by.
CB_TEST("front_compile.classes_near_and_far", [] {
    const std::string source = R"(
class __far F { public: virtual int f(); }; class __near N { public: virtual int f(); }; class D : public F { public: virtual int g(); };
class __near NF : public F { public: virtual int g(); int a; }; class DNF : public NF { public: virtual int h(); }; class NN : public N { public: int a; };
class __far P { public: int a; }; class __near VP : public P { public: virtual int f(); }; class __far V1 : public virtual P { public: int x; };
class __near V2 : public virtual P { public: int x; }; class M : public F, public D { public: int z; };
int F::f() { return 1; } int N::f() { return 2; } int f(D* d, DNF* n) { return d->f() + n->h(); }
char sizes[sizeof(F) == 4 && sizeof(N) == 2 && sizeof(D) == 4 && sizeof(NF) == 6 && sizeof(DNF) == 6 && sizeof(NN) == 4 && sizeof(VP) == 4 && sizeof(V1) == 8 && sizeof(V2) == 6 ? 1 : -1];
)";
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) {
        const Done d = run({"/c", model, "a.cpp"}, {{"a.cpp", source}});
        CB_CHECK_EQ(d.exit_code, 0);
        CB_CHECK(has(d.written.at("a.obj"), "PEVD@@PAVDNF@@"));
        CB_CHECK_EQ(run({"/c", model, "a.cpp"}, {{"a.cpp", "class __near N { int n; }; class __far F { int f; }; class D : public N, public F { int d; };\n"}}).exit_code, 2);
    }
});

// The offset of a far function has a location of its own (5): LINK may leave it to the loader. As 1.52c: in code only, in assembly too, and no other offset.
CB_TEST("front_compile.offsets_of_far_functions", [] {
    // (of each place that is no call: 1 an offset, 5 a far function's, 2 a segment, 3 a far pointer)
    const auto places = [](const char* model, const std::string& source) {
        const Done d = run({"/c", model, "/Gs", "/Zl", "a.c"}, {{"a.c", source}});
        CB_CHECK_EQ(d.exit_code, 0);
        std::string all;
        for (const std::string& b : bodies(records(d.written.at("a.obj")), 0x9C)) {
            for (std::size_t i = 0; i < b.size();) {
                constexpr int kNotRelative = 0x40, kByGroup = 1;
                const int first = static_cast<unsigned char>(b[i]), how = static_cast<unsigned char>(b.at(i + 2));
                if ((first & kNotRelative) != 0) all += static_cast<char>('0' + (first >> 2 & 15));
                i += how >> 4 == kByGroup ? 5 : 4;
            }
            all += ' ';
        }
        return all;
    };
    const std::string known = "typedef int (__far *Far)(int); extern int __far outside(int); extern int __near nearby(int); extern int counted;\n";
    for (const char* const model : {"/AS", "/AL"}) {
        CB_CHECK_EQ(places(model, known + "void f(Far __near *a) { a[0] = outside; }\n"), "52 ");
        CB_CHECK_EQ(places(model, known + "int __far here(int n) { return n; } void f(Far __near *a) { a[0] = here; }\n"), "52 ");
        CB_CHECK_EQ(places(model, known + "static int __far here(int n) { return n; } void f(Far __near *a) { a[0] = here; }\n"), "52 ");
        CB_CHECK_EQ(places(model, known + "void f(int (__near * __near *a)(int)) { a[0] = nearby; }\n"), "1 ");
        CB_CHECK_EQ(places(model, known + "void f(void) { __asm { mov ax, offset outside\n mov ax, offset nearby\n mov ax, seg outside } }\n"), "512 ");
        CB_CHECK_EQ(places(model, known + "Far table = outside;\n"), "3 ");
    }
});

// What the linker keeps once: a far function stands anywhere, one that makes near calls with those it calls. A far class's table stands anywhere.
CB_TEST("front_compile.where_far_functions_stand", [] {
    const auto places = [](const std::string& model) {
        const Done d = run({"/c", model, "/Gy", "/Gs", "a.cpp"}, {{"a.cpp", "class __far C { public: C(); virtual int f(); }; C::C() {} int near_one() { return 1; } int __far far_one() { return near_one(); } int (*p)(); int __far address() { p = near_one; return 1; } int __far through() { return p(); } int __far itself(int n) { return n ? itself(n - 1) : 0; }\n"}});
        CB_CHECK_EQ(d.exit_code, 0);
        std::string out;
        for (const std::string& b : bodies(records(d.written.at("a.obj")), 0xC2)) out += (b.at(1) & 15) == 1 ? "any " : "own ";
        return out;
    };
    // (the table first, then the functions; 1.52c gives each the same place, its table comes later in the file)
    CB_CHECK_EQ(places("/AS"), "any own own own any own any ");
    CB_CHECK_EQ(places("/AL"), "any any any any any any any ");
});

// The near routines of the library stand in _TEXT: code in another segment calls the far ones, whatever the model.
CB_TEST("front_compile.routines_of_the_library_for_code_in_segments", [] {
    const auto calls = [](const std::vector<std::string>& more, const std::string& before) {
        std::vector<std::string> arguments{"/c", "/AS", "a.c"};
        arguments.insert(arguments.end(), more.begin(), more.end());
        const Done d = run(arguments, {{"a.c", before + "long l; int _far f(void) { char b[300]; l = l * l; b[1] = 1; return b[1]; }\n"}});
        if (d.exit_code != 0) return d.out;
        const auto& made = d.written.at("a.obj");
        std::string out;
        for (const char* const name : {"__aNchkstk", "__aNlmul", "__aFchkstk", "__aFlmul"})
            if (has(made, name)) out += std::string(name) + " ";
        return out;
    };
    CB_CHECK_EQ(calls({}, ""), "__aNchkstk __aNlmul ");
    CB_CHECK_EQ(calls({}, "#pragma code_seg(\"OTHER\")\n"), "__aFchkstk __aFlmul ");
    CB_CHECK_EQ(calls({}, "int _far f(void);\n#pragma alloc_text(OTHER, f)\n"), "__aFchkstk __aFlmul ");
    CB_CHECK_EQ(calls({"/NTOTHER"}, ""), "__aFchkstk __aFlmul ");
    CB_CHECK_EQ(calls({"/NF"}, "#pragma code_seg(\"OTHER\")\n"), "__aNchkstk __aNlmul ");       // (a module rebuilt keeps its code)
});

// What is changed before a longjmp has to be there after it: both numbers are written to the frame. Rebuilt modules (/NF) say which function it is.
CB_TEST("front_compile.variables_of_a_function_that_calls_setjmp", [] {
    const auto writes = [](const std::string& call, const std::string& more, const std::string& before = "") {
        const std::string text = before + "extern int at[9]; int _cdecl " + call + "(int *); void fall(void); int f(void) { int kept = 0x1234; if (" + call + "(at) == 0) { kept = 0x2345; fall(); } return kept; }\n";
        std::vector<std::string> arguments{"/c", "/AS", "/Ox", "a.c"};
        if (!more.empty()) arguments.insert(arguments.end() - 1, more);
        const Done d = run(arguments, {{"a.c", text}});
        CB_CHECK_EQ(d.exit_code, 0);
        const std::string code = bodies(records(d.written.at("a.obj")), 0xA0).at(0);
        const auto stored = [&](const std::string& number) {
            const std::size_t at = code.find(number);
            return at != std::string::npos && at >= 3 && code[at - 3] == '\xC7' && code[at - 2] == '\x46';     // mov word ptr [bp+..], number
        };
        return stored("\x34\x12") && stored("\x45\x23");
    };
    for (const char* const call : {"setjmp", "_setjmp", "Catch"}) {
        CB_CHECK(writes(call, ""));
        CB_CHECK(writes(call, "/NF"));
    }
    CB_CHECK(!writes("other", "") && !writes("other", "/NF"));
    CB_CHECK(writes("sub_14_02DA", "/NF", "#pragma returns_twice(sub_14_02DA)\n"));
    CB_CHECK(!writes("sub_14_02DA", "", "#pragma returns_twice(sub_14_02DA)\n"));     // (no pragma of Microsoft's)
});

CB_TEST("front_compile.what_microsoft_c_8_does_not_have", [] {
    for (const char* text : {"__int64 a;", "_declspec(dllimport) int a;", "int __declspec(dllexport) f(void) { return 1; }", "int a = 1i64;", "long a = 4294967296;"})
        CB_CHECK(run({"/c", "a.c"}, {{"a.c", std::string(text) + "\n"}}).exit_code != 0);
    // (types the headers of rebuilt modules declare, which nothing uses)
    CB_CHECK_EQ(run({"/c", "a.c"}, {{"a.c", "typedef unsigned long long uint8; int f(void) { return 1; }\n"}}).exit_code, 0);
});

CB_TEST("front_compile.an_object_file_of_32_bits", [] {
    const Done d = run({"/c", "a.c"}, {{"a.c", "int given = 5; int *at = &given; char open[100];\n"}}, Machine::Bits32);
    CB_CHECK_EQ(d.exit_code, 0);
    const Bytes& b = d.written.at("a.obj");
    CB_CHECK(b.size() > 20);
    CB_CHECK_EQ(b[0] + b[1] * 256, 0x14C);
    const std::string s(b.begin(), b.end());
    for (const char* name : {".data", "_given", "_at", "_open"}) CB_CHECK(s.find(name) != std::string::npos);
});

// /NF: 32-bit code in OMF.
CB_TEST("front_compile.an_omf_file_of_32_bits", [] {
    const std::map<std::string, std::string> files = {{"a.c", "int __based(__segname(\"ELSEWHERE\")) x = 5;\nint *p = &x;\n"}};
    const Done made = run({"/c", "/NF", "a.c"}, files, Machine::Bits32);
    CB_CHECK_EQ(made.exit_code, 0);
    const Bytes& object = made.written.at("a.obj");
    CB_CHECK_EQ(int(object.at(0)), 0x80);
    CB_CHECK(std::string(object.begin(), object.end()).find("ELSEWHERE") != std::string::npos);
    CB_CHECK(run({"/c", "a.c"}, files, Machine::Bits32).exit_code != 0);       // (Visual C++ 2.0 has no __segname)
});

namespace {
// An OMF file's own segments, those the source names, as "NAME CLASS size"; behind "| " what stands in DGROUP; then the names of variables with their places.
std::string named_segments(const Bytes& object) {
    std::vector<std::string> names{""}, segments{""};
    std::string made, group, publics;
    for (const Record& r : records(object)) {
        std::size_t at = 0;
        const auto byte = [&] { return static_cast<std::size_t>(static_cast<unsigned char>(r.body.at(at++))); };
        const auto word = [&] { const std::size_t low = byte(); return low + 256 * byte(); };
        const auto text = [&] { const std::size_t size = byte(); at += size; return r.body.substr(at - size, size); };
        if (r.kind == 0x96) {
            while (at < r.body.size()) names.push_back(text());
        } else if (r.kind == 0x98) {
            ++at;
            const std::size_t size = word();
            const std::string name = names.at(byte()), class_name = names.at(byte());
            segments.push_back(name);
            if (segments.size() > 5) made += name + " " + class_name + " " + std::to_string(size) + ", ";      // (behind the code and the three of DGROUP)
        } else if (r.kind == 0x9A) {
            for (at = 1; at < r.body.size();) {
                ++at;
                group += " " + segments.at(byte());
            }
        } else if (r.kind == 0x90) {
            ++at;
            const std::string& in = segments.at(byte());
            while (at < r.body.size()) {
                const std::string name = text();
                publics += " " + name + "=" + in + ":" + std::to_string(word());
                ++at;
            }
        }
    }
    return made + "|" + group + " |" + publics;
}
}  // namespace

// All of it is as Visual C++ 1.52c has it, the order of the segments too.
CB_TEST("front_compile.a_segment_has_the_class_a_pragma_gives_it", [] {
    const auto of = [](const std::string& source, const std::vector<std::string>& more = {"/AM"}) {
        std::vector<std::string> arguments{"/c", "/nologo", "/G2", "/f-", "/Ox"};
        arguments.insert(arguments.end(), more.begin(), more.end());
        arguments.push_back("a.c");
        const Done d = run(arguments, {{"a.c", source}});
        std::string out = d.out.starts_with("a.c\n") ? d.out.substr(4) : d.out;
        if (const auto at = d.written.find("a.obj"); at != d.written.end()) out += named_segments(at->second);
        return out;
    };
    const std::string x = "#pragma data_seg(\"X\", \"MCODE\")\n", end = "#pragma data_seg()\n", in_x = "__based(__segname(\"X\")) ";
    const std::string group = "| CONST _BSS _DATA |";
    for (const char* model : {"/AS", "/AM", "/AL"}) {
        CB_CHECK_EQ(of(x + end + "const char " + in_x + "t[] = \"hello\";\n", {model}), "X MCODE 6, " + group + " _t=X:0");
        CB_CHECK_EQ(of(x + end + "char " + in_x + "t[] = \"hello\"; char " + in_x + "u[] = \"world!\"; static int " + in_x + "q = 3; int *p(void) { return (int *)&q; }\n", {model}).substr(0, 43),
                    "X MCODE 16, | CONST _BSS _DATA | _t=X:0 _u=");
    }
    // Named and not used; the object is not based on it and stands in it all the same; both.
    CB_CHECK_EQ(of(x + end + "int v = 1;\n"), "X MCODE 0, " + group + " _v=_DATA:0");
    CB_CHECK_EQ(of("#pragma data_seg(\"X\")\n" + end), "X FAR_DATA 0, " + group);
    CB_CHECK_EQ(of(x + "int v = 1;\n" + end), "X MCODE 2, " + group + " _v=X:0");
    CB_CHECK_EQ(of(x + "int v = 1;\n" + end + "int " + in_x + "w = 2;\n"), "X MCODE 4, " + group + " _v=X:0 _w=X:2");
    // The class may come after the segment's first object. Without one it is as ever.
    CB_CHECK_EQ(of("int " + in_x + "w = 2;\n" + x + end), "X MCODE 2, " + group + " _w=X:0");
    CB_CHECK_EQ(of("#pragma data_seg(\"X\")\nint v = 1;\n" + x + end), "X MCODE 2, " + group + " _v=X:0");
    CB_CHECK_EQ(of("int " + in_x + "w = 2;\n"), "X FAR_DATA 2, " + group + " _w=X:0");
    // The first class holds.
    const std::string kept = "warning C4613: 'X' : class of segment cannot be changed\n";
    CB_CHECK_EQ(of(x + x + "#pragma data_seg(\"X\", \"mcode\")\n" + end), "a.c(3) : " + kept + "X MCODE 0, " + group);
    CB_CHECK_EQ(of("#pragma data_seg(\"X\", \"\")\n" + x + end), "a.c(2) : " + kept + "X FAR_DATA 0, " + group);
    CB_CHECK_EQ(of("#pragma data_seg(\"_DATA\", \"MCODE\")\nint v = 1;\n"), "a.c(1) : warning C4613: '_DATA' : class of segment cannot be changed\n" + group + " _v=_DATA:0");
    // Data: the last named first; then far data, then code.
    CB_CHECK_EQ(of("#pragma data_seg(\"SB\", \"CB\")\n#pragma data_seg(\"SA\", \"CA\")\n" + end + "int " + in_x + "w = 1;\n"), "X FAR_DATA 2, SA CA 0, SB CB 0, " + group + " _w=X:0");
    CB_CHECK_EQ(of("char _far fa = 1;\n#pragma code_seg(\"KA\")\nint f(void) { return 1; }\n#pragma code_seg(\"KB\", \"KC\")\n#pragma code_seg(\"KA\", \"KD\")\nint " + in_x + "w = 1;\n"), "X FAR_DATA 2, A5_DATA FAR_DATA 1, KA KD 4, KB KC 0, " + group + " _fa=A5_DATA:0 _f=KA:0 _w=X:0");
    CB_CHECK_EQ(of("#pragma code_seg(\"KA\", \"KD\")\nint f(void) { return 1; }\n#pragma code_seg(\"KB\")\n"), "KA KD 4, KB CODE 0, " + group + " _f=KA:0");
    CB_CHECK_EQ(of("#pragma data_seg(\"X\" \"Y\", \"C\" \"D\", \"E\")\n"), "a.c(1) : warning C4095: expected ')'; found ','\nXY CD 0, " + group);
    for (const char* bad : {"\"X\", MCODE", "\"X\",", "X"}) CB_CHECK_EQ(of("#pragma data_seg(" + std::string(bad) + ")\n"), "a.c(1) : warning C4612: bad #pragma syntax, pragma ignored\n" + group);
    CB_CHECK(of("#pragma code_seg(\"X\")\n" + x).find("a.c(2) : error C2194: 'X' : is a text segment") != std::string::npos);
    CB_CHECK(of(x + "#pragma code_seg(\"X\")\n").find("a.c(2) : error C2195: 'X' : is a data segment") != std::string::npos);
    // (in a module that is rebuilt the segments stand as the source names them)
    CB_CHECK_EQ(of("#pragma data_seg(\"SB\", \"CB\")\n#pragma data_seg(\"SA\", \"CA\")\n" + end, {"/AM", "/NF"}), "SB CB 0, SA CA 0, " + group);
});

CB_TEST("front_compile.what_is_wrong_is_said", [] {
    const Done bad = run({"/c", "a.c"}, {{"a.c", "int f(void) { return x; }\n"}});
    CB_CHECK_EQ(bad.exit_code, 2);
    CB_CHECK(bad.written.empty());
    CB_CHECK(bad.out.find("a.c(1) : error C2065") != std::string::npos);
    CB_CHECK_EQ(run({"/c", "none.c"}, {}).exit_code, 2);
    // Code that no generator makes is an error, never left out in silence.
    const Done refused = run({"/c", "a.c"}, {{"a.c", "int f(void) { return 1; }\n"}}, Machine::Bits32);
    CB_CHECK_EQ(refused.exit_code, 2);
    CB_CHECK(refused.written.empty());
});

// ... and with what a debugger is told: an offset of 32 bits and its segment are one place there (location 11), whose frame is its target's.
CB_TEST("front_compile.what_a_debugger_is_told_in_an_omf_file_of_32_bits", [] {
    const std::string source = "struct pair { int a, b; } given = {5, 6};\nstatic int seen = 7;\n";
    const auto made = [&](std::vector<std::string> switches) {
        switches.insert(switches.end(), {"/c", "a.c"});
        const Done d = run(switches, {{"a.c", source}}, Machine::Bits32);
        CB_CHECK_EQ(d.out, std::string("a.c\n"));
        return d.written.at("a.obj");
    };
    const std::vector<Record> told = records(made({"/NF", "/Z7"}));
    for (const Record& r : told) CB_CHECK(r.kind > 0);
    CB_CHECK(has(told, 0x88, "\1CV") && has(told, 0x96, "$$SYMBOLS") && has(told, 0x96, "$$TYPES"));
    std::vector<std::string> places;        // the fixups behind the data of the segments that no other module adds to
    char symbols = 0, types = 0, segment = 0;
    for (const Record& r : told) {
        if (r.kind == 0x99) {
            ++segment;
            if (r.body.at(0) == 0x21) (symbols == 0 ? symbols : types) = segment;
        }
    }
    for (std::size_t i = 0; i + 1 < told.size(); ++i)
        if (told[i].kind == 0xA1 && told[i].body.at(0) == symbols && told[i + 1].kind == 0x9D) places.push_back(told[i + 1].body);
    CB_CHECK_EQ(places.size(), 1u);
    CB_CHECK_EQ(places.at(0).size(), 8u);       // (given, seen)
    for (std::size_t at = 0; at < places.at(0).size(); at += 4) {
        CB_CHECK_EQ(int(static_cast<unsigned char>(places[0].at(at)) & 0xFC), 0xEC);
        CB_CHECK_EQ(int(places[0].at(at + 2)), 0x54);
    }
    CB_CHECK(!debug_records(told, symbols).empty() && !debug_records(told, types).empty());
    // (the same is said in COFF, but for the places)
    const Bytes coff = made({"/Z7"});
    CB_CHECK(std::string(coff.begin(), coff.end()).find(".debug$S") != std::string::npos);
});

// What changes the code and is not known is refused, not passed over.
CB_TEST("front_compile.switches_and_pragmas_it_does_not_know_are_refused", [] {
    const auto source = [](const std::string& text) { return std::map<std::string, std::string>{{"a.c", text}, {"a.cpp", text}}; };
    for (const char* o : {"/Gh", "/NDX", "/Zr", "/Zc", "/Oq", "/Ashd", "/H8"}) {
        const Done d = run({"/c", o, "a.c"}, source("int a = 1;\n"));
        CB_CHECK_EQ(d.exit_code, 2);
        CB_CHECK(d.written.empty());
        CB_CHECK(d.out.find("not compiled: the switch '" + std::string(o) + "'") != std::string::npos);
    }
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma check_pointer(on)\nint a = 1;\n")).exit_code, 2);
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma check_pointer(off)\n#pragma page(1)\nint a = 1;\n")).out, "a.c\n");
    CB_CHECK_EQ(run({"/c", "a.cpp"}, source("#pragma vtordisp(perhaps)\nint a = 1;\n"), Machine::Bits32).exit_code, 2);
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma nothing_known(1)\nint a = 1;\n")).out, "a.c\na.c(1) : warning C4068: unknown pragma\n");
    // a rule of how a function is called that is not understood: what uses the function is refused, and nothing else
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma aux f nonsense [ax];\nint f(int);\nint a = 1;\n")).out, "a.c\n");
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma aux [ax];\nint a = 1;\n")).exit_code, 2);      // (of which function?)
});

// (measured with Visual C++ 1.52c, 2.0 and 4.0)
// Exactly the switches of the compiler: 16 and 32 bits have their own.
CB_TEST("front_compile.switches_of_each_machine", [] {
    const auto taken = [](const std::string& s, Machine m) { return run({"/Zs", s, "a.c"}, {{"a.c", "int a;"}}, m).exit_code == 0; };
    for (const char* s : {"/Zip1", "/Oxs", "/Ob2g", "/Op-", "/Ow", "/Zp2", "/vmb", "/nologo", "/W3", "/H", "/MD"}) CB_CHECK(taken(s, Machine::Bits16) == (std::string(s) != "/H") && taken(s, Machine::Bits32) == (std::string(s) != "/H"));
    for (const char* s : {"/Gws", "/G2s", "/GEf", "/AMw", "/Oq-", "/FPi87", "/Lr", "/OV3", "/Zp8"}) CB_CHECK(!taken(s, Machine::Bits32) || std::string(s) == "/Zp8");
    for (const char* s : {"/GB", "/GX", "/GR-", "/MTd", "/Gs4096", "/FAcs", "/Zp8"}) CB_CHECK(!taken(s, Machine::Bits16) && taken(s, Machine::Bits32));
    for (const char* s : {"/Q", "/ZiZ7", "/Ox-", "/O3", "/G6", "/J-", "/Zz", "/nologox", "/Yz", "/Fz", "/wd4100"}) CB_CHECK(!taken(s, Machine::Bits16) && !taken(s, Machine::Bits32));
    CB_CHECK(run({"/Zs", "/W7", "a.c"}, {{"a.c", "int a;"}}).out.find("D4014") != std::string::npos);
    CB_CHECK(run({"/c", "/Foq.obj", "a.c", "b.c"}, {{"a.c", ""}, {"b.c", ""}}).out.find("D2036") != std::string::npos);
    CB_CHECK(run({"/EP", "/u", "/DQ", "a.c"}, {{"a.c", "_MSC_VER Q __LINE__"}}).out.find("_MSC_VER 1 1") != std::string::npos);
    CB_CHECK(run({"/EP", "/u", "/MT", "/D", "Q", "a.cpp"}, {{"a.cpp", "_MT Q __cplusplus"}}).out.find("_MT 1 1") != std::string::npos);
});

// A program for a debugger is the same program: with 32 bits /Zd and /Z7 change no byte of the code, whichever generator makes it.
CB_TEST("front_compile.debug_information_changes_no_code", [] {
    const char* const source =
        "int g(int); int h(int *);\n"
        "int sum(int *p, int n) {\n    int s = 0, i;\n    for (i = 0; i < n; i++)\n        s += p[i];\n    return s;\n}\n"
        "int two(int a, int b) {\n    int x = g(a), y;\n    h(&y);\n    if (x > b)\n        x = g(x) * y;\n    return x + y;\n}\n"
        "int big(int a) {\n    char buf[5000];\n    int k = g(a);\n    h((int *)buf);\n    return buf[k];\n}\n"
        "double real(double d, float e) {\n    double t = d * e;\n    g(1);\n    return t + d;\n}\n";
    struct Text {
        std::string code;
        std::size_t lines = 0;
    };
    const auto made = [&](const char* optimized, const char* told) {
        const Bytes b = run({"/c", optimized, told, "a.c"}, {{"a.c", source}}, Machine::Bits32, true).written.at("a.obj");
        const auto number = [&](std::size_t at, int size) {
            std::size_t v = 0;
            while (size-- > 0) v = v << 8 | b.at(at + static_cast<std::size_t>(size));
            return v;
        };
        std::vector<Text> all;
        for (std::size_t i = 0; i < number(2, 2); ++i) {
            const std::size_t s = 20 + 40 * i, size = number(s + 16, 4), at = number(s + 20, 4);
            if (std::string(b.begin() + static_cast<std::ptrdiff_t>(s), b.begin() + static_cast<std::ptrdiff_t>(s + 5)) != ".text" || size == 0) continue;
            all.push_back({std::string(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + size)), number(s + 34, 2)});
        }
        return all;
    };
    for (const char* o : {"/O1", "/O2", "/Ox", "/Od"}) {
        const std::vector<Text> plain = made(o, "/W3");
        CB_CHECK(!plain.empty());
        for (const char* told : {"/Zd", "/Z7"}) {
            const std::vector<Text> with = made(o, told);
            CB_CHECK_EQ(with.size(), plain.size());
            for (std::size_t i = 0; i < std::min(with.size(), plain.size()); ++i) CB_CHECK(with[i].code == plain[i].code && with[i].lines >= 4);      // (the function, and more than one of its lines)
        }
        for (const Text& t : plain) CB_CHECK_EQ(t.lines, 0u);
    }
});

// .debug$F: one record for each function that has no EBP as its frame, and for each part of a __try that the library calls. (The numbers of the
// functions whose code is Microsoft's own are those of Visual C++ 2.0.)
CB_TEST("front_compile.frames_without_ebp_are_told", [] {
    const char* const source =
        "int g(int); int h(int *);\n"
        "int one(int a) { return a + 1; }\n"
        "int __stdcall two(int a, char b) { return g(a) + b; }\n"
        "int __fastcall three(int a, int b, int c) { return g(a) + g(b) * c; }\n"
        "int four(int a) { int b[3000]; h(b); return b[a]; }\n"
        "int five(int a) { int x[4]; int i; for (i = 0; i < 4; i++) x[i] = g(a + i); return x[a & 3]; }\n"
        "int six(int a) { __try { a = g(a); } __except (1) { a = 0; } return a; }\n"
        "int seven(int a) { __try { a = g(a); } __finally { g(1); } return a; }\n";
    struct Record {
        std::size_t begin, size, locals, parameters, prolog, flags;
        bool operator==(const Record&) const = default;
    };
    const auto records = [&](std::vector<std::string> switches, std::size_t* sections) {
        switches.insert(switches.end(), {"/c", "/w", "a.c"});
        const Bytes b = run(switches, {{"a.c", source}}, Machine::Bits32, true).written.at("a.obj");
        const auto number = [&](std::size_t at, int size) {
            std::size_t v = 0;
            while (size-- > 0) v = v << 8 | b.at(at + static_cast<std::size_t>(size));
            return v;
        };
        std::vector<Record> all;
        *sections = 0;
        for (std::size_t i = 0; i < number(2, 2); ++i) {
            const std::size_t s = 20 + 40 * i, size = number(s + 16, 4), at = number(s + 20, 4), references = number(s + 24, 4);
            if (std::string(b.begin() + static_cast<std::ptrdiff_t>(s), b.begin() + static_cast<std::ptrdiff_t>(s + 8)) != ".debug$F") continue;
            ++*sections;
            CB_CHECK_EQ(number(s + 32, 2), size / 16);
            for (std::size_t r = 0; r * 16 < size; ++r) {
                CB_CHECK_EQ(number(references + 10 * r, 4), r * 16);
                CB_CHECK_EQ(number(references + 10 * r + 8, 2), 7u);       // (from where the program begins in memory)
                const std::size_t p = at + 16 * r;
                all.push_back({number(p, 4), number(p + 4, 4), number(p + 8, 4), number(p + 12, 2), number(p + 14, 1), number(p + 15, 1)});
            }
        }
        return all;
    };
    std::size_t sections = 0;
    const std::vector<Record> fast = records({"/O2"}, &sections);
    CB_CHECK_EQ(sections, 7u);      // (each function is a common section, and its records go with it)
    CB_CHECK_EQ(fast.size(), 7u);
    CB_CHECK(fast.at(0) == (Record{0, 6, 0, 1, 0, 0}));
    CB_CHECK(fast.at(1) == (Record{0, 0x17, 0, 2, 0, 0}));
    CB_CHECK(fast.at(2) == (Record{0, 0x24, 0, 1, 2, 2}));
    CB_CHECK(fast.at(3) == (Record{0, 0x29, 3000, 1, 10, 0}));
    CB_CHECK(fast.at(4) == (Record{0, 0x2E, 4, 1, 5, 2}));
    for (const std::size_t part : {5, 6}) CB_CHECK(fast.at(part).begin > 0 && fast.at(part).size > 0 && fast.at(part).flags == 8);
    // One section for all without /Gy, and a function's size with what fills it up.
    const std::vector<Record> together = records({"/Ox"}, &sections);
    CB_CHECK_EQ(sections, 1u);
    CB_CHECK_EQ(together.size(), 7u);
    CB_CHECK(together.at(0) == (Record{0, 0x10, 0, 1, 0, 0}));
    // With EBP there are only the parts of __try.
    CB_CHECK_EQ(records({"/Od"}, &sections).size(), 2u);
    CB_CHECK_EQ(records({"/O2", "/Oy-"}, &sections).size(), 2u);
});

// (measured with Visual C++ 1.10, 2.0, 2.1 and 4.0)
CB_TEST("front_compile.version_of_visual_c", [] {
    const auto said = [](std::vector<std::string> switches, const char* text) {
        switches.insert(switches.end(), {"/EP", "a.cpp"});
        return run(switches, {{"a.cpp", text}}, Machine::Bits32).out;
    };
    const char* const names = "=_MSC_VER _INTEGRAL_MAX_BITS _CPPUNWIND _CPPRTTI=";
    CB_CHECK(said({}, names).find("=900 64 _CPPUNWIND _CPPRTTI=") != std::string::npos);
    CB_CHECK(said({"/GX", "/GR", "/vc40"}, names).find("=1000 64 1 1=") != std::string::npos);
    for (const char* s : {"/vc20", "/vc21"}) {
        const std::string out = said({s, "/GX", "/GR"}, names);
        CB_CHECK(out.find("=900 64 1 _CPPRTTI=") != std::string::npos);
        CB_CHECK(out.find("D4002 : ignoring unknown option '/GR'") != std::string::npos && out.find("'/GX'") == std::string::npos);
    }
    const std::string first = said({"/vc11", "/GX"}, names);
    CB_CHECK(first.find("=800 _INTEGRAL_MAX_BITS _CPPUNWIND _CPPRTTI=") != std::string::npos && first.find("ignoring unknown option '/GX'") != std::string::npos);
    for (const char* s : {"/vc", "/vc15", "/vc50", "/vc4.0"}) CB_CHECK_EQ(run({"/Zs", s, "a.c"}, {{"a.c", "int a;"}}, Machine::Bits32).exit_code, 2);
    for (const auto& [s, code] : {std::pair{"/vc11", 2}, {"/vc20", 0}, {"/vc40", 0}}) CB_CHECK_EQ(run({"/Zs", s, "a.c"}, {{"a.c", "__int64 a;"}}, Machine::Bits32).exit_code, code);
    CB_CHECK_EQ(run({"/Zs", "/vc11", "/NF", "a.c"}, {{"a.c", "__int64 a;"}}, Machine::Bits32).exit_code, 0);
    CB_CHECK_EQ(run({"/Zs", "/vc20", "a.c"}, {{"a.c", "int a;"}}, Machine::Bits16).exit_code, 2);
});

CB_TEST("front_compile.what_asks_for_optimization", [] {
    // Which switches give the linker each function by itself; a rebuild keeps them together.
    // /O1 and /O2 make one of equal texts as well.
    const auto apart = [](const char* o) { return Target::of_switches(o, Machine::Bits32).functions_apart; };
    const auto pools = [](const char* o, Machine m) { return Target::of_switches(o, m).pools_texts; };
    CB_CHECK(pools("/O1", Machine::Bits32) && pools("/O2", Machine::Bits32) && pools("/Gf", Machine::Bits16));
    CB_CHECK(!pools("/Ox", Machine::Bits32) && !pools("/Gy", Machine::Bits32) && !pools("/O2 /Od", Machine::Bits32) && !pools("/NF /O2", Machine::Bits32));
    const auto joins = [](const char* o) { return Target::of_switches(o, Machine::Bits16).joins_texts; };
    CB_CHECK(joins("/Gf") && joins("/NF /Ox") && !joins("/Ox"));
    for (const char* o : {"/Gy", "/O1", "/O2", "/Od /O1", "/O2 /Gy /Od", "/NF /Gy"}) CB_CHECK(apart(o));
    for (const char* o : {"/Ox", "/Og", "/Od", "/O1 /Od", "/NF /O1", "/O2 /NF"}) CB_CHECK(!apart(o));
    const auto optimizes = [](const char* o, Machine m) { return Target::of_switches(o, m).optimizes; };
    for (const char* o : {"", "/G2", "/Op", "/Od /Os", "/Os /Od", "/Ox /Od", "/Od /Oe"}) CB_CHECK(!optimizes(o, Machine::Bits16));
    for (const char* o : {"/Os", "/Ot", "/Oi", "/Oe", "/Ox", "/Oxs", "/Od /Ox"}) CB_CHECK(optimizes(o, Machine::Bits16));
    for (const char* o : {"", "/Os", "/Ot", "/Oi", "/Oy", "/Ob1", "/Od", "/Od /Ot"}) CB_CHECK(!optimizes(o, Machine::Bits32));
    for (const char* o : {"/Og", "/O1", "/O2", "/Ox", "/Od /O2", "/Od /Og"}) CB_CHECK(optimizes(o, Machine::Bits32));
});

CB_TEST("front_compile.memory_models_by_their_letters", [] {
    const auto model = [](const char* o) { return Target::of_switches(o, Machine::Bits16); };
    CB_CHECK(model("/Asnd").model == Model::Small && model("/Alnd").model == Model::Medium && model("/Asfd").model == Model::Compact && model("/Alhd").model == Model::Huge);
    CB_CHECK(model("/Alfw").model == Model::Large && model("/Alfw").stack_is_elsewhere);
    CB_CHECK(model("/Alnu").loads_ds);
    const std::string macros = "#ifdef _WINDLL\n1\n#elif defined(_WINDOWS)\n2\n#endif\n";
    const auto preprocessed = [&](const char* o) { return run({"/EP", o, "a.c"}, {{"a.c", macros}}).out; };
    CB_CHECK(preprocessed("/GD").find('1') != std::string::npos);
    for (const char* o : {"/GA", "/Gw", "/GW"}) CB_CHECK(preprocessed(o).find('2') != std::string::npos);
    CB_CHECK(preprocessed("/GEf").find('2') == std::string::npos);
});

// (measured with Visual C++ 1.52c, 2.0 and 4.0; winnt.h asks for _INTEGRAL_MAX_BITS before it uses __int64)
CB_TEST("front_compile.macros_that_are_there_already", [] {
    const auto is_defined = [](const char* name, const std::vector<std::string>& switches, Machine m) {
        std::vector<std::string> all{"/EP"};
        all.insert(all.end(), switches.begin(), switches.end());
        all.emplace_back("a.c");
        return run(all, {{"a.c", "#ifdef " + std::string(name) + "\nyes\n#endif\n"}}, m).out.find("yes") != std::string::npos;
    };
    CB_CHECK(is_defined("_INTEGRAL_MAX_BITS", {}, Machine::Bits32) && !is_defined("_INTEGRAL_MAX_BITS", {}, Machine::Bits16));
    CB_CHECK(is_defined("M_I86TM", {"/AT"}, Machine::Bits16) && is_defined("M_I86SM", {"/AT"}, Machine::Bits16));
    CB_CHECK(is_defined("_M_I86SM", {"/AT", "/Za"}, Machine::Bits16) && !is_defined("M_I86SM", {"/AT", "/Za"}, Machine::Bits16));
    CB_CHECK(!is_defined("M_I86TM", {}, Machine::Bits16));
});

// A static or inline function nobody names is left out; one named by a function that is left out, or by itself, is not.
CB_TEST("front_compile.unused_static_functions", [] {
    const std::string source = "extern int ext(int);\nstatic int alone(int a) { return ext(a); }\nstatic int sized(int a) { return ext(a + 1); }\n"
                               "static int self(int a) { return a ? self(a - 1) : 2; }\nstatic int leaf(int a) { return ext(a); }\nstatic int over(int a) { return leaf(a); }\n"
                               "static int never(int a) { return ext(a); }\nstatic int tabled(int a) { return ext(a); }\nint (*table[])(int) = { tabled };\n"
                               "__inline int in_place(int a) { return ext(a); }\nint main() { if (0) never(1); return sizeof(sized(1)); }\n";
    const Done made = run({"/c", "/W4", "/Zi", "a.c"}, {{"a.c", source}});
    CB_CHECK_EQ(made.exit_code, 0);
    const auto removed = [&](const std::string& name) { return made.out.find("'" + name + "' : unreferenced") != std::string::npos; };
    CB_CHECK(removed("alone") && removed("sized") && removed("over") && removed("in_place"));
    CB_CHECK(made.out.find("a.c(12) : warning C4505: 'alone'") != std::string::npos);
    CB_CHECK(!removed("self") && !removed("leaf") && !removed("never") && !removed("tabled") && !removed("main"));
});

// An inline function that nobody calls is in the object when it is declared extern somewhere. Each line and its answer are measured with 1.52c, 2.0 and 4.0.
CB_TEST("front_compile.extern_inline_functions_stay", [] {
    const auto check = [](const std::string& file, const std::string& source, const std::string& stay, const std::string& go) {
        for (const char* const how : {"/Od", "/Ox"}) {
            const Done made = run({"/c", how, file}, {{file, source}}, Machine::Bits32, true);
            CB_CHECK_EQ(made.exit_code, 0);
            if (made.exit_code != 0) continue;
            const Bytes& b = made.written.begin()->second;
            const std::string names(b.begin(), b.end());
            for (const char c : stay) CB_CHECK_EQ(std::string(1, c) + (names.find(std::string("function_") + c) != std::string::npos ? " stays" : " goes"), std::string(1, c) + " stays");
            for (const char c : go) CB_CHECK_EQ(std::string(1, c) + (names.find(std::string("function_") + c) != std::string::npos ? " stays" : " goes"), std::string(1, c) + " goes");
        }
    };
    check("a.c",
          "extern int v;\n"
          "__inline int function_a(void) { return v + 1; }\n"
          "extern __inline int function_b(void) { return v + 2; }\n"
          "extern int function_c(void); __inline int function_c(void) { return v + 3; }\n"
          "__inline int function_d(void) { return v + 4; } extern int function_d(void);\n"
          "int function_e(void); __inline int function_e(void) { return v + 5; }\n"
          "static int function_f(void); extern __inline int function_f(void) { return v + 6; }\n"
          "__inline int function_g(void) { return v + 7; }\n"
          "void main_one(void) { extern int function_g(void); extern int function_h(void); int function_i(void); v = 1; }\n"
          "__inline int function_h(void) { return v + 8; }\n"
          "__inline int function_i(void) { return v + 9; }\n",
          "bcdh", "aefgi");
    check("a.cpp",
          "extern int v;\n"
          "extern \"C\" inline int function_a() { return v + 1; }\n"
          "extern \"C\" int function_b(); inline int function_b() { return v + 2; }\n"
          "extern \"C\" { int function_c(); } inline int function_c() { return v + 3; }\n"
          "extern \"C\" { extern inline int function_d() { return v + 4; } }\n"
          "inline int function_e() { return v + 5; } extern \"C++\" int function_e();\n"
          "extern \"C\" static inline int function_f() { return v + 6; }\n"
          "void main_one() { extern int function_g(); v = 1; }\n"
          "inline int function_g() { return v + 7; }\n"
          "struct S { friend inline int function_h(S&) { return v; } friend inline int function_i(S&) { return v; } }; extern int function_h(S&);\n"
          "extern inline int function_j() { static int n; return ++n; }\n",
          "bdehj", "acfgi");
});

// (Microsoft's compilers do not take it either.)
CB_TEST("front_compile.a_static_function_is_not_exported", [] {
    CB_CHECK(run({"/c", "a.c"}, {{"a.c", "static int __export f() { return 1; }"}}).out.find("C2201") != std::string::npos);
    CB_CHECK(run({"/c", "a.c"}, {{"a.c", "static int __declspec(dllexport) f() { return 1; }"}}, Machine::Bits32).out.find("C2201") != std::string::npos);
    CB_CHECK_EQ(run({"/c", "a.c"}, {{"a.c", "int __export f() { return 1; }"}}).exit_code, 0);
});

// Data stays whether it is used or not; what only a function that is left out names stays, its strings do not.
CB_TEST("front_compile.unused_static_data", [] {
    const std::string source = "extern int ext(int);\nstatic int unused = 0x3344;\nstatic int inside = 0x5566;\nstatic char text[] = \"KEPT\";\n"
                               "static int dead() { static int own = 0x7788; ext((int)\"GONE\"); return own + inside; }\nint main() { return 0; }\n";
    const auto holds = [&](const char* file, const std::string& s) {
        const Done made = run({"/c", file}, {{"a.c", source}});
        const auto at = made.written.find("a.obj");
        return at != made.written.end() && std::string(at->second.begin(), at->second.end()).find(s) != std::string::npos;
    };
    CB_CHECK(holds("a.c", "\x44\x33") && holds("a.c", "\x66\x55") && holds("a.c", "\x88\x77") && holds("a.c", "KEPT") && !holds("a.c", "GONE"));
});

// What a cast makes larger is no place, nor a cast of a cast that is smaller; the others are in programs16/casts_as_places.c.
CB_TEST("front_compile.a_cast_is_a_place_when_it_is_no_larger", [] {
    const auto takes = [](const char* text, Machine machine) { return run({"/c", "a.c"}, {{"a.c", "int i; long l; char c; char *p; void f(void) { " + std::string(text) + " }"}}, machine).out.find("error") == std::string::npos; };
    CB_CHECK(takes("(char)i = 5; (int)l = 1; (int)i = 2; (long *)p += 1; *(&(int)l) = 3;", Machine::Bits16));
    for (const char* wrong : {"(int)c = 5;", "(long)i = 5;", "(unsigned)(char)i = 7;", "*(&(long)i) = 3;", "(char)(i + 1) = 2;"}) CB_CHECK(!takes(wrong, Machine::Bits16));
});

// (the pragma is read with the brace before it, while the function is still open)
CB_TEST("front_compile.alloc_text_behind_a_function", [] {
    CB_CHECK_EQ(run({"/c", "a.c"}, {{"a.c", "int _far f(int);\nint g(int a) { return a; }\n#pragma alloc_text(FIXED, f)\nint _far f(int a) { return a; }\n"}}).out, "a.c\n");
    CB_CHECK(run({"/c", "a.c"}, {{"a.c", "int g(int a) { return a; }\n#pragma alloc_text(FIXED, f)\nint _far f(int a) { return a; }\n"}}).out.find("error C2157: 'f'") != std::string::npos);
});

CB_TEST("front_compile.a_browser_file_that_is_asked_for_is_empty", [] {
    const std::map<std::string, std::string> files = {{"d/a.c", "int a;\n"}, {"b.c", "int b;\n"}, {"bad.c", "int b = ;\n"}};
    const auto made = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "/c");
        std::string all;
        for (const auto& [name, bytes] : run(arguments, files, Machine::Bits32, true).written) all += name + (bytes.empty() ? "- " : " ");
        return all;
    };
    CB_CHECK_EQ(made({"/FR", "d/a.c"}), "a.obj a.sbr- ");
    CB_CHECK_EQ(made({"/Frout/", "/Foout/", "d/a.c", "b.c"}), "out/a.obj out/a.sbr- out/b.obj out/b.sbr- ");
    CB_CHECK_EQ(made({"/FRn", "b.c"}), "b.obj n.sbr- ");
    CB_CHECK_EQ(made({"/FRn.q", "b.c"}), "b.obj n.q- ");
    CB_CHECK_EQ(made({"/FR", "/Zs", "b.c"}), "b.sbr- ");
    CB_CHECK_EQ(made({"/FR", "bad.c"}), "");
    CB_CHECK_EQ(run({"/c", "/FRn", "d/a.c", "b.c"}, files).out, "Command line error D2036 : '/FRn' not allowed with multiple source files\n");
});

CB_TEST("front_compile.what_is_not_taken_behind_a_near32_pointer", [] {
    const auto made = [](const char* switches, const std::string& text) { return run({"/c", switches, "a.c"}, {{"a.c", "struct s { int a, b, c; unsigned d : 3; } g; " + text}}); };
    CB_CHECK_EQ(made("/G3", "int f(struct s __near32 *p) { return p->b; }").exit_code, 0);
    CB_CHECK(made("/G2", "int f(struct s __near32 *p) { return p->b; }").exit_code != 0);          // (its instructions are the 80386's)
    for (const char* wrong : {"void f(struct s __near32 *p) { g = *p; }", "void f(struct s __near32 *p) { *p = g; }", "int f(struct s __near32 *p) { return p->d; }", "void f(struct s __near32 *p) { p->d = 1; }",
                              "float f(float __near32 *p) { return *p; }"})
        CB_CHECK(made("/G3", wrong).exit_code != 0);
});

CB_TEST("front_compile.a_number_of_8_bytes_in_16_bits_is_not_cut_silently", [] {
    const auto made = [](const std::string& text) { return run({"/c", "a.c"}, {{"a.c", "typedef unsigned long long U8; unsigned long a, b; U8 w; unsigned long f(void) { return (unsigned long)(" + text + "); }"}}).exit_code == 0; };
    CB_CHECK(made("((U8)a * b & 0xffffffff) / 10"));
    CB_CHECK(made("w >> 7"));
    CB_CHECK(made("((U8)a + b) >> 1"));
    CB_CHECK(made("w < 5"));
    // (multiplied and divided without /G3 too: programs16 has what they give)
    for (const char* right : {"(U8)a * b / 10", "w / 3"}) CB_CHECK(made(right));
});

CB_TEST("front_compile.the_far_address_of_something_in_a_named_segment_is_a_first_value", [] {
    const std::string named = "struct s; extern struct s _based(_segname(\"PARTS\")) x; int *b; ";
    for (const char* value : {"(void _far *)((char _far *)&x + 58)", "(void _far *)&x", "(void _far *)(char _based(_segname(\"PARTS\")) *)&x"})
        CB_CHECK_EQ(run({"/c", "/AMw", "a.c"}, {{"a.c", named + "void _far *p = " + value + ";\n"}}).exit_code, 0);
    // (an offset alone has no segment, and what a variable gives is known when the program runs)
    for (const char* value : {"(void _far *)(char _based(_segname(\"PARTS\")) *)4", "(void _far *)(char _based(b) *)&x"})
        CB_CHECK(run({"/c", "/AMw", "a.c"}, {{"a.c", named + "void _far *p = " + value + ";\n"}}).exit_code != 0);
});

CB_TEST("front_compile.a_name_for_void_says_that_there_are_no_parameters", [] {
    const std::string text = "typedef void V; V f(V); V g(V) { f(); }\nint h(int (*p)(V)) { return p(); }\n";
    CB_CHECK_EQ(run({"/c", "a.c"}, {{"a.c", text}}).exit_code, 0);
    CB_CHECK_EQ(run({"/c", "a.cpp"}, {{"a.cpp", text}}).exit_code, 0);
    for (const char* wrong : {"typedef void V; int f(V a);", "typedef void V; int f(int, V);", "typedef void V; int f(V, int);"}) CB_CHECK(run({"/c", "a.c"}, {{"a.c", wrong}}).exit_code != 0);
});
