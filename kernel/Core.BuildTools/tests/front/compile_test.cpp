// The whole of the front end: a command line in, object files out (build/front/compile.hpp).
#include <format>
#include <map>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/front/compile.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

using Bytes = std::vector<std::uint8_t>;

struct Done {
    int exit_code = 0;
    std::string out;
    std::map<std::string, Bytes> written;
};

Done run(const std::vector<std::string>& arguments, const std::map<std::string, std::string>& files, Machine machine = Machine::Bits16) {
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
    CB_CHECK(c.linker_arguments == std::vector<std::string>{"/NOD"});
    CB_CHECK(c.module.libraries == (std::vector<std::string>{"MLIBCE", "OLDNAMES.LIB"}));
    CB_CHECK(CommandLine::parse({"/Zl", "x.c"}, Machine::Bits16, read).module.libraries.empty());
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
    CB_CHECK_EQ(lines_of(records(d.written.at("a.obj"))), std::string("LINES"));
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
    CB_CHECK_EQ(debug_records(told, 5), std::string("SYMS"));
    CB_CHECK_EQ(debug_records(told, 6), std::string("TYPES"));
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

// What changes the code and is not known is refused, not passed over.
CB_TEST("front_compile.switches_and_pragmas_it_does_not_know_are_refused", [] {
    const auto source = [](const std::string& text) { return std::map<std::string, std::string>{{"a.c", text}, {"a.cpp", text}}; };
    for (const char* o : {"/Gh", "/NDX", "/Zr", "/Zc", "/Oq", "/Ashd", "/H8", "/vmg"}) {
        const Done d = run({"/c", o, "a.c"}, source("int a = 1;\n"));
        CB_CHECK_EQ(d.exit_code, 2);
        CB_CHECK(d.written.empty());
        CB_CHECK(d.out.find("not compiled: the switch '" + std::string(o) + "'") != std::string::npos);
    }
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma check_pointer(on)\nint a = 1;\n")).exit_code, 2);
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma check_pointer(off)\n#pragma page(1)\nint a = 1;\n")).out, "a.c\n");
    CB_CHECK_EQ(run({"/c", "a.cpp"}, source("#pragma vtordisp(on)\nint a = 1;\n"), Machine::Bits32).exit_code, 2);
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma nothing_known(1)\nint a = 1;\n")).out, "a.c\na.c(1) : warning C4068: unknown pragma\n");
    // a rule of how a function is called that is not understood
    CB_CHECK_EQ(run({"/c", "a.c"}, source("#pragma aux f nonsense [ax];\nint f(int);\n")).exit_code, 2);
});

// (measured with Visual C++ 1.52c, 2.0 and 4.0)
CB_TEST("front_compile.what_asks_for_optimization", [] {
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
