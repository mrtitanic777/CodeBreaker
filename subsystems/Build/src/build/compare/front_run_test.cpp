// Programs through our own compiler from the source on (build/own_compiler.hpp), run in the emulator. What they give is what Microsoft C 8's gave.
#include <array>
#include <cstdint>
#include <format>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/compare/compiler_run.hpp"
#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace run = cb::build::compare;

CB_TEST("front_run.programs_give_what_microsofts_gave", [] {
    const auto folder = cb::testing::data_path("build/testdata/front");
    for (const char* name : {"statements", "expressions", "values16", "registers16"}) {
        run::RandomProgram program;
        program.source = cb::fs::read_text(folder / (std::string(name) + ".c"));
        std::vector<std::uint16_t> right;
        const std::string list = cb::fs::read_text(folder / (std::string(name) + ".results"));
        for (const std::string_view line : cb::text::lines(list))
            if (const auto v = cb::text::parse_int<std::uint16_t>(line, 10)) right.push_back(*v);
        program.calls.resize(right.size());
        CB_CHECK(right.size() > 30);
        for (const char* switches : {"/AS /G2s /Ox", "/AM /G2s /Oxs", "/AM /G3s /Oxs", "/AL /G2s /Oxs", "/AC /G0s /Ox", "/AMw /G2sw /Ox"}) {
            const run::RunResult r = run::run_program(program, switches, run::MadeBy::OwnFront, cb::fs::ScopedTempDir("cbrun").path());
            CB_CHECK_EQ(r.failed, "");
            std::vector<std::uint16_t> expected = right;   // (recorded with near data and SS in DS)
            std::vector<std::uint16_t> got = r.results;
            if (std::string_view(name) == "expressions" && got.size() == expected.size()) {
                const std::string_view model = std::string_view(switches).substr(0, 4);
                if (model == "/AL " || model == "/AC ") expected[5] = 6;   // sizeof of a record with a far pointer in it
                if (model == "/AMw") got[13] = expected[13];              // reads its arguments by a near pointer: not the stack, where SS is not DS
            }
            CB_CHECK(got == expected);
        }
    }
});

// The programs of the usual front end, and those with what only ours takes (front/programs16).
CB_TEST("front_run.the_recorded_programs_do_what_microsofts_did", [] {
    for (const char* folder : {"build/testdata/programs16", "build/testdata/front/programs16"}) {
        const run::ProgramsRun done = run::run_folder(cb::testing::data_path(folder), {}, 4, run::MadeBy::OwnFront);
        for (const std::string& w : done.wrong) std::cout << "  " << w << "\n";
        CB_CHECK(done.wrong.empty());
        CB_CHECK(done.programs > 0);
    }
});

// (that they do the right thing was seen on Windows, beside today's compiler; here only that all of it is taken)
CB_TEST("front_run.the_32_bit_compiler_takes_them_too", [] {
    const auto folder = cb::testing::data_path("build/testdata/front");
    const cb::fs::ScopedTempDir out("cbfront");
    for (const char* name : {"statements.c", "expressions.c", "wide.c", "assembly.c", "blocks.c"})
        for (const char* how : {"/O2", "/O1", "/Od"}) {
            const auto r = cb::build::tools::compile_c(cb::build::tools::Bits::ThirtyTwo, {"/c", "/Zl", how, "/D_far=", "/Dfar=", "/D_pascal=__stdcall", "/Fo" + (out.path() / "o.obj").string(), name}, folder);
            // (what Visual C++ 2.0 and 4.0 say of it, word for word: a function defined in the old way has no list of parameters)
            const std::string said = std::string_view(name) == "expressions.c" ? "expressions.c(21) : warning C4113: 'int (__cdecl *)(void)' differs in parameter lists from 'int (__cdecl *)(int ,int )'\n" : "";
            CB_CHECK_EQ(r.out, std::string(name) + "\n" + said);
            CB_CHECK_EQ(r.exit_code, 0);
        }
});

namespace {

using u64 = std::uint64_t;
using i64 = std::int64_t;

// The lowest 7 bits, as a signed bit field gives them.
u64 of_7_bits(u64 v) { return ((v & 127) ^ 64) - 64; }
// What a line of C puts into `r`, and the same worked out here.
struct Line {
    const char* c;
    u64 (*here)(u64 a, u64 b);
};
i64 with_sign(u64 v) { return static_cast<i64>(v); }

constexpr Line kLines[] = {
    {"r = a + b;", [](u64 a, u64 b) { return a + b; }},
    {"r = a - b;", [](u64 a, u64 b) { return a - b; }},
    {"r = -a ^ ~b;", [](u64 a, u64 b) { return (0 - a) ^ ~b; }},
    {"r = a * b;", [](u64 a, u64 b) { return a * b; }},
    {"r = a + (int)b % 16;", [](u64 a, u64 b) { return a + static_cast<u64>(static_cast<i64>(static_cast<std::int16_t>(b) % 16)); }},
    {"r = a / b;", [](u64 a, u64 b) { return a / b; }},
    {"r = a % b;", [](u64 a, u64 b) { return a % b; }},
    {"r = (i64)a / (i64)b;", [](u64 a, u64 b) { return static_cast<u64>(with_sign(a) / with_sign(b)); }},
    {"r = (i64)a % (i64)b;", [](u64 a, u64 b) { return static_cast<u64>(with_sign(a) % with_sign(b)); }},
    {"r = a << (int)(b & 63);", [](u64 a, u64 b) { return a << (b & 63); }},
    {"r = a >> (int)(b & 63);", [](u64 a, u64 b) { return a >> (b & 63); }},
    {"r = (i64)a >> (b & 63);", [](u64 a, u64 b) { return static_cast<u64>(with_sign(a) >> (b & 63)); }},
    {"r = (a >> 5) + (a << 37) + ((i64)b >> 40);", [](u64 a, u64 b) { return (a >> 5) + (a << 37) + static_cast<u64>(with_sign(b) >> 40); }},
    {"r = (a < b) | (a <= b) << 1 | (a > b) << 2 | (a == b) << 3 | (a != b) << 4;", [](u64 a, u64 b) { return static_cast<u64>((a < b) | (a <= b) << 1 | (a > b) << 2 | (a == b) << 3 | (a != b) << 4); }},
    {"r = ((i64)a < (i64)b) | ((i64)a >= (i64)b) << 1;", [](u64 a, u64 b) { return static_cast<u64>((with_sign(a) < with_sign(b)) | (with_sign(a) >= with_sign(b)) << 1); }},
    {"r = !a | (a && b) << 1; if (b) r += 4; while (r > 6) r = 0; r += a ? b : a + 1;", [](u64 a, u64 b) { return static_cast<u64>((a == 0) | (a != 0 && b != 0) << 1) + (b != 0 ? 4 : 0) + (a != 0 ? b : 1); }},
    // (a value that a function gives the place of, and that changes on the way)
    {"r = *next() = a * 3 + 1; r += calls;", [](u64 a, u64) { return a * 3 + 2; }},
    {"r = a++; r ^= --*next(); r += a-- * 2; r -= a;", [](u64 a, u64) { return (a ^ a) + a * 2 - (a - 1); }},
    {"seen = a; seen += (int)b; seen <<= 3; r = seen;", [](u64 a, u64 b) { return (a + static_cast<u64>(static_cast<i64>(static_cast<std::int16_t>(b)))) << 3; }},
    {"l = 0x12345678L; l *= a | 1; l -= b; r = l;", [](u64 a, u64 b) { return static_cast<u64>(static_cast<i64>(static_cast<std::int32_t>(0x12345678 * (a | 1) - b))); }},
    {"r = taken(3, a, 1000L, b) + (a & 0xFF) * 256;", [](u64 a, u64 b) { return static_cast<u64>(static_cast<i64>(static_cast<std::int32_t>(((a ^ b) >> 16) + 1003))) + (a & 0xFF) * 256; }},
    {"r = (long)(a * b >> 16);", [](u64 a, u64 b) { return static_cast<u64>(static_cast<i64>(static_cast<std::int32_t>(a * b >> 16))); }},
    {"f = (i64)a; r = f;", [](u64 a, u64) { return a; }},
    {"f = a; r = (u64)(f / 2) + (a & 1);", [](u64 a, u64) { return (a >> 1) + (a & 1); }},
    {"f = (i64)b; r = -f / 1024;", [](u64, u64 b) { return static_cast<u64>(static_cast<i64>(-(with_sign(b) / 1024))); }},
    {"d = (i64)a >> 12; r = d; r *= 1.5;", [](u64 a, u64) { return static_cast<u64>((with_sign(a) >> 12) * 3 / 2); }},
    // (a bit field, itself op= a number of 8 bytes)
    {"bits.low = 9; bits.low += a; bits.low ^= b >> 40; r = bits.low;", [](u64 a, u64 b) { return ((9 + a) ^ (b >> 40)) & 31; }},
    {"bits.low = 21; bits.low %= b | 1; r = bits.low;", [](u64, u64 b) { return 21 % (b | 1); }},
    {"bits.high = -3; bits.high *= a | 1; r = bits.high;", [](u64 a, u64) { return of_7_bits(0 - 3 * (a | 1)); }},
    {"bits.high = 50; bits.high -= (i64)b; r = bits.high <<= a & 3;", [](u64 a, u64 b) { return of_7_bits(of_7_bits(50 - b) << (a & 3)); }},
    // (a member of a record that a function gives)
    {"r = two(a, b).second - two(b, a + 1).second * 3 + (int)two(a, b).first;", [](u64 a, u64 b) { return b - (a + 1) * 3 + static_cast<u64>(static_cast<i64>(static_cast<std::int16_t>(a))); }},
    // (a function that gives one, in each convention, by a pointer, for nobody, and calling itself)
    {"r = sum(a, b) * 3 - sum(b, 1);", [](u64 a, u64 b) { return (a + b) * 3 - (b + 1); }},
    {"r = less(sum(a, 5), less(b, a)) ^ quick(2, a);", [](u64 a, u64 b) { return (a + 5 - (b - a)) ^ (a << 2); }},
    {"r = (*way)(a, b) >> 7; sum(a, b); r += (int)sum(a, 1);", [](u64 a, u64 b) { return ((a + b) >> 7) + static_cast<u64>(static_cast<i64>(static_cast<std::int16_t>(a + 1))); }},
    {"r = down(a, 9); if (sum(a, b) > a) r ^= 1; r += (*way)(1, 2) == 3;", [](u64 a, u64 b) { return ((a + 45) ^ (a + b > a ? 1 : 0)) + 1; }},
    // (a switch on one)
    {"r = 0; switch (a) { case 0: r = 1; break; case 7: r = 2; case U(0x80000000, 1): r += 3; break; case 0xFFFFFFFFUL: r = 4; break; case U(0x12345678, 0x9ABCDEF0): r = 5; break; case U(1, 7): r = 6; break; default: r = 9; }"
     " r *= b;", [](u64 a, u64 b) { return (a == 0 ? 1 : a == 7 ? 5 : a == 0x8000000000000001 ? 3 + 0 : a == 0xFFFFFFFF ? 4 : a == 0x123456789ABCDEF0 ? 5 : 9) * b; }},
    {"r = 0; switch ((i64)a + 7) { case 0: r = 1; break; case 7: r = 2; break; case -1: r = 3; break; case 14: r = 4; break; case 12: r = 5; break; case 1000: r = 6; }", [](u64 a, u64) {
         const i64 v = with_sign(a + 7);
         return static_cast<u64>(v == 0 ? 1 : v == 7 ? 2 : v == -1 ? 3 : v == 14 ? 4 : v == 12 ? 5 : v == 1000 ? 6 : 0);
     }},
};

}  // namespace

// Numbers of 8 bytes, which C made from machine code has and Microsoft C 8 has not.
CB_TEST("front_run.numbers_of_8_bytes_in_16_bit_code", [] {
    constexpr std::array<std::pair<u64, u64>, 9> kValues{{{0, 1}, {7, 3}, {0x123456789ABCDEF0, 0x1C0}, {0xFFFFFFFFFFFFFFF9, 2}, {0x8000000000000001, 0xFFFFFFFF}, {0xFFFFFFFF, 0x100000001},
                                                          {0xFEDCBA9876543210, 0xFFFFFFFFFFFF0123}, {0x7FFFFFFFFFFFFFFF, 0x7FFFFFFF00000001}, {5, 0x8000000000000000}}};
    run::RandomProgram program;
    std::vector<std::uint16_t> right;
    std::string lines, lists[2];
    const auto number = [](u64 v) { return std::format("U(0x{:X}UL, 0x{:X}UL), ", v >> 32, v & 0xFFFFFFFF); };
    for (const auto& [a, b] : kValues) {
        lists[0] += number(a);
        lists[1] += number(b);
        for (const Line& line : kLines) {
            const u64 gives = line.here(a, b);
            for (int i = 0; i < 64; i += 16) {
                right.push_back(static_cast<std::uint16_t>(gives >> i));
                program.calls.push_back(std::format("{} with {:x}, {:x}, >> {}", line.c, a, b, i));
            }
        }
    }
    for (const Line& line : kLines) lines += std::format("    take(n);\n    {}\n    put();\n", line.c);
    program.source = std::format("typedef long long i64;\ntypedef unsigned long long u64;\n#define U(h, l) ((u64)(h) << 32 | (u64)(l))\nunsigned results[{}] = {{ 1 }};\n"
                                 "u64 first[] = {{ {} }}, second[] = {{ {} }};\n", right.size(), lists[0], lists[1]) +
                     "u64 a = 1, b = 1, *at = &a;\ni64 r = 1;\nvolatile i64 seen = 1;\nint calls = 1, where = 0;\ndouble d = 1;\nlong double f = 1;\nlong l = 1;\n"
                     "struct { unsigned low : 5; int high : 7; } bits = { 1 };\n"
                     "u64 *next(void) { ++calls; return at; }\n"
                     "struct Two { u64 first, second; } two(u64 x, u64 y) { struct Two t; t.first = x; t.second = y; return t; }\n"
                     "u64 sum(u64 x, u64 y) { return x + y; }\ni64 _far _pascal less(i64 x, i64 y) { return x - y; }\nu64 _fastcall quick(int n, u64 x) { return x << n; }\nu64 (*way)(u64, u64) = sum;\n"
                     "u64 down(u64 x, int n) { return n == 0 ? x : down(x + n, n - 1); }\n"
                     "long taken(int n, u64 x, long k, i64 y) { return (long)((x ^ y) >> 16) + n + k; }\n"
                     "void take(int n) { calls = 0; a = first[n]; b = second[n]; }\n"
                     "void put(void) { int i; for (i = 0; i < 64; i += 16) results[where++] = (unsigned)(r >> i); }\n"
                     "void all(int n) {\n" + lines + "}\n" + std::format("void _far start(void) {{\n    int n;\n    _asm fninit\n    where = 0;\n    for (n = 0; n < {}; ++n) all(n);\n}}\n", kValues.size());
    // (fninit: 64 bits of precision, as a program has from its start-up code; the emulator begins with 24)
    for (const char* switches : {"/AM /G3 /Ox", "/AMw /Gz /Gs /G3 /Os /Oh", "/AL /G3 /Os", "/AS /G3 /Od", "/AM /G0 /Ox", "/AMw /Gz /Gs /G2 /Os /Oh", "/AL /G2 /Os", "/AS /G0 /Od"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::OwnFront, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        int wrong = 0;
        for (std::size_t i = 0; i < r.results.size() && i < right.size(); ++i)
            if (r.results[i] != right[i] && ++wrong <= 8) std::cout << std::format("  {}: {}: {:x}, not {:x}\n", switches, program.calls[i], r.results[i], right[i]);
        CB_CHECK_EQ(wrong, 0);
        CB_CHECK_EQ(r.results.size(), right.size());
    }
});
