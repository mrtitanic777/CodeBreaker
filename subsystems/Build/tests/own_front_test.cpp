#include "build/own_front.hpp"

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "build/period_link.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

using namespace cb;
using namespace cb::build;

namespace {

std::string as_cl(Processor target, const std::vector<std::string>& given) { return text::join(own_front::switches(target, given), " "); }

CB_TEST("own_front.the_switches_of_wcc_are_written_as_those_of_cl", [] {
    CB_CHECK_EQ(as_cl(Processor::i86, {"-bt=dos", "-d_WINDOWS", "-mm", "-ecd", "-zu", "-zl", "-w0", "-s", "-3", "-e=20", "-j", "-os", "-oh", "-nt=CODE3", "-nc=MCODE", "f0001.c"}),
                "/c /NF /D_WINDOWS /AMw /Gz /Zl /w /Gs /G3 /Os /Oh /NTCODE3 /NCMCODE f0001.c");
    CB_CHECK_EQ(as_cl(Processor::i86, {"-mm", "-j", "-zfh=_TEXT_NEARFRAME", "f0001.c"}), "/c /NF /AM /NH_TEXT_NEARFRAME f0001.c");
    CB_CHECK_EQ(as_cl(Processor::i386, {"-bt=nt", "-zq", "-w0", "-s", "-zastd=c99", "-ecd", "f0001.c"}), "/c /NF /w /Gs /Gz f0001.c /J");
    CB_CHECK_EQ(as_cl(Processor::i386, {"-bt=nt", "-s", "-ecd", "-4r", "-zmss", "-oilr", "f0001.c"}), "/c /NF /Gs /Gz /G4 /O1 /Oi f0001.c /J");
    CB_CHECK_EQ(as_cl(Processor::i386, {"-ecd", "-vc=40", "-j", "f0001.c"}), "/c /NF /Gz /vc40 f0001.c");
    // (as the makefile of a module's source has them)
    CB_CHECK_EQ(as_cl(Processor::i86, {"-mm", "-j", "-i=.", "-fo=s03\\ReadHeader.obj", "s03\\ReadHeader.c"}), "/c /NF /AM /I. /Fos03\\ReadHeader.obj s03\\ReadHeader.c");
});

// (each of them compiles: a switch that is written as one the compiler does not know refuses every file)
CB_TEST("own_front.the_compiler_knows_every_switch_that_is_written", [] {
    const fs::ScopedTempDir dir("cb-own-front-switches");
    fs::write_text(dir.path() / "a.c", "int f(int a) { return a + 1; }\n");
    for (const char* compiler : {"cb_cc16", "cb_cc32"}) {
        std::vector<std::string> all = {"-ecc", "-ecd", "-os", "-oh", "-ot", "-od", "-ox", "-of+", "-zc", "-obmilr", "-zmsc", "-zmss", "-oilr", "-3", "-4", "-5", "-dNAME=1", "-j", "-zfp", "-zgp", "-zastd=c99", "-e=20"};
        if (std::string_view(compiler) == "cb_cc16") all.insert(all.end(), {"-mm", "-mc", "-ml", "-mh", "-zu", "-zW", "-fpi87", "-nt=CODE3", "-nc=MCODE", "-0", "-1", "-2"});
        if (std::string_view(compiler) == "cb_cc32") all.insert(all.end(), {"-vc=11", "-vc=20", "-vc=21", "-vc=40"});
        for (const std::string& s : all) {
            std::vector<std::string> arguments = {"-zq", "-w0", "-s", "-zl", s, "a.c"};
            if (std::string_view(compiler) == "cb_cc16" && !s.starts_with("-m")) arguments.insert(arguments.begin(), "-ms");
            const auto compiled = own_front::compile(compiler, arguments, dir.path(), {});
            CB_CHECK_EQ(s + ": " + std::to_string(compiled.exit_code) + " " + compiled.out, s + ": 0 a.c\n");
        }
    }
});

// (`codebreaker compile`: with nothing but the program's own headers. Quiet with -zq, except about errors.)
CB_TEST("own_front.a_program_by_itself_gets_the_headers_of_c_and_windows", [] {
    const fs::ScopedTempDir dir("cb-own-front-alone");
    const fs::ScopedEnv scoped("INCLUDE", "");
    fs::write_text(dir.path() / "a.c", "#include <stdio.h>\n#include <windows.h>\nint f(HWND w) { return printf(\"%d\", IsWindow(w)); }\n");
    fs::write_text(dir.path() / "b.c", "int f(void) { return nothing; }\n");
    for (const Processor target : {Processor::i86, Processor::i386}) {
        const std::vector<std::string> good = {"-zq", "-fo=a.obj", "a.c"}, bad = {"-zq", "b.c"}, strange = {"-zq", "-no_such", "a.c"};
        std::vector<std::string> by_path = good;
        by_path.back() = fs::to_text(dir.path() / "a.c");
        for (const auto& arguments : {by_path, good}) {
            const ToolOutcome made = own_front::compile_alone(target, arguments, dir.path());
            CB_CHECK_EQ(std::to_string(made.exit_code) + made.out, "0");
        }
        CB_CHECK_EQ(fs::read_file(dir.path() / "a.obj").at(0), 0x80);   // (OMF)
        CB_CHECK(own_front::compile_alone(target, bad, dir.path()).out.find("error C2065") != std::string::npos);
        CB_CHECK(own_front::compile_alone(target, strange, dir.path()).exit_code != 0);
    }
});

// (each function's variable is named, or is not)
CB_TEST("own_front.variables_that_nothing_sets_are_named", [] {
    const fs::ScopedTempDir dir("cb-own-front-never-set");
    const std::pair<const char*, const char*> functions[] = {
        {"void f(void) { int x; x++; }", "x"},
        {"void f(void) { int x; x = x; }", ""},                                     // (a variable alone is read after the other has its value)
        {"int f(void) { int x; x = x + 1; return x; }", "x"},
        {"void f(void) { int x; x = (int)(char)x; }", "x"},
        {"int f(void) { int x, i; for (i = 0; i < 3; i++) if (i) h(x); x = 3; return x; }", ""},      // (after a label: set anywhere is enough)
        {"int f(int c) { int x; h(x); x = c; return x; }", "x"},                    // (before the first label: where it stands counts)
        {"int f(int c) { int x; while (c--) h(x); return 0; }", "x"},
        {"int f(int c) { int x; if (c) c = 1; h(x); x = 1; return x; }", ""},
        {"int f(int c) { int x; if (c) h(x); x = 1; return x; }", "x"},
        {"void f(void) { int x; switch (h(1)) { case 2: h(x); } x = 2; }", "x"},    // (a case is no label)
        {"void f(void) { int x; do { h(x); x = 1; } while (h(1)); }", ""},
        {"void f(void) { struct S x; gs = x; }", "x"},
        {"void f(void) { struct S x; h(x.a); }", ""},
        {"void f(void) { int x[3]; h(x[1]); }", ""},
        {"void f(void) { int x; g(&x); h(x); }", ""},
        {"void f(void) { int *x; h(*x); }", "x"},
        {"void f(void) { static int x; h(x); }", ""},
        {"void f(int x) { h(x); }", ""},
        {"void f(int c) { int y, x; y = x; x = y; }", "x"},
        {"void f(int c) { int b, a; h(b + a); }", "a b"},                           // (sorted)
        {"void f(void) { int x; h(x) }", ""},                                       // (does not compile)
    };
    for (const char* compiler : {"cb_cc16", "cb_cc32"}) {
        for (const auto& [text, names] : functions) {
            fs::write_text(dir.path() / "a.c", "int g(int *); int h(int); struct S { int a, b; }; struct S gs;\n" + std::string(text) + "\n");
            std::vector<std::string> arguments = {"-zq", "-w0", "-s", "-zl"};
            if (std::string_view(compiler) == "cb_cc16") arguments.emplace_back("-mm");
            CB_CHECK_EQ(std::string(text) + ": " + text::join(own_front::never_set(compiler, arguments, "a.c", dir.path(), {}), " "), std::string(text) + ": " + names);
        }
    }
    CB_CHECK(!std::filesystem::exists(dir.path() / "a.obj"));
});

CB_TEST("own_front.a_switch_it_does_not_know_is_refused", [] {
    CB_CHECK_THROWS_AS(Error, as_cl(Processor::i86, {"-zz9", "f0001.c"}));
    CB_CHECK_THROWS_AS(Error, as_cl(Processor::i386, {"-zfh=_helper", "f0001.c"}));      // (16 bits only)
    CB_CHECK_THROWS_AS(Error, as_cl(Processor::i86, {"-zfh=", "f0001.c"}));
});

CB_TEST("own_front.the_first_error_has_the_line_of_its_own_file", [] {
    const auto own = own_front::first_error("f0001.c\r\nf0001.c(3) : warning C4035: no value\r\nf0001.c(7) : error C2065: 'x' : undefined\r\n", "f0001.c");
    CB_CHECK(own.has_value());
    CB_CHECK_EQ(own->line, 7u);
    CB_CHECK_EQ(own->text, "C2065: 'x' : undefined");
    const auto other = own_front::first_error("f0001.c\nm.h(12) : fatal error C1001: broken\n", "f0001.c");
    CB_CHECK(other.has_value());
    CB_CHECK_EQ(other->line, 0u);
    CB_CHECK(!own_front::first_error("f0001.c\n", "f0001.c").has_value());
});

}  // namespace

// Two files of 32-bit C as OMF objects, linked by the linker a module's rebuild uses, and run by Windows itself. `stub` says nothing of its arguments, as the
// C of an import's stub does not.
CB_TEST("own_front.objects_of_32_bits_are_linked_and_run", [] {
    if (!sys::kWindows || !build::period_link::available()) return;
    const fs::ScopedTempDir dir("cb-own-front32");
    fs::write_text(dir.path() / "a.c",
                   "#pragma pack(push, 1)\nstruct piece { unsigned char bytes[5]; void *to; };\n#pragma pack(pop)\n"
                   "extern int numbers[4]; extern int shared; int common;\nint add(int a, int b);\nint __cdecl stub();\nvoid ExitProcess(unsigned);\n"
                   "struct piece __based(__segname(\"SHARED\")) first = {{1, 2, 3, 4, 5}, &numbers[2]};\n"
                   "struct piece __based(__segname(\"SHARED\")) second = {{6}, (char *)&first + 2};\n"
                   "static int (*const calls[2])(int, int) = {add, add};\nstatic const char text[] = \"abc\";\nstatic int zero[3];\n"
                   "static int inside(int k) { static int n = 5; n += k; return n; }\n"
                   "void start(void) {\n"
                   "  common = 3; zero[2] = 4;\n"
                   "  if (*(int *)first.to != 30) ExitProcess(1);\n"
                   "  if (*(char *)second.to != 3 || (char *)&second - (char *)&first != 9) ExitProcess(2);\n"
                   "  if (calls[1](2, 5) != 7) ExitProcess(3);\n"
                   "  if (inside(2) != 7 || inside(1) != 8) ExitProcess(6);\n"
                   "  if (text[1] != 'b' || shared + common + zero[2] != 107) ExitProcess(4);\n"
                   "  if (((int(__stdcall *)(int, int))stub)(20, 22) != 42) ExitProcess(5);\n"
                   "  ExitProcess(100);\n}\n");
    fs::write_text(dir.path() / "b.c", "int numbers[4] = {10, 20, 30, 40};\nint shared = 100;\nextern int common;\nint add(int a, int b) { return a + b; }\nint add8();\n#pragma aux add8 \"_add@8\"\nint __cdecl stub(void) { add8(); return; }\n");
    for (const char* name : {"a.c", "b.c"}) {
        const std::vector<std::string> arguments = {"-bt=nt", "-zq", "-w0", "-s", "-zl", "-ecd", "-4r", "-zmss", "-oilr", "-oh", name};
        const auto compiled = build::own_front::compile("cb_cc32", arguments, dir.path(), {});
        CB_CHECK_EQ(compiled.exit_code, 0);
        CB_CHECK_EQ(compiled.out + compiled.err, std::string(name) + "\n");      // (cl names the file)
    }
    CB_CHECK_EQ(int(fs::read_file(dir.path() / "a.obj").at(0)), 0x80);
    const auto linked = build::period_link::link({"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start@0'", "option", "nodefaultlibs", "option", "map", "name", "t.exe",
                                              "file", "a.obj,b.obj", "import", "'_ExitProcess@4'", "KERNEL32.ExitProcess"},
                                             dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(20);
    CB_CHECK_EQ(process::run(spec).exit_code, 100u);
});
