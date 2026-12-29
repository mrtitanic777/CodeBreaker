#include "build/own_front.hpp"

#include <chrono>
#include <string>
#include <vector>

#include "build/long_routines16.hpp"
#include "build/x86link/x86link.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

using namespace cb;
using namespace cb::build;

namespace {

std::string as_cl(x86cc::Target target, const std::vector<std::string>& wcc) { return text::join(own_front::switches(target, wcc), " "); }

CB_TEST("own_front.the_switches_of_wcc_are_written_as_those_of_cl", [] {
    CB_CHECK_EQ(as_cl(x86cc::Target::i86, {"-bt=dos", "-d_WINDOWS", "-mm", "-ecd", "-zu", "-zl", "-w0", "-s", "-3", "-e=20", "-j", "-os", "-oh", "-nt=CODE3", "-nc=MCODE", "f0001.c"}),
                "/c /NF /D_WINDOWS /AMw /Gz /Zl /w /Gs /G3 /Os /Oh /NTCODE3 /NCMCODE f0001.c");
    CB_CHECK_EQ(as_cl(x86cc::Target::i386, {"-bt=nt", "-zq", "-w0", "-s", "-zastd=c99", "-ecd", "f0001.c"}), "/c /NF /w /Gs /Gz f0001.c /J");
    CB_CHECK_EQ(as_cl(x86cc::Target::i386, {"-bt=nt", "-s", "-ecd", "-4r", "-zmss", "-oilr", "f0001.c"}), "/c /NF /Gs /Gz /G4 /O1 /Oi f0001.c /J");
});

// (each of them compiles: a switch that is written as one the compiler does not know refuses every file)
CB_TEST("own_front.the_compiler_knows_every_switch_that_is_written", [] {
    const fs::ScopedTempDir dir("cb-own-front-switches");
    fs::write_text(dir.path() / "a.c", "int f(int a) { return a + 1; }\n");
    for (const char* compiler : {"wcc", "wcc386"}) {
        std::vector<std::string> all = {"-ecc", "-ecd", "-os", "-oh", "-ot", "-od", "-ox", "-of+", "-zc", "-obmilr", "-zmsc", "-zmss", "-oilr", "-3", "-4", "-5", "-dNAME=1", "-j", "-zfp", "-zgp", "-zastd=c99", "-e=20"};
        if (std::string_view(compiler) == "wcc") all.insert(all.end(), {"-mm", "-mc", "-ml", "-mh", "-zu", "-zW", "-fpi87", "-nt=CODE3", "-nc=MCODE", "-0", "-1", "-2"});
        for (const std::string& s : all) {
            std::vector<std::string> arguments = {"-zq", "-w0", "-s", "-zl", s, "a.c"};
            if (std::string_view(compiler) == "wcc" && !s.starts_with("-m")) arguments.insert(arguments.begin(), "-ms");
            const auto compiled = own_front::compile(compiler, arguments, dir.path(), {});
            CB_CHECK_EQ(s + ": " + std::to_string(compiled.exit_code) + " " + compiled.out, s + ": 0 a.c\n");
        }
    }
});

CB_TEST("own_front.a_switch_it_does_not_know_is_refused", [] {
    CB_CHECK_THROWS_AS(Error, as_cl(x86cc::Target::i86, {"-zfh=_helper", "f0001.c"}));
});

CB_TEST("own_front.the_routines_for_longs_are_not_for_it", [] {
    // (every kind: a shift, Open Watcom's product, a stack check, the distance of huge pointers, a float made a long, a rotation)
    for (const char* name : {"__aFlshl", "__U4M", "__aFchkstk", "__aFahdiff", "__aFftol", "__aFllrot"}) {
        const std::string source = long_routines_source({name}, true);
        CB_CHECK(!source.empty());
        CB_CHECK(!own_front::reads(x86cc::Target::i86, source));
    }
    CB_CHECK(own_front::reads(x86cc::Target::i86, "int _far f(void) { return 1; }\n"));
    CB_CHECK(own_front::reads(x86cc::Target::i386, "__declspec(naked) void f(void) { __asm ret }\n"));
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
    if (!sys::kWindows || !build::x86link::available()) return;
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
        const auto compiled = build::own_front::compile("wcc386", arguments, dir.path(), {});
        CB_CHECK_EQ(compiled.exit_code, 0);
        CB_CHECK_EQ(compiled.out + compiled.err, std::string(name) + "\n");      // (cl names the file)
    }
    CB_CHECK_EQ(int(fs::read_file(dir.path() / "a.obj").at(0)), 0x80);
    const auto linked = build::x86link::link({"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start@0'", "option", "nodefaultlibs", "option", "map", "name", "t.exe",
                                              "file", "a.obj,b.obj", "import", "'_ExitProcess@4'", "KERNEL32.ExitProcess"},
                                             dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(20);
    CB_CHECK_EQ(process::run(spec).exit_code, 100u);
});
