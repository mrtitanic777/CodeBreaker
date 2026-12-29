// Tests of the check of what our own 16-bit code does, and a fixed set of random programs run as that check runs them.
#include "build/compare/compiler_run.hpp"

#include <atomic>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "build/long_routines16.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/testing.hpp"
#include "toolchain/microsoft_switches.hpp"

namespace run = cb::build::compare;

CB_TEST("compiler_run.a_seed_gives_one_program", [] {
    const run::RandomProgram one = run::random_program(7), again = run::random_program(7), other = run::random_program(8);
    CB_CHECK_EQ(one.source, again.source);
    CB_CHECK(one.source != other.source);
    CB_CHECK(!one.calls.empty());
});

CB_TEST("compiler_run.our_code_gives_the_results_of_open_watcoms", [] {
    constexpr std::uint32_t kPrograms = 40;
    const std::vector<std::string> switches{"/AM /G2s /Oxs", "/AM /G2sw /Ox", "/AS /G3s /Oxs", "/AL /G2s /Oxs", "/AM /G0 /Oxs"};
    std::atomic<int> judged = 0;
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        // (the later ones have functions as the C of a rebuilt module has them: that take their arguments off the stack, or have them in named registers)
        const auto seed = static_cast<std::uint32_t>(1 + i / switches.size() + (i / switches.size() < kPrograms / 2 ? 0 : 3'000'000));
        const run::Verdict v = run::difference(run::random_program(seed), switches[i % switches.size()]);
        if (v.not_judged.empty()) ++judged;
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(switches[i % switches.size()] + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
    CB_CHECK(judged > static_cast<int>(kPrograms * switches.size() * 9 / 10));
});

// The stack in a segment of its own, as a library's caller has it.
CB_TEST("compiler_run.the_stack_may_be_another_segment", [] {
    constexpr std::uint32_t kPrograms = 40;
    const std::vector<std::string> switches{"/AMw /G2s /Oxs", "/AMw /G3s /Oxsh", "/AMw /G2sw /Ox"};
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        const auto seed = static_cast<std::uint32_t>(4'000'000 + i / switches.size());
        const run::Verdict v = run::difference(run::random_program(seed, true), switches[i % switches.size()]);
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(switches[i % switches.size()] + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
});

// The code that is made shorter than Microsoft's (/Oxsh, a switch of ours alone), for C with far pointers taken apart and copies of parameters.
CB_TEST("compiler_run.the_shorter_code_gives_the_same_results", [] {
    constexpr std::uint32_t kPrograms = 40;
    const std::vector<std::string> switches{"/AM /G2s /Oxsh", "/AM /G3s /Oxsh", "/AS /G3s /Oxsh"};
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        const auto seed = static_cast<std::uint32_t>(4'000'020 + i / switches.size());
        const run::Verdict v = run::difference(run::random_program(seed), switches[i % switches.size()]);
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(switches[i % switches.size()] + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
});

// (1486982: a parameter's first value is wanted after its second one was put where it arrived; the others: two values of a variable are the same, and
// have one place; 4000045: a copy of a parameter was taken for the parameter, whose place had another value by then;
// 3200276: a test was dropped after an instruction that was written in another form later, with other flags;
// 4300163: a loop at the end of a case, whose way out went with the next case to another place;
// 5002421: a switch exchanged AX, whose 0 a case used;
// 6001235: as 4300163, with a loop that is counted down)
CB_TEST("compiler_run.programs_that_went_wrong_once_are_right", [] {
    struct Program {
        std::uint32_t seed;
        const char* switches;
    };
    for (const Program& p : {Program{1486982, "/AS /G3s /Oxs"}, Program{1512307, "/AM /G2s /Oxs"}, Program{1526234, "/AS /G0 /Ox"}, Program{4000045, "/AM /G3s /Oxsh"}, Program{3200276, "/AM /G2s /Oxsh"},
                             Program{4300163, "/AMw /G2s /Oxs"},
                             Program{5002421, "/AM /G2s /Oxs"},
                             Program{6001235, "/AM /G2s /Oxs"},
                             Program{5308037, "/AMw /G3s /Oxsh"}}) {
        const run::Verdict v = run::difference(run::random_program(p.seed, cb::toolchain::has_own_stack_segment(p.switches)), p.switches);
        CB_CHECK_EQ(v.not_judged, "");
        CB_CHECK_EQ(v.differs, "");
    }
});

// As the decompiler writes a function that reads its caller's frame: from where SP was as it was entered, and near addresses in the stack's segment.
CB_TEST("compiler_run.the_stack_of_the_caller_is_read_and_written", [] {
    run::RandomProgram program;
    program.source =
        "unsigned codebreaker_entry_sp(void);\n#pragma aux codebreaker_entry_sp = \"lea ax,[bp+2]\" value [ax] modify exact [ax];\n"
        "#define stack(T, off) (*(T _based(_segname(\"_STACK\")) *)(codebreaker_entry_sp() + (off)))\n"
        "int g = 2; char c = 5;\nint twice(int n) { return n + n; }\n"
        "int _far first(int a, int b) { return stack(int, 4) * 10 + stack(int, 6); }\n"
        "int _near near_one(int a, char b) { return stack(int, 2) + stack(char, 4); }\n"
        "int _far put(int a, int b) { int x = twice(a); stack(int, 6) = x; stack(int, 6)++; return stack(int, 4) + stack(int, 6); }\n"
        "char _far through(char _far *p) { *stack(char _far *, 4) = 'x'; stack(char _far *, 4)[1] = 3; return *stack(char _far *, 4); }\n"
        "int _far element(int i) { int v[4]; int *p = v; v[0] = 7; v[1] = 8; v[2] = i; v[3] = twice(i); return ((int _based(_segname(\"_STACK\")) *)p)[g + 1]; }\n"
        "char text[4];\nunsigned results[8] = { 1 };\n"
        "void _far start(void) {\n    results[0] = first(3, 4);\n    results[1] = near_one(300, -5);\n    results[2] = put(6, 1);\n"
        "    results[3] = through(text);\n    results[4] = text[1];\n    results[5] = element(21);\n    results[6] = c;\n    results[7] = g;\n}\n";
    program.calls = {"first(3, 4)", "near_one(300, -5)", "put(6, 1)", "through(text)", "text[1]", "element(21)", "c", "g"};
    // (not beside Open Watcom's: it pushes SI and DI before BP where /Gw is not asked for, and BP + 2 is then another place)
    const std::vector<std::uint16_t> right{34, 295, 19, 'x', 3, 42, 5, 2};
    for (const char* switches : {"/AM /G2s /Oxs", "/AM /G2sw /Ox", "/AL /G2s /Oxs", "/AM /G0 /Oxs"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (5308037: Open Watcom's generator, which has the functions ours does not take, those with a huge variable too, worked out (unsigned)-1 % 11 with 64 bits)
CB_TEST("compiler_run.the_rest_of_an_unsigned_number_is_that_of_its_own_bits", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "unsigned _far of_int(void) { int v = -1; x = y; return (unsigned)v % 11; }\n"
        "unsigned _far of_long(void) { long v = -1; x = y; return (unsigned)((unsigned long)v % 11); }\n"
        "unsigned _far of_both(void) { int v = -1; x = y; return (unsigned)v % (unsigned)-3; }\n"
        "int _far with_sign(void) { int v = -20; x = y; return v % 11; }\n"
        "unsigned results[4] = { 1 };\nvoid _far start(void) {\n    results[0] = of_int();\n    results[1] = of_long();\n    results[2] = of_both();\n    results[3] = with_sign();\n}\n";
    program.calls = {"of_int()", "of_long()", "of_both()", "with_sign()"};
    const std::vector<std::uint16_t> right{8, 3, 2, 65527};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// C says nothing of an int that is too large, and Microsoft C makes use of that. The C of a rebuilt module (/Oxsh) is what machine code did, which lost the upper bits.
CB_TEST("compiler_run.an_int_that_is_too_large_loses_its_upper_bits_in_the_shorter_code", [] {
    run::RandomProgram program;
    program.source =
        "int _far twice(int x) { return x * 6 / 3; }\nint _far seventh(int x) { return -x / 7; }\n"
        "int _far less(int a, int b) { return -a < -b; }\nint _far below(int a) { return -a < 5; }\nint _far sum(int x) { return x * 6 + 6; }\n"
        "int _far difference(int x, int y) { return y - x * 100; }\nunsigned results[6] = { 1 };\n"
        "void _far start(void) {\n    results[0] = twice(20000);\n    results[1] = seventh(-32767 - 1);\n    results[2] = less(-32767 - 1, 1);\n"
        "    results[3] = below(-32767 - 1);\n    results[4] = sum(20000);\n    results[5] = difference(20000, 7);\n}\n";
    program.calls = {"twice(20000)", "seventh(-32768)", "less(-32768, 1)", "below(-32768)", "sum(20000)", "difference(20000, 7)"};
    // (sums and products are the same either way: they are right in their lower 16 bits)
    const std::vector<std::uint16_t> by_c{40000, 4681, 0, 0, 54470, 31623}, by_machine{61846, 60855, 1, 1, 54470, 31623};
    for (const char* model : {"/AM /G2s", "/AM /G3s", "/AS /G2s"})
        for (const bool rebuilt : {false, true}) {
            const run::RunResult r = run::run_program(program, std::string(model) + (rebuilt ? " /Oxsh" : " /Oxs"), run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
            CB_CHECK_EQ(r.failed, "");
            CB_CHECK(r.results == (rebuilt ? by_machine : by_c));
        }
});

CB_TEST("compiler_run.the_long_routines_wanted_are_written", [] {
    const std::string source = cb::build::long_routines_source({"__aFlmul", "__aNFaldiv", "__U4D"}, true);
    CB_CHECK(source.find("_aFlmul") != std::string::npos);
    CB_CHECK(source.find("_aFlshl") == std::string::npos);
    CB_CHECK(cb::build::long_routines_missing({}).empty());
});
