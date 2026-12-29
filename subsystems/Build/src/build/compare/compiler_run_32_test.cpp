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
