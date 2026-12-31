#include "build/compare/compiler_run_32.hpp"

#include <array>
#include <exception>
#include <format>
#include <vector>

#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"

using namespace cb::build::compare;

namespace {

RecordedResults& recorded() {
    static RecordedResults right(cb::testing::data_path("build/testdata/compiler_results.txt"));
    return right;
}

// Functions f0, f1... of two numbers, each called with twenty pairs: one number for all that each gives, as Visual C++ 2.0's code gives them.
void gives(const std::string& functions, const std::vector<std::uint32_t>& wanted, MadeBy maker = MadeBy::OwnFront) {
    std::string source = functions + "unsigned results[" + std::to_string(wanted.size()) + "] = {0};\n"
                         "static int kA[5] = {(int)0x80000005, -8, 0, 1, 200}, kB[4] = {0x7FFFFFF0, 1, 4, 200};\n"
                         "void start(void) { int i, j; for (i = 0; i < 5; i++) for (j = 0; j < 4; j++) { int a = kA[i], b = kB[j];\n";
    for (std::size_t f = 0; f < wanted.size(); ++f) source += "results[" + std::to_string(f) + "] = results[" + std::to_string(f) + "] * 31 + f" + std::to_string(f) + "(a, b);\n";
    source += "} }\n";
    for (const bool all_to_one : {false, true})
        for (const std::string_view switches : {"/O1", "/O2", "/O1 /Oh"}) {
            const cb::fs::ScopedTempDir folder("run32");
            const RunResult32 made = run_program_32(source, wanted.size(), switches, maker, folder.path(), {}, all_to_one);
            CB_CHECK_EQ(made.failed, std::string());
            CB_CHECK(made.results == wanted);
        }
}

// The results of a program whose `start` is these statements, by every generator and at every level.
void gives_program(const std::string& declarations, const std::vector<std::string>& values, const std::vector<std::uint32_t>& wanted) {
    std::string source = "unsigned results[" + std::to_string(wanted.size()) + "] = {0};\n" + declarations + "void start(void) {\n";
    for (std::size_t i = 0; i < values.size(); ++i) source += "results[" + std::to_string(i) + "] = (unsigned)(" + values[i] + ");\n";
    source += "}\n";
    for (const bool all_to_one : {false, true})
        for (const std::string_view switches : {"/O1", "/O2", "/Od", "/O1 /Oh"}) {
            const cb::fs::ScopedTempDir folder("run32");
            const RunResult32 made = run_program_32(source, wanted.size(), switches, MadeBy::OwnFront, folder.path(), {}, all_to_one);
            CB_CHECK_EQ(made.failed, std::string());
            CB_CHECK_EQ(made.results.size(), wanted.size());
            for (std::size_t i = 0; i < made.results.size(); ++i) CB_CHECK_EQ(std::format("{} {}: {:x}", switches, values[i], made.results[i]), std::format("{} {}: {:x}", switches, values[i], wanted[i]));
        }
}

}  // namespace

// Asked for one generator, both front ends give every function to that one: its code is not the other's.
CB_TEST("build.compare.compiler_run_32.one_generator_for_all_is_obeyed", [] {
    const std::string source = "unsigned results[1] = {0}; int f(int a, int b) { if (a > b) a = a * b + 3; return a - b; } void start(void) { results[0] = f(7, 5); }";
    for (const MadeBy maker : {MadeBy::Own, MadeBy::OwnFront}) {
        cb::Bytes objects[2];
        for (const bool all_to_one : {false, true}) {
            const cb::fs::ScopedTempDir folder("run32");
            const RunResult32 made = run_program_32(source, 1, "/O1", maker, folder.path(), {}, all_to_one);
            CB_CHECK_EQ(made.failed, std::string());
            CB_CHECK(made.results == std::vector<std::uint32_t>{33});
            objects[all_to_one ? 1 : 0] = cb::fs::read_file(folder.path() / "r.obj");
        }
        CB_CHECK_NE(objects[0].size(), objects[1].size());
    }
});

// What the code of our 32-bit compiler does is what other compilers' does: every level of C, for size, for speed and as short as it can be.
CB_TEST("build.compare.compiler_run_32.random_functions", [] {
    constexpr std::uint32_t kPrograms = 10;   // of each level
    constexpr std::array<std::string_view, 3> kSwitches{"/O1", "/O2", "/O1 /Oh"};
    constexpr std::size_t kLevels = static_cast<std::size_t>(kLastLevel) + 1, kAll = kLevels * kPrograms * kSwitches.size();
    std::vector<Verdict> said(2 * kAll);
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, said.size(), [&](std::size_t i) {
        const std::size_t level = i / (2 * kPrograms * kSwitches.size()), seed = i / (2 * kSwitches.size()) % kPrograms;
        RandomFunctions program = random_functions(static_cast<std::uint32_t>(100 + level + 1000 * seed), static_cast<Level>(level));
        program.all_to_one_generator = i % 2 != 0;   // (the generator that takes every function, and what shortens its code)
        try {
            said[i] = difference_recorded_32(program, kSwitches[i / 2 % kSwitches.size()], recorded());
        } catch (const std::exception& e) {
            said[i].differs = e.what();
        }
    });
    std::size_t judged = 0;
    for (std::size_t i = 0; i < said.size(); ++i) {
        CB_CHECK_EQ(said[i].differs.empty() ? std::string() : std::format("program {}: {}", i, said[i].differs), std::string());
        judged += said[i].not_judged.empty();
    }
    CB_CHECK(judged >= said.size() * 9 / 10);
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
    for (const std::string_view switches : {"/O1", "/O2", "/O1 /Oh"}) CB_CHECK_EQ(difference_recorded_32(program, switches, recorded()).differs, std::string());
});

// More values at a time than there are registers, changed in a loop and across a call: some are kept on the stack, and loaded only when no register has them.
CB_TEST("build.compare.compiler_run_32.more_values_than_registers", [] {
    RandomFunctions program;
    program.source =
        "int f0(int a, int b) { return a * 3 + b; }\n"
        "int f1(int a, int b, int c, int d) {\n"
        "  int e = a + b, f = b - c, g = c ^ d, h = d + a, i = 0; unsigned char less = 0, same = 1;\n"
        "  do { less = (unsigned char)a < (unsigned char)c; same = (unsigned char)(a & 1) == (unsigned char)less;\n"
        "    e += f; f ^= g; g += h - same; h -= e & 15; a = a + 1; c = c + less; i = i + 1; } while (i < 9);\n"
        "  return e + f * 3 + g * 5 + h * 7 + a + c + less + same; }\n"
        "int f2(int a, int b, int c, int d) {\n"
        "  int e = a + 1, f = b + 2, g = c + 3, h = d + 4, i;\n"
        "  for (i = 0; i < 5; ++i) { e += f0(f, g); f = f0(g, h) - e; g ^= h; h += i; if (h & 1) f += e; else g -= f; }\n"
        "  return e ^ f ^ g ^ h ^ a ^ b ^ c ^ d; }\n";
    for (int f = 0; f <= 2; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.parameters = f == 0 ? 2 : 4;
    }
    for (int f = 1; f <= 2; ++f)
        for (const std::uint32_t a : {0U, 7U, 0xFFFFFFF0U}) program.calls.push_back({f, {a, 5, a ^ 0x2BU, 0x1234}});
    for (const std::string_view switches : {"/O1", "/O2", "/O1 /Oh"}) CB_CHECK_EQ(difference_recorded_32(program, switches, recorded()).differs, std::string());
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
    for (const std::string_view switches : {"/O1", "/O2", "/O1 /Oh"}) {
        const Verdict said = difference_recorded_32(program, switches, recorded());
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
    for (const std::string_view switches : {"/Od", "/O1", "/O2", "/O1 /Oh"}) {
        const Verdict said = difference_recorded_32(program, switches, recorded());
        CB_CHECK_EQ(said.differs, std::string());
        CB_CHECK_EQ(said.not_judged, std::string());
    }
});

// Branches whose ends are nearly the same: copies that differ in the last bytes or in the string instruction, calls of two functions, the same store in two
// sizes. What is only alike is not made once. (Blocks of __finally: front_lower_whole.ends_that_differ_in_their_bytes_are_not_joined.)
CB_TEST("build.compare.compiler_run_32.ends_that_are_nearly_the_same", [] {
    RandomFunctions program;
    program.source =
        "struct a { char c[128]; }; struct b { char c[129]; }; struct c { char c[130]; }; struct d { char c[131]; };\n"
        "static int n;\n"
        "static void more(int k) { n += k; }\n"
        "static void less(int k) { n -= k; }\n"
        "void f0(char *p, int k) { if (k == 1) *(struct a *)(p + 150) = *(struct a *)p; else if (k == 2) *(struct b *)(p + 150) = *(struct b *)p;\n"
        "  else if (k == 3) *(struct c *)(p + 150) = *(struct c *)p; else *(struct d *)(p + 150) = *(struct d *)p; }\n"
        "void f1(char *p, int k) { switch (k & 3) { case 0: *(struct a *)(p + 150) = *(struct a *)p; break; case 1: *(struct c *)(p + 150) = *(struct c *)p; break;\n"
        "  case 2: *(struct a *)(p + 140) = *(struct a *)p; break; default: *(struct b *)(p + 150) = *(struct b *)p; } }\n"
        "int f2(char *p, int k) { n = k; if (k & 1) { p[k & 7] = 1; more(k); } else { p[k & 7] = 2; less(k); } if (k & 2) more(3); else less(3); return n; }\n"
        "void f3(char *p, int k) { if (k & 1) { p[0] = 7; *(short *)(p + 4) = (short)k; } else { p[0] = 7; *(int *)(p + 4) = k; } }\n";
    constexpr std::uint32_t kAt = 0x20060;
    for (int f = 0; f <= 3; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.result = f == 2 ? 4 : 0;
        made.parameters = 2;
        for (const std::uint32_t k : {0U, 1U, 2U, 3U, 0x12345678U}) program.calls.push_back({f, {kAt, k}});
    }
    for (const bool all_to_one : {false, true}) {
        program.all_to_one_generator = all_to_one;
        for (const std::string_view switches : {"/O1", "/O2", "/Ox", "/O1 /Oh"}) {
            const Verdict said = difference_recorded_32(program, switches, recorded());
            CB_CHECK_EQ(said.differs, std::string());
            CB_CHECK_EQ(said.not_judged, std::string());
        }
    }
});

// Arguments and results in registers of their own, by `#pragma aux`, as the C of a rebuilt module has them.
CB_TEST("build.compare.compiler_run_32.conventions_of_their_own", [] {
    RandomFunctions program;
    program.source =
        "#pragma aux ab parm [eax] [ebx] value [ecx] modify [eax ebx ecx];\n"
        "int ab(int a, int b) { return a * 10 + b; }\n"
        "#pragma aux loop parm [esi] [edi] value [edi] modify exact [edi];\n"
        "int loop(int a, int b) { int i, s = 0; for (i = 0; i < (a & 7); i++) s += b ^ i; return s; }\n"
        "#pragma aux narrow parm [eax] [edx] [ecx] value [ebx] modify [eax ebx ecx edx];\n"
        "int narrow(signed char a, unsigned char b, short c) { return a * 10000 + b * 100 + c; }\n"
        "#pragma aux eight parm [ecx] [ebx] value [edx eax] modify [eax ebx ecx edx];\n"
        "__int64 eight(int a, int b) { return ((__int64)a ^ b) - b; }\n"
        "int f0(int *p, int k) { return ab(k, ab(p[0], k)) + loop(p[1], loop(k, p[2])) - narrow(k, p[1], p[2]) + p[3]; }\n"
        "int f1(int *p, int k) { union { __int64 q; int i[2]; } a, b; a.q = p[0]; b.i[0] = -7; b.i[1] = k; a.q = eight(a.i[0] + b.i[0], b.i[1] + p[1]) + b.q; return a.i[0] ^ a.i[1]; }\n";
    for (int f = 0; f <= 1; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.parameters = 2;
        for (const std::uint32_t k : {5U, 1234567U, 0xFFFFFF83U}) program.calls.push_back({f, {0x20060, k}});
    }
    for (const std::string_view switches : {"/O1", "/O2", "/Od", "/O1 /Oh"}) {
        const Verdict said = difference_recorded_32(program, switches, recorded());
        CB_CHECK_EQ(said.differs, std::string());
        CB_CHECK_EQ(said.not_judged, std::string());
    }
});

// The header of a rebuilt module as the decompiler writes it for code that reads and writes ports: each of the six is done in its place.
CB_TEST("build.compare.compiler_run_32.ports_of_a_rebuilt_module", [] {
    const std::string all = "_inp(1) _inpw(1) _inpd(1) _outp(1) _outpw(1) _outpd(1)";
    const std::array<const std::string*, 1> texts{&all};
    const std::string declarations =
        "#define __WATCOMC__ 1\ntypedef unsigned char uint1; typedef unsigned short uint2; typedef unsigned long uint4;\n" + cb::decompile::c_text::internal::helpers_used(texts) +
        // (what is above AL and AX is the number from before)
        "int above(int a) { int kept = a * 0x01010101; return _inp((uint2)a) == 0xCD ? kept : -1; }\n"
        "int above_word(int a) { return (a ^ 0x5A5A5A5A) + (_inpw((uint2)a) == 0x7CCD); }\n"
        "int with_sign(int a) { return (signed char)_inp((uint2)a); }\n"
        "int written(int port, int v) { _outp((uint2)port, (uint1)v); _outpw((uint2)(port + 1), (uint2)v); _outpd((uint2)(port + 2), v); return _inpd((uint2)port) ^ _inpd((uint2)(port + 1)) ^ _inpd((uint2)(port + 2)); }\n"
        "int in_a_loop(int *to, int port, int n) { int i, sum = n; for (i = 0; i < n; i++) { to[i] = _inp((uint2)(port + i)); sum = sum * 3 + to[i] + _inpw((uint2)port); } return sum; }\n"
        "int of_others(int port) { _outp(_inpw((uint2)port), _inp((uint2)(port + 1))); return _inpd(_inpw((uint2)port)); }\n"
        "int seen[4] = {0};\n";
    const auto held = [](std::uint32_t port) { return kPortsHold + port; };
    std::uint32_t sum = 4;
    for (std::uint32_t i = 0; i < 4; ++i) sum = sum * 3 + (held(0x20 + i) & 0xFF) + (held(0x20) & 0xFFFF);
    const std::uint32_t v = 0x12345678;
    const std::uint32_t other = held(0x40) & 0xFFFF;
    gives_program(declarations, {"_inp(0x60)", "_inpw(0x60)", "_inpd(0x60)", "above(0x60)", "above_word(0x60)", "with_sign(0x60)", "written(0x300, 0x12345678)", "in_a_loop(seen, 0x20, 4)", "seen[3]", "of_others(0x40)"},
                  {0xCD, 0x7CCD, held(0x60), 0x60606060, (0x60 ^ 0x5A5A5A5A) + 1, 0xFFFFFFCD,
                   ((held(0x300) & ~0xFFu) | (v & 0xFF)) ^ ((held(0x301) & ~0xFFFFu) | (v & 0xFFFF)) ^ v, sum, held(0x23) & 0xFF, (held(other) & ~0xFFu) | (held(0x41) & 0xFF)});
});

// Halves and bytes of registers, and instructions in the place of a call, by `#pragma aux`. What is above a value in AX or AL is not its own.
CB_TEST("build.compare.compiler_run_32.parts_of_registers_and_code_in_place", [] {
    const std::string declarations =
        "#pragma aux half parm [ax] [cl] value [dx] modify [eax ecx edx];\n"
        "unsigned short half(unsigned short a, unsigned char b) { return a * 3 + b; }\n"
        "#pragma aux byte parm [bl] value [al] modify [eax ebx];\n"
        "unsigned char byte(unsigned char a) { return a + 0xF0; }\n"
        "int by_assembly(int v) { int r; __asm { mov eax, v\n mov ecx, v\n call half\n movzx eax, dx\n mov r, eax } return r; }\n"
        "unsigned char high(unsigned char v);\n#pragma aux high = 0x88 0xC4 parm [al] value [ah];\n"
        "int sum(int a, int b);\n#pragma aux sum = 0x01 0xD8 parm [eax] [ebx] value [eax] modify exact [eax];\n"
        "int address(int a, int b);\n#pragma aux address = \"lea ecx,[esi+edi*4]\" \"xor esi,esi\" parm [esi] [edi] value [ecx];\n"
        "void fills(void *to, int v, int n);\n#pragma aux fills = 0xF3 0xAB parm [edi] [eax] [ecx] modify [edi ecx];\n"
        "int words[4] = {0};\n"
        "int many(int a, int b) { int i, r = 0; for (i = 0; i < 5; i++) r = sum(r, address(a + i, b)) ^ high((unsigned char)(r + i)); return r; }\n"
        "int filled(int v) { fills(words, v, 3); return words[0] + words[2] + words[3]; }\n";
    std::uint32_t r = 0;
    for (std::uint32_t i = 0; i < 5; ++i) r = (r + (7 + i + 9 * 4)) ^ ((r + i) & 0xFF);
    gives_program(declarations, {"half(0x12345678, 0x99)", "byte(0x25)", "by_assembly(0x12345678)", "high(0xA7)", "many(7, 9)", "filled(0x01020304)"},
                  {(0x5678 * 3 + 0x99) & 0xFFFF, 0x15, (0x5678 * 3 + 0x78) & 0xFFFF, 0xA7, r, 0x02040608});
});

// A `#pragma aux` that is not understood is a matter of the functions that use what it speaks of. The others are compiled.
CB_TEST("build.compare.compiler_run_32.a_convention_not_understood_refuses_its_users_alone", [] {
    const std::string source = "unsigned results[1] = {0};\n"
                               "int f(int);\n#pragma aux f parm [st0] value [eax];\n"
                               "int g(int);\n#pragma aux g = \"no_such_instruction eax\" parm [eax] value [eax];\n"
                               "void start(void) { results[0] = 42; }\n";
    const auto said = [&](const std::string& more) {
        const cb::fs::ScopedTempDir folder("run32");
        const RunResult32 made = run_program_32(source + more, 1, "/O1", MadeBy::OwnFront, folder.path());
        return made.failed.empty() ? "gives " + std::to_string(made.results.at(0)) : made.failed;
    };
    CB_CHECK_EQ(said(""), std::string("gives 42"));
    for (const char* user : {"int user(int a) { return f(a) + 1; }\n", "int (*user(void))(int) { return f; }\n", "int user(int a) { return g(a); }\n"}) {
        const std::string why = said(user);
        CB_CHECK(why.find("'user' : not compiled: #pragma aux : ") != std::string::npos);
        CB_CHECK(why.find("'start'") == std::string::npos);
    }
    CB_CHECK(said("int f(int a) { return a; }\n").find("'f' : not compiled: #pragma aux : not understood: 'st0'") != std::string::npos);
});

// Conventions that Microsoft C has not: arguments and results in registers of their own, `#pragma aux`, __watcall, __pascal, __syscall, _Optlink.
// (Our own reader of C has none but `#pragma aux` with whole registers: this one goes with Open Watcom's.)
CB_TEST("build.compare.compiler_run_32.conventions_of_open_watcoms_reader", [] {
    RandomFunctions program;
    program.source =
        "#pragma aux ab parm [eax] [ebx] value [ecx] modify [eax ebx ecx];\n"
        "int ab(int a, int b) { return a * 10 + b; }\n"
        "#pragma aux loop parm [esi] [edi] value [edi] modify exact [edi];\n"
        "int loop(int a, int b) { int i, s = 0; for (i = 0; i < (a & 7); i++) s += b ^ i; return s; }\n"
        "#pragma aux narrow parm [eax] [edx] [ecx] value [ebx];\n"
        "int narrow(signed char a, unsigned char b, short c) { return a * 10000 + b * 100 + c; }\n"
        "#pragma aux eight parm [edx eax] [ecx ebx] value [ecx ebx];\n"
        "__int64 eight(__int64 a, __int64 b) { return (a ^ b) - b; }\n"
        "#pragma aux backwards parm reverse [eax] value no8087;\n"
        "float backwards(int a, float b, int c) { return a * 100 + b + c * 10; }\n"
        "#pragma aux high = 0x88 0xC4 parm [al] value [ah];\n"
        "extern unsigned char high(unsigned char v);\n"
        "#pragma aux added = 0x01 0xD8 0x11 0xCA parm [edx eax] [ecx ebx] value [edx eax];\n"
        "extern __int64 added(__int64 a, __int64 b);\n"
        "struct s4 { int i; }; struct s8 { int a, b; }; struct s20 { int v[5]; };\n"
        "int __watcall w6(int a, int b, int c, int d, int e, signed char f) { return a + b * 10 + c * 100 + d * 1000 + e * 10000 + f * 100000; }\n"
        "double __watcall wd(double a, int b, float c, int d) { return a * b + c * d; }\n"
        "struct s4 __watcall w4(int a) { struct s4 r; r.i = a + 4; return r; }\n"
        "struct s8 __watcall w8(int a, int b) { struct s8 r; r.a = a * 2; r.b = b * 3; return r; }\n"
        "struct s20 __watcall w20(struct s20 r, int b, int c) { r.v[0] += b; r.v[4] -= c; return r; }\n"
        "int __pascal p3(int a, signed char b, short c) { return a * 10000 + b * 100 + c; }\n"
        "double __pascal pd(double a, int b, float c) { return a * b - c; }\n"
        "struct s4 __pascal p4(struct s8 b, int a) { struct s4 r; r.i = b.a * 100 + b.b * 10 + a; return r; }\n"
        "int __syscall sy(int a, int b) { return a * 3 + b; }\n"
        "int _Optlink o5(int a, int b, int c, int d, int e) { return a + b * 10 + c * 100 + d * 1000 + e * 10000; }\n"
        "double _Optlink od(double a, int b, float c, double d, int e, double f) { return a - b + c * 10 - d * 100 + e * 1000 + f * 7; }\n"
        "int __watcall down(int n) { return n < 2 ? 1 : n * down(n - 1); }\n"
        "int f0(int *p, int k) { return ab(k, ab(p[0], k)) + loop(p[1], loop(k, p[2])) - narrow(k, p[1], p[2]) + p[3]; }\n"
        "int f1(int *p, int k) { union { __int64 q; int i[2]; } a, b; a.q = p[0]; b.i[0] = -7; b.i[1] = k; a.q = eight(added(a.q, b.q), added(b.q, p[1])); return a.i[0] ^ a.i[1] ^ high(k); }\n"
        "int f2(int *p, int k) { float r = backwards(k & 63, 1.5f, k & 15) + backwards(3, (float)(k & 31), 4); return r > 700 ? (r > 5000) + 2 : r == k; }\n"
        "int f3(int *p, int k) { int (__watcall *w)(int, int, int, int, int, signed char) = w6; return w6(p[0], k, p[1], p[2], 5, k) ^ w(k, 1, 2, 3, p[3], -k) ^ down(k & 7); }\n"
        "int f4(int *p, int k) { struct s8 a = w8(k, p[0]); struct s20 b, c; b.v[0] = k; b.v[1] = 1; b.v[2] = 2; b.v[3] = 3; b.v[4] = p[1]; c = w20(b, 3, a.a); return a.b + w4(k).i + c.v[0] * c.v[3] + w20(w20(c, 1, 2), 3, 4).v[4]; }\n"
        "int f5(int *p, int k) { struct s8 a; a.a = k; a.b = p[0]; return p3(k, k + 1, p[1]) + p4(a, p[2]).i + sy(k, p[3]) * o5(k, 1, p[0], 2, p[1]); }\n"
        "int f6(int *p, int k) { double r = wd(k, p[0] & 15, 2.5f, p[1] & 15) + pd(1.5, k & 255, 0.5f) + od(k, 2, 1.5f, p[2] & 3, k & 7, 0.25); return (r > 0) + 2 * (r > 1000) + 4 * (r < k); }\n";
    for (int f = 0; f <= 6; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.parameters = 2;
        for (const std::uint32_t k : {5U, 1234567U, 0xFFFFFF83U}) program.calls.push_back({f, {0x20060, k}});
    }
    for (const std::string_view switches : {"/O1", "/O2", "/Od", "/O1 /Oh"}) {
        const Verdict said = difference_32(program, switches, MadeBy::OpenWatcom);
        CB_CHECK_EQ(said.differs, std::string());
        CB_CHECK_EQ(said.not_judged, std::string());
    }
});

// The shortest code (/Oh) gives registers to what the generator for every function keeps in its frame: carries, copies of records, values of 4 bytes beside
// those whose address is taken, shifts and quotients that ask for a register by its number, and variables that nothing has set.
CB_TEST("build.compare.compiler_run_32.places_of_the_frame_in_registers", [] {
    RandomFunctions program;
    program.source =
        "struct big { int a[9]; unsigned char b[7]; short c; }; struct two { int q[2]; unsigned short h; unsigned char k; };\n"
        "static int seen(struct two *p, int k) { p->h += k; return p->q[k & 1]; }\n"
        "static void fill(struct big *r, int n) { int i = 0; do { r->a[i] = n + i; r->b[i % 7] = n * i; } while (++i < 9); r->c = -n; }\n"
        "int f0(int *p, int n) { struct big x, y; int t = 0, i; fill(&x, n); y = x; for (i = 0; i < 9; i++) t += y.a[i] * (i + 1); for (i = 0; i < 7; i++) t ^= y.b[i] << i; p[3] = t; return t + y.c; }\n"
        "int f1(int *p, int n) { struct { unsigned long long a, b; int k; } s; s.a = p[0]; s.b = (unsigned)p[1]; s.k = n; s.a += 1; s.b -= 1; s.a += s.b; s.b = s.a - 0xFFFFFFFFu;\n"
        "  s.a += s.a; s.b -= s.a; if (s.a > s.b) s.a -= 5; else s.b += 0xFFFFFFFF; p[2] = s.a > 0x123456789; p[3] = (int)s.b; return (int)(s.a ^ s.b); }\n"
        "int f2(int *p, int n) { struct two s; int a = p[0], b = p[1]; s.q[0] = a; s.q[1] = b; s.h = a + b; s.k = n; a += seen(&s, n); if (s.k >= 200) a += 3; if (s.h & 0x80) a ^= 0x55;\n"
        "  if ((unsigned char)(s.k + 1) == 0) a = ~a; if (b) a = a / b * n + a % b; a = (unsigned)a / ((n & 15) + 1) + (a << (n & 7)) - (a >> (b & 31)); return a + s.k * s.h + s.q[1]; }\n"
        "int f3(int *p, int n) { struct two s; int never, i; s.q[0] = n; s.h = 1; seen(&s, 0); if (n > 5) never = n; else never = 9; for (i = 0; i < 6; i++) { if (p[i] == n) break; p[i] = s.h + i; } return never + i; }\n"
        "int f4(int *p, int n) { struct two s; int v = p[0]; s.q[0] = v; s.q[1] = n; s.h = n; seen(&s, 2); switch (n & 7) { case 1: v *= 3; break; case 2: v -= 9; case 3: v ^= v >> 2; break;\n"
        "  case 4: return seen(&s, v); } return v + s.h; }\n"
        "int f5(int *p, int e) { int a = p[0], b = p[1], c = p[2], d = p[3], g = a + b, h = b + c, i = c + d, j = d + e, k = e + a, l = a ^ c, m = b ^ d, n = c ^ e; struct two s; s.q[1] = a; s.h = 0; e &= 15;\n"
        "  while (e-- > 0) { g += h * i; h ^= j + k; i -= l; j += m * n; k ^= g; l += h; m -= i; n ^= j; if (g & 1) seen(&s, g); } return g + h + i + j + k + l + m + n + s.q[1] + s.h; }\n"
        "int f6(int *p, int n) { struct two s; int x; s.q[0] = p[0]; s.q[1] = n; s.h = 5; return (x = seen(&s, 0), x != 0) && (x = seen(&s, 1), x == n) && (x = seen(&s, n), x != p[0]) ? x : -1; }\n";
    for (int f = 0; f <= 6; ++f) {
        RandomFunctions::Function& made = program.functions.emplace_back();
        made.name = "f" + std::to_string(f);
        made.parameters = 2;
        for (const std::uint32_t k : {0U, 1U, 6U, 255U, 0xFFFFFFF4U, 123456U}) program.calls.push_back({f, {0x20060, k}});
    }
    for (const std::string_view switches : {"/O1 /Oh", "/O1"})
        for (const bool whole : {false, true}) {
            program.all_to_one_generator = whole;
            const Verdict said = difference_recorded_32(program, switches, recorded());
            CB_CHECK_EQ(said.differs, std::string());
            CB_CHECK_EQ(said.not_judged, std::string());
        }
});

// One comparison that two jumps look at: it stays when only the first of them could do with the flags of what was worked out before, and is not turned into
// one of bytes for the first alone.
CB_TEST("build.compare.compiler_run_32.a_comparison_that_two_jumps_look_at", [] {
    gives(
        "static int g; static unsigned char c;\n"
        "int f0(int a, int b) { int d = a - b; if (d == 0) return 0; if (d < 0) return -1; return 1; }\n"
        "int f1(int a, int b) { int d = a + b; if (d == 0) return 0; if (d < 0) return -1; return 1; }\n"
        "int f2(int a, int b) { unsigned d = a & b; if (d == 0) return 0; if ((int)d > 0) return 1; return 2; }\n"
        "int f3(int a, int b) { a -= b; if (a != 0) goto x; return 9; x: if (a < 0) return 1; if (a > 0) return 2; return 3; }\n"
        "int f4(int a, int b) { g = b; g += a; if (g == 0) return 1; if (g < 0) return 2; return 3; }\n"
        "int f5(int a, int b) { int r = 2; a ^= b; if (a == 0) r = 1; else if (a < 0) r = -1; return r; }\n"
        "int f6(int a, int b) { __int64 d = b; int x; c = (unsigned char)a; x = c; if (x == 5) g = 1; else if (x > 5) g = 2; else g = 3; d += g; return (int)d; }\n"
        "int f7(int a, int b) { __int64 d = b; int x; c = (unsigned char)a; x = c; if (x != 1) { if (x >= 1) g = 1; else g = 2; } else g = 3; d += g; return (int)d; }\n",
        {0xB789282U, 0x8D81D842U, 0x9737D7E1U, 0x7982AB90U, 0xC7CDAB41U, 0x7C21C5BEU, 0xBF554D29U, 0x8E628469U});
});

// What is changed in its place is shifted and divided by the sign of the place, whatever its value is taken as.
CB_TEST("build.compare.compiler_run_32.the_sign_of_a_place_that_is_changed", [] {
    gives(
        "static int g; static unsigned u; static short s; static signed char c; struct r { int a; unsigned u; int f : 5; unsigned h : 7; }; static struct r r;\n"
        "unsigned f0(int a, int b) { g = a; return g >>= 1; }\n"
        "int f1(int a, int b) { u = a; return u >>= 1; }\n"
        "unsigned f2(int a, int b) { g = a; return g /= 2; }\n"
        "int f3(int a, int b) { u = a; return u /= 2; }\n"
        "unsigned f4(int a, int b) { g = a; return g %= b; }\n"
        "int f5(int a, int b) { u = a; return u %= b; }\n"
        "unsigned f6(int a, int b) { struct r *p = &r; p->a = a; return p->a >>= b & 15; }\n"
        "int f7(int a, int b) { struct r *p = &r; p->u = a; return p->u /= b; }\n"
        "int f8(int a, int b) { g = a; return (unsigned)(g >>= b & 7) > 5; }\n"
        "int f9(int a, int b) { u = a; return (int)(u >>= b & 7) >> 1; }\n"
        "unsigned f10(int a, int b) { s = (short)a; c = (signed char)a; return (unsigned)(s >>= 3) + (unsigned)(c /= 2); }\n"
        "unsigned f11(int a, int b) { int x = a; unsigned y; y = x /= b; y += (x >>= 1); return y; }\n"
        "int f12(int a, int b) { r.f = a; r.h = a; return (r.f >>= 1) * 1000 + (r.h >>= 1); }\n",
        {0x66068880U, 0x66068880U, 0x308E80C0U, 0x66068880U, 0x1B25BD9AU, 0x4B97E96U, 0x8CDE1B30U, 0x60255AF1U, 0xD65688C0U, 0x3C87CCCCU, 0x5A080E80U, 0xA70E33F1U, 0x32CDFC80U});
});

// What is behind a comma or made wider and compared with 0 is a condition of its own where the code is as short as it can be: of more than one jump.
CB_TEST("build.compare.compiler_run_32.conditions_behind_a_comma", [] {
    gives(
        "static int g, n; static int h(void) { return n++; }\n"
        "int f0(int a, int b) { if ((h(), a && b) != 0) g = 1; else g = 2; return g; }\n"
        "int f1(int a, int b) { if ((h(), a || b) == 0) g = 1; else g = 2; return g; }\n"
        "int f2(int a, int b) { if ((h(), (h(), a && b)) != 0) g = 1; else g = 2; return g; }\n"
        "int f3(int a, int b) { return (h(), a && b) != 0 ? 5 : a; }\n"
        "int f4(int a, int b) { return a && ((h(), b > 3 && a < 9) != 0); }\n"
        "int f5(int a, int b) { return (h(), a && b) != 0 ? 5 : 9; }\n"
        "int f6(int a, int b) { if ((unsigned char)(a && b) != 0) g = 1; else g = 2; return g; }\n"
        "int f7(int a, int b) { return (h(), !a) == 0 ? 7 : b; }\n",
        {0xBF295180U, 0x340A3280U, 0xBF295180U, 0x48646500U, 0x1874617DU, 0x96AA5F40U, 0xBF295180U, 0x728D0115U});
});

// 2^31 times something is as much taken away as added; of two arguments in registers the first may need more than the second leaves it.
CB_TEST("build.compare.compiler_run_32.two_to_the_31_times_and_arguments_in_registers", [] {
    gives(
        "static int _fastcall g(int x, int y) { return x * 10 + y; }\n"
        "unsigned f0(unsigned a, unsigned b) { return a * 0x80000000u - b; }\n"
        "unsigned f1(unsigned a, unsigned b) { return -(a * 0x80000000u); }\n"
        "unsigned f2(unsigned a, unsigned b) { return b - a * 0x80000000u; }\n"
        "unsigned f3(unsigned a, unsigned b) { return 5 - a * 0x80000000u - b; }\n"
        "unsigned f4(unsigned a, unsigned b) { return (a << 30) * 2 + b * 3 - 1; }\n"
        "unsigned f5(unsigned a, unsigned b) { return a * 0x80000000u + b * 0x80000000u; }\n"
        "int f6(int a, int b) { __int64 q = a; q *= 3; return g((int)(q - b), b); }\n"
        "int f7(int a, int b) { __int64 q = a; q += b; return g((int)(q - a) + (int)(q - b), (int)q); }\n",
        {0x6DDB7D97U, 0x0U, 0x92248269U, 0x6FF4FBD7U, 0x1C686DFBU, 0x80000000U, 0x1664D74FU, 0x8FEACB03U});
});

// The functions of the library that 32-bit code does where they are called, with the order in which their arguments are worked out.
CB_TEST("build.compare.compiler_run_32.library_functions_done_in_place", [] {
    gives(
        "typedef unsigned size_t; size_t strlen(const char *); char *strcpy(char *, const char *); char *strcat(char *, const char *); int strcmp(const char *, const char *);\n"
        "void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t); int memcmp(const void *, const void *, size_t);\n"
        "int abs(int); long labs(long); unsigned _rotl(unsigned, int); unsigned _rotr(unsigned, int); unsigned long _lrotl(unsigned long, int); unsigned long _lrotr(unsigned long, int);\n"
        "#pragma intrinsic(strlen, strcpy, strcat, strcmp, memcpy, memset, memcmp, abs, labs, _rotl, _rotr, _lrotl, _lrotr)\n"
        "static char t[128], u[128]; static int seen;\n"
        "static void fresh(int a, int b) { int i; for (i = 0; i < 128; i++) { t[i] = (char)(i * 7 + a | 1); u[i] = (char)(i * 13 ^ b | 2); } t[(a & 31) + 1] = 0; u[(b & 31) + 1] = 0; seen = 0; }\n"
        "static int sum(int h) { int i; for (i = 0; i < 128; i++) h = h * 33 ^ t[i] ^ u[i] << 7; return h + seen; }\n"
        "static char *to(void) { seen = seen * 10 + 1; return t + 40; } static char *from(void) { seen = seen * 10 + 2; return u; } static int many(int n) { seen = seen * 10 + 3; return n & 31; }\n"
        "int f0(int a, int b) { fresh(a, b); return strlen(t) * 1000 + (strlen(u) + 1) * a + strlen(\"four\"); }\n"
        "int f1(int a, int b) { char *r; fresh(a, b); r = strcpy(t + 40, u); strcpy(t + 80, \"a text of more than sixteen\"); return sum(r - t); }\n"
        "int f2(int a, int b) { char *r; fresh(a, b); r = strcat(t, u); strcat(u, \"xyz\"); return sum(r - t); }\n"
        "int f3(int a, int b) { fresh(a, b); return strcmp(t, u) * 100 + strcmp(u, t) * 10 + (strcmp(t, t) == 0) + (strcmp(\"ab\", \"ab\\377\") < 0 ? 5 : 7); }\n"
        "int f4(int a, int b) { char *r; fresh(a, b); memcpy(t + 40, u, b & 31); r = memcpy(t + 80, u, a & 31); return sum(r - t); }\n"
        "int f5(int a, int b) { fresh(a, b); memcpy(t, u, 1); memcpy(t + 8, u, 2); memcpy(t + 16, u, 3); memcpy(t + 24, u, 4); memcpy(t + 32, u, 16); memcpy(t + 50, u, 43); memcpy(t + 2, u, 0); return sum(0); }\n"
        "int f6(int a, int b) { char *r; fresh(a, b); memset(t, b, a & 31); r = memset(u, a, b & 31); memset(t + 40, b, 7); memset(t + 50, 0, 43); memset(t + 100, a, 4); return sum(r - u); }\n"
        "int f7(int a, int b) { fresh(a, b); memcpy(u, t, 9); return memcmp(t, u, a & 31) * 1000 + memcmp(u, t, b & 31) * 100 + (memcmp(t, u, a & 31) == 0) * 10 + !memcmp(t, u, 9) + (memcmp(t, u, 16) ? 3 : 0); }\n"
        "int f8(int a, int b) { return abs(a) + abs(a - b) * 3 - (int)labs(b) / 5; }\n"
        "int f9(int a, int b) { return _rotl(a, b) ^ _rotr(b, a) + _rotl(a, 7) - _rotr(b, 1) ^ _lrotl(a, 0) ^ _lrotr(b, 31); }\n"
        "int f10(int a, int b) { fresh(a, b); memcpy(to(), from(), many(a)); if (memcpy(to(), from(), many(b)) != t + 40) return 1; strcpy(to(), from()); return sum(_rotl(many(a), many(b))); }\n"
        "int f11(int a, int b) { double x = a; int i; fresh(a, b); for (i = 0; i < 6; i++) { x = x * 0.5 + strlen(u + i); memset(t + i, i + b, 5); x += t[i + 4]; } return (int)x + sum(i); }\n",
        {0x62DFB27EU, 0xBB43C2A0U, 0x6A72D98EU, 0x5F0C3934U, 0xC9F7C75DU, 0xF382E72EU, 0x40F788B1U, 0x6688825CU, 0xECD1F063U, 0x90E2A3D1U, 0x5B358F01U, 0x1F96EDDBU}, MadeBy::OwnFront);
});

// Two ends that share what comes behind their comparisons: neither block may put anything between its comparison and there that changes the flags.
CB_TEST("build.compare.compiler_run_32.a_comparison_whose_reader_is_shared", [] {
    const std::string functions = "unsigned char zero = 0; short row[10] = {0}; int one(int x) { return x; }\n"
                                  "int first(int p, int k) { short *v = row; if (k) { v = row + 2; if (one(p) == 3) { one(-1); return !zero; } } v[p & 7] = 0; return !((short)p); }\n"
                                  "int second(int p, int k) { short *v = row; if (one(k)) { one(-1); return !zero; } if (one(3)) v++; v[p & 7] = 0; return !((short)p); }\n";
    gives_program(functions, {"first(0x40000, 0)", "first(9, 0)", "first(3, 1)", "second(0x40000, 0)", "second(9, 0)", "second(9, 1)"}, {1, 0, 1, 1, 0, 1});
});

// A rebuilt module's calls of which nothing says who takes the arguments off the stack: ESP is where it was behind each, or a loop of them would write over
// the variables, the registers saved and the way back.
CB_TEST("build.compare.compiler_run_32.calls_of_unknown_convention", [] {
    const auto folder = cb::testing::data_path("build/testdata/front");
    const std::string source = cb::fs::read_text(folder / "unknown_calls.c"), list = cb::fs::read_text(folder / "unknown_calls.results");
    std::vector<std::uint32_t> wanted;
    for (const std::string_view line : cb::text::lines(list))
        if (const auto v = cb::text::parse_int<std::uint32_t>(line, 10)) wanted.push_back(*v);
    CB_CHECK_EQ(wanted.size(), std::size_t{30});
    for (const bool all_to_one : {false, true})
        for (const std::string_view switches : {"/O1 /Oh /NF /J /Gs", "/O1 /Oh /NF /J /Gs /Gz", "/O2 /Oh /NF /J", "/O2 /Oh /NF /J /Gz"}) {
            const RunResult32 made = run_program_32(source, wanted.size(), switches, MadeBy::OwnFront, cb::fs::ScopedTempDir("run32").path(), {}, all_to_one);
            CB_CHECK_EQ(made.failed, std::string());
            CB_CHECK(made.results == wanted);
        }
});
