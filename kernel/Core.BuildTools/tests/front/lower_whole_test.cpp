// 32-bit code of every kind of C, from the source to the object file (build/front/lower_whole.hpp).
#include <algorithm>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

#include "build/codegen32/codegen32.hpp"
#include "build/front/compile.hpp"
#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/module.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Made {
    std::string said;
    std::vector<std::uint8_t> object;
    bool has(const std::string& text) const { return std::string(object.begin(), object.end()).find(text) != std::string::npos; }
    // The bytes of its first section of code that has any.
    std::span<const std::uint8_t> code() const {
        const auto number = [&](std::size_t at, int size) {
            std::size_t n = 0;
            for (int i = size; i-- > 0;) n = n << 8 | object.at(at + static_cast<std::size_t>(i));
            return n;
        };
        for (std::size_t header = 20; header < 20 + 40 * number(2, 2); header += 40)
            if (object.at(header) == '.' && object.at(header + 1) == 't' && number(header + 16, 4) != 0) return std::span(object).subspan(number(header + 20, 4), number(header + 16, 4));
        return {};
    }
    bool holds(std::initializer_list<std::uint8_t> bytes) const {
        const std::span<const std::uint8_t> all = code();
        return std::search(all.begin(), all.end(), bytes.begin(), bytes.end()) != all.end();
    }
};

Made made_of(const std::string& source, const std::vector<std::string>& switches) {
    Made made;
    Host host;
    host.read = [&](const std::string& path) { return path == "a.c" ? std::optional(source) : std::nullopt; };
    host.write = [&](const std::string&, const std::vector<std::uint8_t>& bytes) {
        made.object = bytes;
        return true;
    };
    host.cpp = [](Unit& unit, const std::string& path) { return cplusplus::make_cpp_parts(unit, path); };
    host.generators_32 = {[](cb::build::codegen16::Function& f) { return cb::build::codegen32::generate(f); }, [](cb::build::codegen32::whole::Function& f) { return cb::build::codegen32::whole::generate(f); },
                          [](cb::build::codegen32::whole::Function& f) { return cb::build::codegen32::whole::is_better_in_loops(f); }};
    std::vector<std::string> arguments = switches;
    arguments.insert(arguments.end(), {"/c", "/Zl", "a.c"});
    made.said = compile(CommandLine::parse(arguments, Machine::Bits32, host.read), host).out;
    return made;
}

}  // namespace

CB_TEST("front_lower_whole.every_kind_of_c_is_taken", [] {
    for (const char* source : {
             "double f(double a, float b) { return a * b + 1.5; }",
             "__int64 f(__int64 a, unsigned __int64 b) { return a / 3 + (__int64)(b >> 5) - (a < 0); }",
             "struct s { int v[5]; } g; struct s f(struct s a, int n) { struct s b; b = n ? a : g; b.v[n]++; return b; } int h(void) { return f(g, 1).v[2]; }",
             "struct b { unsigned a : 3, b : 7; int c : 5; }; int f(struct b *p, int v) { struct b x = { 1, 2, v }; return (p->b = v) + p->c++ + x.c; }",
             "int f(float a) { switch ((__int64)a) { case 0x100000000i64: return 1; default: return 2; } }",
             "__declspec(thread) int t = 3; int f(void) { return t++; }",
             "void *_alloca(unsigned); double sqrt(double); int f(int n) { char *p = _alloca(n); int z[40] = { 1 }; p[0] = 0; return p[n - 1] + z[n] + (int)sqrt(n); }",
             "volatile int v; void f(void) { v; }",
             "int f(a, b) float a; char b; { return (int)(a + b); }",
         })
        for (const char* how : {"/O2", "/O1", "/Od"}) {
            const Made m = made_of(source, {how});
            CB_CHECK_EQ(m.said, std::string("a.c\n"));
            CB_CHECK(m.has("_f"));
        }
});

// What is volatile, named by assembly or read after setjmp stays in memory, and everything else has registers: the code is shorter than without optimization.
CB_TEST("front_lower_whole.other_variables_have_registers_beside_one_that_stays", [] {
    for (const char* source : {
             "volatile int v; extern int g(int); __int64 f(int n) { int i, s = 0; __int64 a = n; for (i = 0; i < n; i++) s += g(i) * i; v = s; return a + v; }",
             "void *_alloca(unsigned); extern int g(int); int f(int n) { char *p = (char *)_alloca(n); int i, s = 0; for (i = 0; i < n; i++) s += g(i) * i; return s + p[1]; }",
             "extern int g(int); int f(int n) { int i, s = 0, k; for (i = 0; i < n; i++) s += g(i) * i; __asm mov k, 5\n return s + k; }",
             "extern int g(int); __int64 f(int n) { int i, s = 0; int b[2000]; for (i = 0; i < n; i++) s += g(i) * i; b[n] = s; return (__int64)s + b[2]; }",
         })
        for (const char* how : {"/O2", "/O1"}) {
            const Made m = made_of(source, {how});
            CB_CHECK_EQ(m.said, std::string("a.c\n"));
            CB_CHECK(m.code().size() + 6 < made_of(source, {"/Od"}).code().size());
        }
    // two readings of a volatile are two
    const auto readings = [](const char* type) {
        const Made m = made_of(std::string(type) + " int v; double d; int f(void) { d = v; return v; }", {"/O1"});
        int n = 0;
        for (std::size_t i = 0; i + 6 <= m.code().size(); ++i) n += m.code()[i] == 0xA1 || (m.code()[i] == 0xDB && m.code()[i + 1] == 0x05);
        return n;
    };
    CB_CHECK_EQ(readings("volatile"), 2);
    // the registers that assembly writes are saved, and its local is where its bytes say: [ebp-4]
    const Made code = made_of("int f(int n) { int k; __asm { mov esi, n\n mov k, esi }\n return k; }", {"/O2"});
    CB_CHECK(code.holds({0x56}) && code.holds({0x8B, 0x75, 0x08, 0x89, 0x75, 0xFC}) && code.holds({0x5E, 0xC9, 0xC3}));
});

// /Oy-: EBP is the frame's in every function that names something on the stack.
CB_TEST("front_lower_whole.a_frame_that_is_asked_for", [] {
    for (const char* how : {"/O2", "/O1"}) {
        CB_CHECK(made_of("int f(int x) { return x + 1; }", {how, "/Oy-"}).holds({0x55, 0x8B, 0x44, 0x24, 0x08, 0x8B, 0xEC, 0x40, 0x5D, 0xC3}));
        CB_CHECK(!made_of("int f(int x) { return x + 1; }", {how}).holds({0x55}));
        CB_CHECK(!made_of("extern int g(int); void f(int unused) { g(1); }", {how, "/Oy-"}).holds({0x8B, 0xEC}));
        CB_CHECK(made_of("extern __int64 g(int); __int64 f(int n) { return g(n) + n; }", {how, "/Oy-"}).holds({0x8B, 0xEC}));
    }
});

CB_TEST("front_lower_whole.try_has_its_table", [] {
    const Made m = made_of("extern int g(void); int f(int n) { __try { __try { if (n) return 1; g(); } __finally { n = g(); } } __except (g()) { n++; } return n; }", {"/O2"});
    CB_CHECK_EQ(m.said, std::string("a.c\n"));
    CB_CHECK(m.has("__except_handler3") && m.has("__local_unwind2") && m.has(".rdata"));
});

CB_TEST("front_lower_whole.a_function_with_exceptions_has_variables_in_registers", [] {
    const std::string loop = "extern int g(int); int f(int n) { int i, s = 0; for (i = 0; i < n; i++) s += g(i) * i; __try { g(s); } __except (1) { return n; } return s; }";
    for (const char* how : {"/O2", "/O1", "/Ox"}) {
        const Made m = made_of(loop, {how});
        CB_CHECK(!m.code().empty());
        auto itself = m.code();
        while (!itself.empty() && itself.back() == 0x90) itself = itself.first(itself.size() - 1);     // (/Ox fills a function up to 16 bytes, /Od does not)
        CB_CHECK(itself.size() + 20 < made_of(loop, {"/Od"}).code().size());
        CB_CHECK(m.holds({0xC9, 0xC3}));
        // what a handler reads is in memory when the call may raise something
        CB_CHECK(made_of("extern int g(int); int f(void) { int last = 5; __try { g(1); last = 6; g(2); last = 7; } __except (1) { return last; } return 0; }", {how}).holds({6, 0, 0, 0}));
        // the last call of a function that has its frame to take down is no jump
        CB_CHECK(!made_of("extern void g(int); void f(int n) { __try { g(n); } __finally { n = 0; } g(n); }", {how}).holds({0xE9, 0, 0, 0, 0}));
    }
});

// Two branches that end in copies of 128 and of 129 bytes, or in calls of two __finally blocks: their last instructions are not the same.
CB_TEST("front_lower_whole.ends_that_differ_in_their_bytes_are_not_joined", [] {
    const auto times = [](const Made& m, const std::vector<std::uint8_t>& bytes) {
        int n = 0;
        const auto code = m.code();
        for (auto at = code.begin(); (at = std::search(at, code.end(), bytes.begin(), bytes.end())) != code.end(); ++at) ++n;
        return n;
    };
    const Made copies = made_of("struct a { char c[128]; }; struct b { char c[129]; }; void f(int k, void *to, void *from) { if (k) *(struct a *)to = *(struct a *)from; else *(struct b *)to = *(struct b *)from; }", {"/O1"});
    CB_CHECK_EQ(times(copies, {0xF3, 0xA5}), 2);       // rep movsd
    CB_CHECK_EQ(times(copies, {0xF3, 0xA5, 0xA4}), 1);
    const std::string each = "extern int g(int); int n; void f(int k) { if (k) { __try { g(1); } __finally { n += 100; } } else { __try { g(2); } __finally { n += 5000; } } }";
    const Made blocks = made_of(each, {"/O1"});
    // a call of each block, and none of anything else: call rel32 whose distance is not left to the linker
    int calls = 0;
    const auto code = blocks.code();
    for (std::size_t i = 0; i + 5 <= code.size(); ++i) calls += code[i] == 0xE8 && (code[i + 1] | code[i + 2] | code[i + 3] | code[i + 4]) != 0 && code[i + 3] == code[i + 4] && (code[i + 4] == 0 || code[i + 4] == 0xFF);
    CB_CHECK_EQ(calls, 2);
});

// What is no float has registers beside those that are; what the coprocessor reads or writes is in memory.
CB_TEST("front_lower_whole.a_function_with_floats_has_variables_in_registers", [] {
    const std::string sum = "double f(double *p, int n) { double s = 0; int i; for (i = 0; i < n; i++) s += p[i]; return s; }";
    const std::string count = "int f(float *p, int n, float limit) { int i, c = 0; for (i = 0; i < n; i++) if (p[i] > limit) c++; else if (p[i] == limit) c += 100; return c; }";
    for (const std::string& source : {sum, count})
        for (const char* how : {"/O2", "/O1", "/Ox"}) {
            const Made m = made_of(source, {how});
            CB_CHECK(!m.code().empty());
            if (how == std::string("/O1")) CB_CHECK(m.code().size() + 10 < made_of(source, {"/Od"}).code().size());
            CB_CHECK(m.holds({0xF6, 0xC4}) == (source == count));      // test ah,...: right behind fnstsw ax
        }
    // the number is in memory before it is loaded
    CB_CHECK(made_of("double f(int a) { return a * 3; }", {"/O2"}).holds({0xDB, 0x44, 0x24}) || made_of("double f(int a) { return a * 3; }", {"/O2"}).holds({0xDB, 0x45}));
});

// A loop asks at its end whether it goes on: for speed the test stands in front of it once more, for size there is a jump to the one test, and neither where the first answer is known.
CB_TEST("front_lower_whole.a_loop_is_tested_at_its_end", [] {
    const auto count = [](const Made& m, std::uint8_t byte) { return std::ranges::count(m.code(), byte); };
    const std::string open = "extern double g; void f(int n) { while (n < 77) { g = g + 1; n = n * 3; } }";
    CB_CHECK_EQ(count(made_of(open, {"/O2"}), 77), 2);      // cmp n,77
    CB_CHECK_EQ(count(made_of(open, {"/O1"}), 77), 1);
    const std::string known = "extern double g; void f(void) { int n; for (n = 1; n < 77; n = n * 3) g = g + 1; }";
    for (const char* how : {"/O2", "/O1"}) {
        const Made m = made_of(known, {how});
        CB_CHECK_EQ(count(m, 77), 1);
        CB_CHECK_EQ(count(m, 0xEB), 0);
    }
});

// Loops that fill or copy are string instructions, as with Visual C++ 2.0. What would come out differently stays a loop.
CB_TEST("front_lower_whole.filling_and_copying_loops_are_string_instructions", [] {
    const std::string names = "extern char c[], d[]; extern short s[]; extern int a[], b[], n; extern volatile int v[];\n";
    const auto is = [&](const std::string& body, const char* how, std::initializer_list<std::uint8_t> bytes) { return made_of(names + body, {how}).holds(bytes); };
    const auto has_none = [&](const std::string& body, const char* how) { return !is(body, how, {0xF3, 0xA4}) && !is(body, how, {0xF3, 0xA5}) && !is(body, how, {0xF3, 0xAA}) && !is(body, how, {0xF3, 0xAB}); };
    for (const char* how : {"/O2", "/O1", "/Ox"}) {
        CB_CHECK(is("void f(void) { int i; for (i = 0; i < 1000; i++) a[i] = 0; }", how, {0xB9, 0xE8, 0x03, 0, 0, 0xF3, 0xAB}));      // mov ecx,1000; rep stosd
        CB_CHECK(is("void f(void) { int i; for (i = 999; i >= 0; i--) a[i] = 0; }", how, {0xB9, 0xE8, 0x03, 0, 0, 0xF3, 0xAB}));
        CB_CHECK(is("void f(void) { int *p; for (p = a; p < a + 1000; p++) *p = 0; }", how, {0xB9, 0xE8, 0x03, 0, 0, 0xF3, 0xAB}));
        CB_CHECK(is("void f(int k) { int i; for (i = 0; i < k; i++) a[i] = b[i]; }", how, {0xF3, 0xA5}));
        CB_CHECK(is("void f(int *p, int k) { while (k > 0) { *p = 7; p = p + 1; k--; } }", how, {0xF3, 0xAB}));
        CB_CHECK(has_none("void f(int k) { int i; for (i = 0; i < k; i++) a[i + 1] = a[i]; }", how));      // each one is the first one
        CB_CHECK(has_none("void f(int k) { int i; for (i = 0; i < k; i++) v[i] = 0; }", how));
        CB_CHECK(has_none("void f(int *p) { int i; for (i = 0; i < n; i++) p[i] = 0; }", how));            // n may be one of them
        CB_CHECK(has_none("void f(int k) { int i; __try { for (i = 0; i < k; i++) a[i] = 0; } __except (1) { n = i; } }", how));
        CB_CHECK(has_none("void f(int k) { int i = 0; do a[i++] = 0; while (i < k); }", how));             // once at least
    }
    CB_CHECK(is("void f(int k) { int i; for (i = 0; i < k; i++) c[i] = 1; }", "/O2", {0xF3, 0xAB, 0x8B, 0xCA, 0x83, 0xE1, 0x03, 0xF3, 0xAA}));
    CB_CHECK(is("void f(int k) { int i; for (i = 0; i < k; i++) s[i] = 1; }", "/O2", {0xD1, 0xE9, 0xF3, 0xAB, 0x13, 0xC9, 0xF3, 0x66, 0xAB}));
    // by pointers the bytes go one after the other, and only where that is the shortest
    const std::string by_pointers = "void f(char *p, char *q, int k) { int i; for (i = 0; i < k; i++) p[i] = q[i]; }", downwards = "void f(char *p, char *q, int k) { while (k-- > 0) p[k] = q[k]; }";
    CB_CHECK(has_none(by_pointers, "/O2") && is(by_pointers, "/O1", {0xF3, 0xA4}));
    CB_CHECK(has_none(downwards, "/O2") && is(downwards, "/O1", {0xFD, 0xF3, 0xA4, 0xFC}));
    CB_CHECK(has_none("void f(int k) { int i; for (i = 0; i < k; i++) a[i] = 0; }", "/Od"));
});

// An address with a product in it goes along with the loop's counter: no product is made in the loop.
CB_TEST("front_lower_whole.addresses_go_along_with_the_counter", [] {
    const std::string inner = "extern double a[60][60], b[60][60]; double f(int i, int j) { double t = 0; int k; for (k = 0; k < 60; k++) t += a[i][k] * b[k][j]; return t; }";
    const Made m = made_of(inner, {"/O2"});
    CB_CHECK_EQ(std::ranges::count(m.code(), 0x69), 1);      // imul of i, in front of the loop
    const std::string both = "struct r { double x, y; int k; }; extern struct r t[]; void f(int n) { int i; for (i = 0; i < n; i++) t[i].x += t[i].y * 0.5; }";
    for (const char* how : {"/O2", "/O1"}) CB_CHECK(made_of(both, {how}).holds({0x83, 0xC0, 0x18}) || made_of(both, {how}).holds({0x83, 0xC1, 0x18}) || made_of(both, {how}).holds({0x83, 0xC2, 0x18}));
    // (a counter that is changed in another way too stays as it is)
    const std::string other = "struct r { double x, y; int k; }; extern struct r t[]; int g(int); void f(int n) { int i; for (i = 0; i < n; i++) { t[i].x += t[i].y * 0.5; i = g(i); } }";
    CB_CHECK(!made_of(other, {"/O2"}).holds({0x83, 0xC0, 0x18}) && !made_of(other, {"/O2"}).holds({0x83, 0xC6, 0x18}));
});

// Loops of integers too, which the optimizing generator would have multiply each time; where size counts, the shorter code of the two is taken.
CB_TEST("front_lower_whole.addresses_of_integers_go_along_too", [] {
    const std::string records = "struct r { int x, y, k; }; extern struct r t[]; int f(int n) { int i, s = 0; for (i = 0; i < n; i++) s += t[i].x ^ t[i].y; return s; }";
    const auto steps_by_12 = [](const Made& m) { return m.holds({0x83, 0xC0, 0x0C}) || m.holds({0x83, 0xC1, 0x0C}) || m.holds({0x83, 0xC2, 0x0C}) || m.holds({0x83, 0xC6, 0x0C}); };
    CB_CHECK(steps_by_12(made_of(records, {"/O2"})));
    const std::string plain = "extern int t[]; int f(int n) { int i, s = 0; for (i = 0; i < n; i++) s += t[i]; return s; }";
    CB_CHECK(made_of(plain, {"/O1"}).code().size() <= 32);
});

// A double that an innermost loop works on is on the coprocessor's stack there, but with /Op, across a call, and where an exception may want it.
CB_TEST("front_lower_whole.a_loop_keeps_its_floats_on_the_stack", [] {
    const auto keeps = [](const std::string& source, const std::vector<std::string>& how) { return made_of(source, how).holds({0xD9, 0xC0, 0xD8, 0xC9}); };      // fld st(0); fmul st,st(1)
    const std::string square = "double f(double x, int n) { while (n > 0) { x = x * x; n--; } return x; }";
    CB_CHECK(keeps(square, {"/O2"}) && keeps(square, {"/O1"}) && keeps(square, {"/Ox"}));
    CB_CHECK(!keeps(square, {"/O2", "/Op"}) && !keeps(square, {"/Od"}));
    CB_CHECK(!keeps("int g(int); double f(double x, int n) { while (n > 0) { x = x * x; n = g(n); } return x; }", {"/O2"}));
    CB_CHECK(!keeps("double f(double a, int n) { volatile double x = a; while (n > 0) { x = x * x; n--; } return x; }", {"/O2"}));
    CB_CHECK(!keeps("double f(double x, int n) { __try { while (n > 0) { x = x * x; n--; } } __except (1) { x = 0; } return x; }", {"/O2"}));
    // (what is copied to memory is there)
    CB_CHECK(!keeps("extern double g; double f(double x, int n) { while (n > 0) { x = x * x; g = x; n--; } return x; }", {"/O2"}));
});

// x / 3 is x * (1 / 3), but with /Op, and not where 1 / c is no number like others.
CB_TEST("front_lower_whole.a_division_by_a_number_is_a_product", [] {
    const auto divides = [](const std::string& by, const char* how) {
        const Made m = made_of("double f(double x) { return x / " + by + "; }", {"/O2", how});
        const std::span<const std::uint8_t> code = m.code();
        const auto at = std::ranges::find(code, 0xDC);
        return at != code.end() && at + 1 != code.end() && (at[1] >> 3 & 7) == 6;      // fdiv; fmul has 1
    };
    CB_CHECK(!divides("3", "/Ob1") && !divides("-0.1", "/Ob1"));
    CB_CHECK(divides("3", "/Op") && divides("1e-320", "/Ob1") && divides("1e308", "/Ob1"));
});

// A float whose bits the loop tests is stored before (fstp / cmp), while the sum stays on the stack (faddp): as Visual C++ 2.0 has it.
CB_TEST("front_lower_whole.a_float_whose_bits_a_loop_tests_is_in_memory", [] {
    const std::string head = "struct g { float a, b; struct g *next; }; float f(struct g *p) { float sum = 1, t; while (p) { t = p->a * p->b; if (";
    for (const char* how : {"/O1", "/O2"}) {
        const Made made = made_of(head + "*(int *)&t > 0) sum = t * p->a + sum; p = p->next; } return sum; }", {how});
        CB_CHECK_EQ(made.said.find("error"), std::string::npos);
        CB_CHECK(made.holds({0xDE, 0xC1}));
    }
});

// *p; reads what is there when it is volatile: mov eax,[ebp+8] / mov eax,[eax]
CB_TEST("front_lower_whole.a_volatile_place_alone_is_read", [] {
    CB_CHECK(made_of("int f(volatile int *p) { __try { *p; } __except (1) { return 1; } return 0; }", {"/Od"}).holds({0x8B, 0x45, 0x08, 0x8B, 0x00}));
    CB_CHECK(!made_of("int f(int *p) { __try { *p; } __except (1) { return 1; } return 0; }", {"/Od"}).holds({0x8B, 0x45, 0x08, 0x8B, 0x00}));
});

CB_TEST("front_lower_whole.what_is_not_taken_is_an_error", [] {
    CB_CHECK(made_of("int f(int n) { __try { __asm { jmp out } } __finally { n = 0; } out: return n; }", {"/O2"}).said.find("error C1001") != std::string::npos);
});

CB_TEST("front_lower_whole.jumps_out_of_blocks_and_into_them", [] {
    CB_CHECK_EQ(made_of("int f(int n) { __try { n++; } __finally { return n; } }", {"/O2"}).said, std::string("a.c\n"));
    CB_CHECK_EQ(made_of("int f(int n) { __try { n++; } __finally { if (n) goto out; } n = 3; out: return n; }", {"/O2"}).said, std::string("a.c\n"));
    CB_CHECK_EQ(made_of("int f(int n) { switch (n) { case 1: __try { case 2: n++; } __finally { n--; } } return n; }", {"/O2"}).said, std::string("a.c\n"));
    CB_CHECK(made_of("int f(int n) { if (n) goto in; __try { in: n++; } __finally { n--; } return n; }", {"/O2"}).said.find("C2705") != std::string::npos);
    CB_CHECK(made_of("int f(int n) { if (n) goto in; __try { n++; } __except (1) { in: n--; } return n; }", {"/O2"}).said.find("C2705") != std::string::npos);
});

// A function with a cleanup and a handler, as the C++ part leaves it, and the table that says where they are.
CB_TEST("front_lower_whole.a_frame_of_cpp_and_its_table", [] {
    Unit unit(Target::of_switches("/Ox", Machine::Bits32));
    Preprocessor before(unit, [](const std::string&) { return std::nullopt; });
    Parser parser(unit, before.run("int f(void) { int x; x = 1; { x = 0x22; } { x = 0x33; } end: return x; }\nint table[3] = { 1, 2, 3 };\n", "a.c"));
    parser.parse_unit();
    CB_CHECK_EQ(unit.defined.size(), 2U);
    auto* const f = static_cast<FunctionDeclaration*>(unit.defined[0]);
    auto* const table = static_cast<VariableDeclaration*>(unit.defined[1]);
    std::vector<Statement*>& body = f->body->statements;
    CB_CHECK_EQ(body.size(), 5U);

    auto* const frame = unit.arena.make<CppFrame>();
    frame->table = table;
    frame->cleanups = {static_cast<CompoundStatement*>(body[2])};
    frame->handlers = {{static_cast<CompoundStatement*>(body[3]), false}};
    auto* const left = unit.arena.make<EndCatchStatement>();
    left->target = static_cast<LabelStatement*>(body[4])->label;
    frame->handlers[0].body->statements.push_back(left);
    f->frame = frame;
    for (const int n : {0, 1}) {
        auto* const state = unit.arena.make<StateExpression>();
        state->state = n - 1;
        state->type = {unit.types.basic(TypeKind::Void), {}};
        auto* const s = unit.arena.make<ExpressionStatement>();
        s->expression = state;
        body[static_cast<std::size_t>(2 + n)] = s;
    }
    using Of = FramePlaceExpression::Of;
    const Declaration* const x = static_cast<DeclarationStatement*>(body[0])->declarations.at(0);
    std::size_t at = 0;
    for (const Of of : {Of::Cleanup, Of::Handler, Of::Local}) {
        auto* const place = unit.arena.make<FramePlaceExpression>();
        place->of = of;
        place->function = f;
        place->local = as<VariableDeclaration>(x);
        table->initializer->elements.at(at++).value->value = place;
    }

    Generators generators;
    generators.optimizing = [](cb::build::codegen16::Function& g) { return cb::build::codegen32::generate(g); };
    generators.whole = [](cb::build::codegen32::whole::Function& g) { return cb::build::codegen32::whole::generate(g); };
    ModuleOptions options;
    options.source = "a.c";
    const ObjectFile made = make_module(unit, options, generators);
    CB_CHECK_EQ(unit.diagnostics.all().size(), 0U);
    const auto section = [&](std::string_view name) -> const ObjectFile::Section& {
        for (const ObjectFile::Section& s : made.sections)
            if (s.name == name) return s;
        throw std::runtime_error("no such section");
    };
    const std::vector<std::uint8_t>&code = section(".text").bytes, &data = section(".data").bytes;
    const auto number = [&](std::size_t from) { return data.at(from) | data.at(from + 1) << 8 | data.at(from + 2) << 16 | static_cast<std::uint32_t>(data.at(from + 3)) << 24; };
    // mov dword ptr [ebp-20],0x22 (0x33): the bodies are where the table says, and x where it says
    for (const std::size_t n : {0U, 1U}) {
        const std::size_t to = number(4 * n);
        CB_CHECK_EQ(int{code.at(to)}, 0xC7);
        CB_CHECK_EQ(int{code.at(to + 2)}, static_cast<int>(number(8) & 0xFF));
        CB_CHECK_EQ(int{code.at(to + 3)}, n == 0 ? 0x22 : 0x33);
    }
    CB_CHECK_EQ(section(".data").references.size(), 2U);
});

// (the bytes are Visual C++ 4.0's)
CB_TEST("front_lower_whole.assembly_has_its_short_forms", [] {
    const auto bytes = [](std::initializer_list<int> all) {
        std::string b;
        for (const int v : all) b += static_cast<char>(v);
        return b;
    };
    const auto with = [](const std::string& lines) { return made_of("int f(int x) { __asm {\n" + lines + "\n} x++; out: return x; }", {"/O2"}); };
    CB_CHECK(with("cmp x, 3\njmp short out").has(bytes({0x83, 0x7D, 0x08, 0x03, 0xEB})));
    CB_CHECK(with("mov ecx, x\njecxz out\ndec ecx\nloop out").has(bytes({0x8B, 0x4D, 0x08, 0xE3, 0x06, 0x49, 0xE2, 0x03})));
    // a place that takes one byte lies between a jump and its label
    CB_CHECK(with("again: dec x\njnz again").has(bytes({0xFF, 0x4D, 0x08, 0x75, 0xFB})));
});

// Plain classes of 1, 2, 4 and 8 bytes come back in registers in C++ too: the same source gives the same object file as in C.
CB_TEST("front_lower_whole.plain_classes_come_back_as_in_c", [] {
    const std::string source = "#ifdef __cplusplus\nextern \"C\" {\n#endif\ntypedef struct { char a; } A; typedef struct { short a; } B; typedef struct { int a; } C; typedef struct { int a, b; } D; typedef struct { int a, b, c; } E;\n"
                               "A a(int n) { A r; r.a = (char)n; return r; } B b(int n) { B r; r.a = (short)n; return r; } C c(int n) { C r; r.a = n; return r; } D d(int n) { D r; r.a = r.b = n; return r; }\n"
                               "E e(int n) { E r; r.a = r.b = r.c = n; return r; }\n#ifdef __cplusplus\n}\n#endif\n";
    for (const char* how : {"/O2", "/Od"}) {
        const Made c = made_of(source, {how, "/TC"}), cpp = made_of(source, {how, "/TP"});
        CB_CHECK_EQ(c.said, std::string("a.c\n"));
        CB_CHECK_EQ(cpp.said, std::string("a.c\n"));
        CB_CHECK(c.object == cpp.object);
    }
});

CB_TEST("front_lower_whole.arguments_in_registers_of_their_own", [] {
    const auto has = [](const Made& m, std::initializer_list<std::uint8_t> bytes) { return std::search(m.object.begin(), m.object.end(), bytes.begin(), bytes.end()) != m.object.end(); };
    const std::string shift = "#pragma aux shift \"_*\" parm caller [eax] [ecx] [edx] value [eax] modify exact [eax ecx edx];\nint shift(int, int, int);\n";
    for (const char* how : {"/O2", "/O1", "/Od"}) {
        const Made m = made_of(shift + "int f(int a, int b, int c) { return shift(a, b, c); }", {how});
        CB_CHECK_EQ(m.said, std::string("a.c\n"));
        // mov eax/ecx/edx, [the arguments]: none of them is pushed
        CB_CHECK(has(m, {0x8B, 0x55}) || has(m, {0x8B, 0x54, 0x24}));
        CB_CHECK(!has(m, {0xFF, 0x75}) && !has(m, {0xFF, 0x74, 0x24}));
        CB_CHECK_EQ(made_of(shift + "int shift(int a, int n, int b) { while (n--) a = a >> 1 | (b & 1) << 31; return a; }", {how}).said, std::string("a.c\n"));
        CB_CHECK_EQ(made_of("#pragma aux g parm caller [eax] [ecx] value [eax] modify exact [eax ecx];\nint g();\nint f(int a) { return g(a, 5); }", {how}).said, std::string("a.c\n"));
        // ECX alone is `this`, the rest on the stack
        const Made method = made_of("#pragma aux m parm routine [ecx];\nint m(void *, int);\nint f(void *p) { return m(p, 5); }", {how});
        CB_CHECK_EQ(method.said, std::string("a.c\n"));
        CB_CHECK(has(method, {0x6A, 0x05}));
    }
    CB_CHECK(made_of("#pragma aux g parm [eax edx];\nint g(__int64);\nint f(void) { return g(1); }", {"/O2"}).said.find("C1001") != std::string::npos);
});

CB_TEST("front_lower_whole.numbers_and_based_of_32_bits", [] {
    CB_CHECK_EQ(made_of("unsigned __int64 a = 0xFFULL; __int64 b = 5ll; int f[sizeof(1uLL) == 8 ? 1 : -1];", {"/O2"}).said, std::string("a.c\n"));
    CB_CHECK(made_of("int a = 5lL;", {"/O2"}).said.find("C2059") != std::string::npos);
    // (a segment's name is 16-bit C)
    CB_CHECK(made_of("int __based(__segname(\"X\")) x = 5;", {"/O2"}).said.find("a.c(1) : error C2065: '__segname'") != std::string::npos);
    CB_CHECK(made_of("int q; int __based(q) *p;", {"/O2"}).said.find("a.c(1) : error C2213: 'q'") != std::string::npos);
    CB_CHECK_EQ(made_of("char *q; int __based(q) *p; int __based(void) *v; int f(void) { return *p; }", {"/O2"}).said, std::string("a.c\n"));
});

// Sizes as Visual C++ 2.0 has them.
CB_TEST("front_lower_whole.pointers_to_members_in_their_own_class", [] {
    const auto is = [](const std::string& classes, const std::string& type, int size) {
        CB_CHECK_EQ(made_of("struct P { int x; }; struct Q { int y; };\n" + classes + "\nint t[sizeof(" + type + ") == " + std::to_string(size) + " ? 1 : -1];", {"/O2", "/TP"}).said, std::string("a.c\n"));
    };
    is("struct A { int A::*d; int (A::*f)(int); };", "A", 8);
    is("struct A : P, Q { int A::*d; int (A::*f)(int); };", "A", 24);
    is("struct A : virtual P { int (A::*f)(); };", "A", 28);
    is("struct A : virtual P { int A::*d; };", "A", 20);
    // a table's pointer before the base: it makes the pointer longer, unless one was made before that was known
    is("struct A : P { virtual void v(); };", "int (A::*)()", 8);
    is("struct A : P { virtual void v(); int (A::*f)(); };", "A", 12);
    is("struct A : P { virtual void v(); void f(int (A::*p)()); };", "int (A::*)()", 4);
    is("struct A : virtual P { }; struct B { int c; int (A::*f[2])(); int d; };", "B", 40);
    is("class __multiple_inheritance G; struct B { int c; int (G::*f)(); };", "B", 16);
    CB_CHECK(made_of("struct F; int F::*d;", {"/O2", "/TP"}).said.find("error C2644") != std::string::npos);
});

// Names of a decompiler's: the variable is what the register holds, at the entry or after a call.
CB_TEST("front_lower_whole.what_is_left_in_a_register", [] {
    const auto has = [](const Made& m, std::initializer_list<std::uint8_t> bytes) { return std::search(m.object.begin(), m.object.end(), bytes.begin(), bytes.end()) != m.object.end(); };
    // mov [ecx+4], edx or the like: from EDX, with nothing put in it
    const std::string after = "__int64 g(void);\nvoid f(int *p) { int extraout_EDX; p[0] = (int)g(); p[1] = extraout_EDX; }";
    CB_CHECK(has(made_of(after, {"/O1"}), {0x89, 0x51, 0x04}));
    // a try makes it the general generator's: no 0 is stored
    CB_CHECK(!has(made_of("__int64 g(void);\nvoid f(int *p) { int extraout_EDX; __try { g(); } __finally { p[1] = 5; } p[2] = extraout_EDX; }", {"/O1"}), {0xC7, 0x40, 0x08, 0x00, 0x00, 0x00, 0x00}));
    // or al,1 / ret: the rest of EAX as it came
    const Made entered = made_of("int f(void) { int in_EAX; return in_EAX | 1; }", {"/O1"});
    CB_CHECK(has(entered, {0x0C, 0x01, 0xC3}));
    // one that has a value is a variable as any other
    CB_CHECK(has(made_of("int f(void) { int in_EAX = 5; return in_EAX; }", {"/O1"}), {0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3}));
});

// A rebuilt module's: the C does not say who takes the arguments off the stack, so ESP is set again behind the call.
CB_TEST("front_lower_whole.a_call_that_may_take_its_arguments", [] {
    const auto sets_stack = [](const std::string& c, const std::vector<std::string>& how) {
        const Made m = made_of("typedef int code(); extern code *p; int __cdecl g(); int __stdcall h(int);\n" + c, how);
        constexpr std::array<std::uint8_t, 2> kFromEbp{0x8D, 0x65}, kIsEbp{0x8B, 0xE5};      // lea esp,[ebp-n], or mov esp,ebp where nothing is below it
        const auto has = [&m](const std::array<std::uint8_t, 2>& bytes) { return std::search(m.object.begin(), m.object.end(), bytes.begin(), bytes.end()) != m.object.end(); };
        return has(kFromEbp) || has(kIsEbp);
    };
    CB_CHECK(sets_stack("int f(int x) { return (*p)(x) + x; }", {"/O1", "/Oh", "/NF"}));
    CB_CHECK(sets_stack("int f(int x) { return ((int (*)())h)(x) + x; }", {"/O1", "/Oh", "/NF"}));
    CB_CHECK(!sets_stack("int f(int x) { return g(x) + x; }", {"/O1", "/Oh", "/NF"}));      // (its own declaration says it)
    CB_CHECK(!sets_stack("int f(int x) { return ((int (__stdcall *)(int))p)(x) + x; }", {"/O1", "/Oh", "/NF"}));
    CB_CHECK(!sets_stack("int f(int x) { return (*p)(x) + x; }", {"/O1"}));
});

// setjmp's name is _setjmp in the library's header; what is called is _setjmp3, with what longjmp needs to leave the blocks of __try (as cl 2.0 and 4.0).
CB_TEST("front_lower_whole.setjmp_is_told_the_try", [] {
    const std::string head = "int __cdecl _setjmp(int *); int __cdecl _setjmpex(int *); int b[16]; int g(int);\n";
    const auto count = [](const Made& m, const std::string& text) {
        int n = 0;
        const std::string all(m.object.begin(), m.object.end());
        for (std::size_t at = all.find(text); at != std::string::npos; at = all.find(text, at + 1)) ++n;
        return n;
    };
    for (const char* const how : {"/O2", "/O1", "/Od"}) {
        for (const char* const version : {"/vc20", "/vc40"}) {
            const Made plain = made_of(head + "int f(int x) { return _setjmp(b) ? x : g(x); }", {how, version});
            CB_CHECK_EQ(plain.said, std::string("a.c\n"));
            CB_CHECK(plain.has("__setjmp3") && !plain.has("__seh_longjmp_unwind"));
            CB_CHECK(plain.holds({0x6A, 0x00, 0x68, 0x00, 0x00, 0x00, 0x00, 0xE8}));    // push 0 / push offset b / call
            // The level of the block it stands in, or -1: behind them, in a handler, in the second of two, in one within another.
            const auto level = [&](const std::string& body, std::uint8_t number) {
                const Made m = made_of(head + "int f(int x) { " + body + " return x; }", {how, version});
                CB_CHECK_EQ(m.said, std::string("a.c\n"));
                CB_CHECK_EQ(count(m, "__seh_longjmp_unwind@4"), 1);
                CB_CHECK(m.holds({0x6A, number, 0x68, 0x00, 0x00, 0x00, 0x00, 0x6A, 0x02, 0x68, 0x00, 0x00, 0x00, 0x00, 0xE8}));
            };
            level("__try { x = _setjmp(b); } __finally { g(1); }", 0);
            level("__try { g(1); } __finally { g(2); } x = _setjmp(b);", 0xFF);
            level("__try { g(1); } __except (1) { x = _setjmp(b); }", 0xFF);
            level("__try { g(1); } __finally { g(2); } __try { x = _setjmp(b); } __except (1) { g(3); }", 1);
            level("__try { __try { g(1); } __finally { x = _setjmp(b); } } __except (1) { g(3); }", 0);
            level("if (x) { __try { __try { x = _setjmp(b); } __finally { g(2); } } __except (1) { g(3); } }", 1);
        }
        // Not through a pointer, not _setjmpex, not in a module that is rebuilt.
        CB_CHECK(!made_of(head + "int f(void) { int (__cdecl *p)(int *) = _setjmp; return p(b); }", {how}).has("__setjmp3"));
        CB_CHECK(!made_of(head + "int f(void) { return _setjmpex(b); }", {how}).has("__setjmp3"));
        CB_CHECK(!made_of(head + "int f(void) { return _setjmp(b); }", {how, "/NF"}).has("_setjmp3"));
    }
});
