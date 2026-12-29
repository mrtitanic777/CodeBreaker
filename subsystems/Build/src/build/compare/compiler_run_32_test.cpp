#include "build/compare/compiler_run_32.hpp"

#include "core/testing.hpp"

using namespace cb::build::compare;

// What the code of our 32-bit compiler does is what Open Watcom's own does: every level of C, for size and for speed.
CB_TEST("build.compare.compiler_run_32.random_functions", [] {
    for (int level = 0; level <= static_cast<int>(kLastLevel); ++level)
        for (const std::string_view switches : {"/O1", "/O2"}) {
            const RandomFunctions program = random_functions(100 + static_cast<std::uint32_t>(level), static_cast<Level>(level));
            const Verdict said = difference_32(program, switches, MadeBy::OpenWatcom);
            CB_CHECK_EQ(said.differs, std::string());
        }
});

// An unsigned number divided by a variable that is known to be a power of two. (Open Watcom's generator shifted its sign in.)
CB_TEST("build.compare.compiler_run_32.unsigned_divided", [] {
    RandomFunctions program;
    program.source =
        "unsigned f0(unsigned a) { unsigned b = 16; return a / b; }\n"
        "unsigned f1(unsigned a) { unsigned b = 127; return a / ((b & 15) + 1); }\n"
        "unsigned f2(unsigned a) { unsigned b = 2; return a / b; }\n"
        "int f3(int a) { int b = 8; return a / b; }\n"
        "unsigned f4(unsigned a) { unsigned b = 8; return a % b; }\n";
    for (int f = 0; f <= 4; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.parameters = 1;
        for (const std::uint32_t a : {0x80000010U, 0xFFFFFFF1U, 100U}) program.calls.push_back({f, {a}});
    }
    for (const std::string_view switches : {"/O1", "/O2"}) CB_CHECK_EQ(difference_32(program, switches, MadeBy::OpenWatcom).differs, std::string());
});

// A signed char as an unsigned short, and that as an int: the upper half is zeros. (Open Watcom's generator made one conversion of the two, with the
// sign in the upper half; ours never did, so the two were not alike.)
CB_TEST("build.compare.compiler_run_32.conversions_joined", [] {
    RandomFunctions program;
    program.source =
        "extern unsigned u0;\n"
        "void f0(char *p, int a) { *p = (char)a; }\n"
        "int f1(char *p) { unsigned short v = *p; return v + 128; }\n"
        "int f2(char *p, int a) { return a - (unsigned short)*p; }\n"
        "int f3(char *p, int a) { u0 = *p; return (unsigned short)*p + a; }\n"
        "int f4(short *p, int a) { return a + (int)(unsigned short)*p; }\n"
        "int f5(unsigned char *p, int a) { return a + (int)(short)*p + (signed char)*p; }\n";
    for (int f = 0; f <= 5; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.result = f == 0 ? 0 : 4;
        made.parameters = f == 1 ? 1 : 2;
    }
    constexpr std::uint32_t kAt = 0x20060;
    for (const std::uint32_t c : {0xFDU, 0x7FU, 0x80U}) {
        program.calls.push_back({0, {kAt, c}});
        program.calls.push_back({1, {kAt}});
        for (int f = 2; f <= 5; ++f) program.calls.push_back({f, {kAt, 1000}});
    }
    for (const std::string_view switches : {"/O1", "/O2"}) {
        const Verdict said = difference_32(program, switches, MadeBy::OpenWatcom);
        CB_CHECK_EQ(said.differs, std::string());
        CB_CHECK_EQ(said.not_judged, std::string());
    }
});

// What the optimizing generator leaves to the one that takes every function (build/codegen32/whole.hpp): records as values, floats, numbers of 8 bytes,
// bit fields; /Od is all its own.
CB_TEST("build.compare.compiler_run_32.every_function", [] {
    RandomFunctions program;
    program.source =
        "struct s3 { char c[3]; }; struct s8 { int a, b; }; struct s20 { int v[5]; }; struct bits { int a : 3; unsigned b : 7; int c : 11; unsigned d : 11; };\n"
        "static struct s3 r3(struct s3 a, int k) { a.c[1] += k; return a; }\n"
        "static struct s8 r8(int a, struct s8 b) { b.a -= a; return b; }\n"
        "static struct s20 r20(struct s20 a, struct s20 *b, int i) { a.v[i & 3] = b->v[(i + 1) & 3] + i; return a; }\n"
        "void f0(struct s3 *p, int k) { p[1] = r3(p[0], k); p[2] = p[3] = p[1]; }\n"
        "int f1(struct s8 *p, int k) { p[0] = r8(k, p[1]); return p[0].a ^ r8(3, r8(k, p[2])).b; }\n"
        "int f2(struct s20 *p, int k) { struct s20 t; t = r20(p[0], p + 1, k); p[1] = k & 1 ? t : p[0]; return r20(t, p, 2).v[2]; }\n"
        "int f3(struct bits *p, int k) { int r = (p->a += k, p->a); p->b = k; p->c -= p->a; p->d ^= p->b << 3; return r + p->c++ + (p->a ? p->b : p->d); }\n"
        "int f4(double *p, int k) { p[0] = k; p[1] = p[0] * 1.5 - k / (p[0] + 2); p[2] = -(p[1] - p[0] * (p[1] + k)); return (p[1] < p[2]) + 2 * (p[1] >= p[0]) + 4 * (p[0] == k) + (p[2] ? 8 : 16); }\n"
        "int f5(float *p, int k) { p[0] = (float)k; p[1] = p[0] / 4; p[1] += k; return p[1] != p[0] || !p[0]; }\n"
        "long long f6(long long *p, int k) { p[1] = p[0] + k; p[1] -= p[2]++; p[2] = -p[1] ^ (unsigned)k; return p[1] > p[2] ? p[1] | k : ~p[2]; }\n"
        "int f7(int a, int b) { switch (a & 7) { case 0: return b; case 1: b += 3; case 2: return b * 5; case 4: return 9; case 5: return b / 7; case 6: return b % 9; } return a && b || a > 100; }\n";
    constexpr std::uint32_t kAt = 0x20060;
    for (int f = 0; f <= 7; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.result = f == 0 ? 0 : f == 6 ? 8 : 4;
        made.parameters = 2;
        for (const std::uint32_t k : {0U, 1U, 5U, 0xFFFFFFFDU, 1000U}) program.calls.push_back({f, {f == 7 ? k : kAt, f == 7 ? k + 77 : k}});
    }
    for (const std::string_view switches : {"/Od", "/O1", "/O2"}) {
        const Verdict said = difference_32(program, switches, MadeBy::OpenWatcom);
        CB_CHECK_EQ(said.differs, std::string());
        CB_CHECK_EQ(said.not_judged, std::string());
    }
});
