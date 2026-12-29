// The whole of the front end: a command line in, object files out (build/front/compile.hpp).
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
// Exactly the switches of the compiler: 16 and 32 bits have their own.
CB_TEST("front_compile.switches_of_each_machine", [] {
    const auto taken = [](const std::string& s, Machine m) { return run({"/Zs", s, "a.c"}, {{"a.c", "int a;"}}, m).exit_code == 0; };
    for (const char* s : {"/Zip1", "/Oxs", "/Ob2g", "/Op-", "/Ow", "/Zp2", "/vmb", "/nologo", "/W3", "/H", "/MD"}) CB_CHECK(taken(s, Machine::Bits16) == (std::string(s) != "/H") && taken(s, Machine::Bits32) == (std::string(s) != "/H"));
    for (const char* s : {"/Gws", "/G2s", "/GEf", "/AMw", "/Oq-", "/FPi87", "/Lr", "/OV3", "/Zp8"}) CB_CHECK(!taken(s, Machine::Bits32) || std::string(s) == "/Zp8");
    for (const char* s : {"/G5", "/GX", "/GR-", "/MTd", "/Gs4096", "/FAcs", "/Zp8"}) CB_CHECK(!taken(s, Machine::Bits16) && taken(s, Machine::Bits32));
    for (const char* s : {"/Q", "/ZiZ7", "/Ox-", "/O3", "/G6", "/J-", "/Zz", "/nologox", "/Yz", "/Fz", "/wd4100"}) CB_CHECK(!taken(s, Machine::Bits16) && !taken(s, Machine::Bits32));
    CB_CHECK(run({"/Zs", "/W7", "a.c"}, {{"a.c", "int a;"}}).out.find("D4014") != std::string::npos);
    CB_CHECK(run({"/c", "/Foq.obj", "a.c", "b.c"}, {{"a.c", ""}, {"b.c", ""}}).out.find("D2036") != std::string::npos);
    CB_CHECK(run({"/EP", "/u", "/DQ", "a.c"}, {{"a.c", "_MSC_VER Q __LINE__"}}).out.find("_MSC_VER 1 1") != std::string::npos);
    CB_CHECK(run({"/EP", "/u", "/MT", "/D", "Q", "a.cpp"}, {{"a.cpp", "_MT Q __cplusplus"}}).out.find("_MT 1 1") != std::string::npos);
});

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
