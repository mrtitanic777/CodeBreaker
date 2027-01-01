// What any C compiler for these programs has to do, asked of ours (WinCompiler): the cases were faults of the compilers it took the place of. The 32-bit
// programs are run by Windows and end with 100, or with the number of the first thing that is wrong.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "build/own_front.hpp"
#include "build/own_tools.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

using namespace cb;
using namespace cb::build;

namespace {

// `source` with each of the optimizations, and without.
void ends_with_100(const std::string& source) {
    if (!sys::kWindows || !own_tools::available()) return;
    for (const char* optimized : {"/Od", "/O1", "/O2"}) {
        const fs::ScopedTempDir dir("cb-own-c");
        fs::write_text(dir.path() / "t.c", "void __stdcall ExitProcess(unsigned);\n" + source + "\nvoid __cdecl start(void) { ExitProcess(check()); }\n");
        const ToolOutcome made = own_tools::run(own_tools::Tool::Compiler, Processor::i386,
                                                {"/nologo", "/Zl", optimized, "t.c", "/link", "/entry:start", "/subsystem:console", "kernel32.lib"}, dir.path(), {});
        CB_CHECK_EQ(std::string(optimized) + " " + std::to_string(made.exit_code) + made.out, std::string(optimized) + " 0t.c\n");
        if (made.exit_code != 0) return;
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(dir.path() / "t.exe")};
        spec.timeout = std::chrono::seconds(20);
        CB_CHECK_EQ(std::string(optimized) + " " + std::to_string(process::run(spec).exit_code), std::string(optimized) + " 100");
    }
}

ToolOutcome compiled(Processor target, const std::string& source, std::vector<std::string> arguments, std::string* object = nullptr) {
    const fs::ScopedTempDir dir("cb-own-c");
    fs::write_text(dir.path() / "t.c", source);
    arguments.insert(arguments.begin(), {"/c", "/NF", "/Zl"});
    arguments.emplace_back("t.c");
    ToolOutcome made = own_front::compile_as_cl(target, arguments, dir.path());
    if (object != nullptr && made.exit_code == 0) *object = fs::read_text(dir.path() / "t.obj");
    return made;
}

bool holds(const std::string& object, std::initializer_list<int> bytes) {
    std::string s;
    for (const int b : bytes) s += static_cast<char>(b);
    return object.find(s) != std::string::npos;
}

const std::string kWindow = "struct wnd { struct wnd __near32 *next; unsigned hwnd; unsigned long style; };\ntypedef struct wnd __near32 *PWND;\n";

}  // namespace

// __near32 (docs/design/compiler-tools.md): a 32-bit offset in DS, as Windows 95's USER keeps its window structures behind.
CB_TEST("own_c.a_pointer_to_a_32_bit_offset", [] {
    if (!own_tools::available()) return;
    std::string object;
    CB_CHECK_EQ(compiled(Processor::i86, kWindow + "unsigned _pascal _far f(PWND p) { return p->hwnd; }\n", {"/AMw", "/G3s", "/Oxs"}, &object).exit_code, 0);
    CB_CHECK(object.find('\x67') != std::string::npos);    // (an address of 32 bits)
    CB_CHECK_EQ(compiled(Processor::i86, kWindow + "void _pascal _far f(PWND p, unsigned v) { p->hwnd = v; }\n", {"/AMw", "/G3s", "/Oxs"}, &object).exit_code, 0);
    CB_CHECK(object.find('\x67') != std::string::npos);
    // (a typedef keeps the pointer's upper half: no xor dx, dx)
    CB_CHECK_EQ(compiled(Processor::i86, kWindow + "extern PWND head; PWND _far f(void) { PWND p = head; return p; }\n", {"/AMw", "/G3s", "/Oxs"}, &object).exit_code, 0);
    CB_CHECK(!holds(object, {0x31, 0xD2}) && !holds(object, {0x33, 0xD2}) && !holds(object, {0x2B, 0xD2}));
});

CB_TEST("own_c.a_parameter_declared_the_old_way_keeps_its_volatile", [] {
    if (!own_tools::available()) return;
    const std::string body = "{ a = 1; b = 2; g(&a); }\n", g = "extern void _far g(int *);\n";
    std::string old_way, prototype;
    CB_CHECK_EQ(compiled(Processor::i86, g + "void _cdecl _far f(a, b) int volatile a; int volatile b; " + body, {"/AM", "/Oxs", "/w"}, &old_way).exit_code, 0);
    CB_CHECK_EQ(compiled(Processor::i86, g + "void _cdecl _far f(int volatile a, int volatile b) " + body, {"/AM", "/Oxs", "/w"}, &prototype).exit_code, 0);
    CB_CHECK(holds(old_way, {0xC7, 0x46, 0x08, 0x02, 0x00}));   // mov word ptr [bp+8], 2
    CB_CHECK(old_way == prototype);
});

CB_TEST("own_c.names_say_the_convention_and_the_bytes_of_the_arguments", [] {
    if (!own_tools::available()) return;
    std::string object;
    CB_CHECK_EQ(compiled(Processor::i386, "struct s { char b[104]; };\nint __stdcall f(struct s a) { return a.b[3]; }\nint __stdcall g(struct s a, int b) { return b; }\n", {"/Od"}, &object).exit_code, 0);
    CB_CHECK(object.find("_f@104") != std::string::npos);
    CB_CHECK(object.find("_g@108") != std::string::npos);
    const std::string source = "int s(int n) { return n; }\nint v(int n, ...) { return n; }\nint main(void) { return s(1) + v(2, 3); }\n";
    CB_CHECK_EQ(compiled(Processor::i386, source, {"/Od", "/Gz"}, &object).exit_code, 0);
    CB_CHECK(object.find("_s@4") != std::string::npos);
    CB_CHECK_EQ(compiled(Processor::i386, source, {"/Od", "/Gr"}, &object).exit_code, 0);
    CB_CHECK(object.find("@s@4") != std::string::npos);
    CB_CHECK(object.find("@v@") == std::string::npos);       // (one with ... stays cdecl)
    CB_CHECK(object.find("@main@") == std::string::npos);
});

CB_TEST("own_c.members_in_assembly_and_a_pointer_that_counts_from_its_base", [] {
    ends_with_100("struct in { short a, b; }; struct pt { int x, y; struct in z; }; enum { TWELVE = 12 };\n"
                  "int members(struct pt *p) { int r; __asm { mov ebx, p\n mov eax, [ebx].y\n movsx ecx, [ebx].z.b\n add eax, ecx\n inc [ebx].x\n add eax, TWELVE\n mov r, eax\n } return r; }\n"
                  "char *base; int __based(base) *offset(int *p) { return (int __based(base) *)p; }\n"
                  "int check(void) { static struct pt p = {1, 100, {5, -7}}; static int room[4] = {1, 2, 3, 4}; int __based(base) *q;\n"
                  "  if (members(&p) != 105 || p.x != 2) return 1;\n"
                  "  base = (char *)room; q = offset(&room[2]); if (*q != 3) return 2; base = (char *)&room[1]; if (*q != 4) return 3; return 100; }");
});

// An innermost loop keeps the floats it works on on the coprocessor's stack, but those whose place is used in another way than to read or set the whole number.
// Every loop goes over the products 6, -4, -10 and 1.
CB_TEST("own_c.a_float_in_a_loop_whose_bits_are_used_has_its_place", [] {
    const std::string head = "int _fltused; typedef struct g { float a, b; struct g *next; } G; struct f { float v; };\n"
                             "G e[4] = {{2, 3, &e[1]}, {-1, 4, &e[2]}, {5, -2, &e[3]}, {1, 1, 0}};\nvoid twice(float *v) { *v = *v * 2; }\n";
    const std::string same = "float sum = 1, t; int n = 0;", eight = "double sum = 1, d; int n = 0;";
    std::string functions, check = "int check(void) {";
    int number = 0;
    for (const auto& [before, body, right] : std::initializer_list<std::array<std::string, 3>>{
             // an int of the same size: read, tested, set, changed, and a pointer
             {same, "t = p->a * p->b; if (*(int *)&t > 0) sum = t * p->a + sum;", "sum == 14"},
             {same, "t = p->a * p->b; if (*(int *)&t & 0x400000) sum = t * 2 + sum;", "sum == 13"},
             {same, "t = p->a * p->b; n ^= *(int *)&t; sum = t + sum;", "n == (0x40C00000 ^ 0xC0800000 ^ 0xC1200000 ^ 0x3F800000) && sum == -6"},
             {same, "t = p->a * p->b; *(int *)&t = 0x40A00000; sum = t * p->a + sum;", "sum == 36"},
             {same, "t = p->a * p->b; *(unsigned *)&t ^= 0x80000000; sum = t + sum;", "sum == 8"},
             {same, "sum = p->a * p->b + sum; *(int *)&sum &= 0x7FFFFFFF;", "sum == 8"},
             {same, "t = p->a * p->b; n += *(void **)&t == (void *)0x40C00000; sum = t + sum;", "n == 1 && sum == -6"},
             {same + " union { float v; int i; } u;", "u.v = p->a * p->b; if (u.i < 0) n++; sum = u.v + sum;", "n == 2 && sum == -6"},
             // its bytes, and half of it
             {same, "t = p->a * p->b; if (((char *)&t)[3] & 0x80) n++; sum = t + sum;", "n == 2 && sum == -6"},
             {same, "t = p->a * p->b; n += ((unsigned short *)&t)[1] == 0xC120; sum = t + sum;", "n == 1 && sum == -6"},
             // an int of half a double, and an __int64 of all of it
             {eight, "d = p->a * p->b; if (((int *)&d)[1] < 0) n++; sum = d + sum;", "n == 2 && sum == -6"},
             {eight, "d = p->a * p->b; ((int *)&d)[1] ^= 0x80000000; sum = d + sum;", "sum == 8"},
             {eight, "d = p->a * p->b; n += ((int *)&d)[0]; sum = d + sum;", "n == 0 && sum == -6"},
             {eight, "d = p->a * p->b; if (*(__int64 *)&d > 0) n++; sum = d + sum;", "n == 2 && sum == -6"},
             {eight, "d = p->a * p->b; *(__int64 *)&d = 0x4014000000000000i64; sum = d * p->a + sum;", "sum == 36"},
             // a structure that is copied
             {same + " struct f s, c;", "s.v = p->a * p->b; c = s; sum = c.v * 2 + s.v + sum;", "sum == -20"},
             {same + " struct f s;", "s = *(struct f *)p; s.v = s.v * p->b; sum = s.v + sum;", "sum == -6"},
             // its address
             {same + " float *q;", "q = &t; *q = p->a * p->b; t = t * 2; sum = *q + sum;", "sum == -13"},
             {same + " float other = 1, *q;", "t = p->a * p->b; q = p->a > 0 ? &t : &other; *q = *q * 2; sum = t + other + sum;", "sum == -2"},
             // assembly
             {same, "t = p->a * p->b; __asm { mov eax, t } __asm { xor n, eax } sum = t + sum;", "n == (0x40C00000 ^ 0xC0800000 ^ 0xC1200000 ^ 0x3F800000) && sum == -6"},
             {same, "t = p->a * p->b; __asm { fld t } __asm { fadd sum } __asm { fstp sum }", "sum == -6"},
             {same, "t = p->a * p->b; twice(&t); sum = t + sum;", "sum == -13"}}) {
        const std::string name = "loop" + std::to_string(++number);
        functions += "int " + name + "(void) { " + before + " G *p; for (p = e; p; p = p->next) { " + body + " } return " + right + "; }\n";
        check += " if (!" + name + "()) return " + std::to_string(number) + ";";
    }
    ends_with_100(head + functions + check + " return 100; }");
});

CB_TEST("own_c.each_static_variable_has_its_place", [] {
    ends_with_100("int s(int n) { static int k; static char c; { static int in; in += n; c++; return k += in + c; } }\n"
                  "int check(void) { if (s(1) != 2) return 1; if (s(2) != 7) return 2; if (s(3) != 16) return 3; return 100; }");
});

CB_TEST("own_c.a_caught_exception_keeps_the_callers_registers_and_leaves_its_try", [] {
    ends_with_100("int __cdecl _except_handler3();\nvoid __stdcall RaiseException(unsigned long, unsigned long, unsigned long, void *);\nint calls;\n"
                  "int g(int a) { calls++; RaiseException(5, 0, 0, 0); return a; }\n"
                  "int f(int *p) { int r = 0; __try { __try { r = *p; } __except (1) { r = g(1); } } __except (1) { r = 2; } return r; }\n"
                  "int check(void) { int a = calls + 11, b = calls + 22, c = calls + 33, i, sum = 0; for (i = 0; i < 3; i++) sum += f(0) * a + b * c;\n"
                  "  if (calls != 3) return 1; if (a != 11 || b != 22 || c != 33) return 2; return sum == 3 * (22 + 726) ? 100 : 3; }");
});

CB_TEST("own_c.numbers_are_those_of_32_bits", [] {
    ends_with_100("unsigned rest(void) { int v = -1; return (unsigned)v % 11; }\n"
                  "long widened(signed char *p) { unsigned short v = *p; return v + 128; }\n"
                  "unsigned by16(unsigned a) { unsigned b = 16; return a / b; } unsigned by2(unsigned a) { unsigned b = 2; return a / b; } int signed16(int a) { int b = 16; return a / b; }\n"
                  "int signed_rest(void) { unsigned a = 4294967041U; int b = -100; return (int)a % b; }\n"
                  "int equal(unsigned char a, unsigned char b) { return a == (signed char)b; }\nint equal_same(signed char a, signed char b) { return a == b; }\n"
                  "int smallest(void) { return (-2147483647 - 1) / -1; }\nint smallest_late(void) { int a = -2147483647 - 1, b = -1; return a / b; }\n"   // (compiled; it is not called)
                  "int seen; void unread(int p) { volatile int v = p; if (seen) { p = (v < p); } }\n"
                  "int check(void) { signed char c = -2; if (rest() != 3) return 1; if (widened(&c) != 65534L + 128) return 2; if (by16(0xFFFFFFF0u) != 0x0FFFFFFF) return 3;\n"
                  "  if (by2(0x80000000u) != 0x40000000) return 4; if (signed16(-33) != -2) return 5; if (signed_rest() != -55) return 6; if (equal(200, 200)) return 7;\n"
                  "  if (!equal(100, 100)) return 8; if (!equal_same(-3, -3)) return 9; seen = 1; unread(4); return 100; }");
});

// The uninitialized segment of 16-bit code has the length of both variables (records of type 98h: attributes, length).
CB_TEST("own_c.each_static_variable_of_16_bit_code_has_its_place", [] {
    if (!own_tools::available()) return;
    std::string object;
    CB_CHECK_EQ(compiled(Processor::i86, "int s(int n) { static int k; { static int in; in += n; return k += in; } }\n", {"/AS", "/Oxs"}, &object).exit_code, 0);
    const auto word = [&](std::size_t at) { return static_cast<unsigned char>(object[at]) + 256u * static_cast<unsigned char>(object[at + 1]); };
    bool found = false;
    for (std::size_t at = 0; at + 6 <= object.size(); at += 3 + word(at + 1))
        if (static_cast<unsigned char>(object[at]) == 0x98 && word(at + 4) == 4) found = true;
    CB_CHECK(found);
});

// CodeView 4 in the object: the function, its parameter and its variable with their places, and the record they point to.
CB_TEST("own_c.a_debugger_is_told_the_places_in_a_frame", [] {
    if (!own_tools::available()) return;
    std::string object;
    CB_CHECK_EQ(compiled(Processor::i386, "struct pt { int x; };\nstruct pt where;\nint f(struct pt *p)\n{\n    int kept = p->x;\n    return kept;\n}\n", {"/Z7", "/Od"}, &object).exit_code, 0);
    CB_CHECK(holds(object, {0x05, 0x02, 0, 0, 0, 0}));                                                          // the function
    CB_CHECK(holds(object, {0x00, 0x02, 0x08, 0, 0, 0, 0x02, 0x10, 0x01, 'p'}));                                // p: [ebp+8]
    CB_CHECK(holds(object, {0x00, 0x02, 0xFC, 0xFF, 0xFF, 0xFF, 0x74, 0x00, 0x04, 'k', 'e', 'p', 't'}));        // kept: [ebp-4], an int
    CB_CHECK(holds(object, {0, 0, 0, 0, 0, 0, 0x04, 0x00, 0x02, 'p', 't'}));                                    // the record: 4 bytes
});
