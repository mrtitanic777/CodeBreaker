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

// What the decompiler writes for repeated string instructions: they are made again, for places that lie over each other and for counts of 0 as well.
CB_TEST("compiler_run.the_decompilers_string_loops_give_the_same_results", [] {
    constexpr std::uint32_t kPrograms = 30;
    const std::vector<std::string> switches{"/AM /G2s /Oxsh", "/AM /G3s /Oxsh", "/AMw /G3s /Oxsh"};
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        const auto seed = static_cast<std::uint32_t>(8'000'000 + i / switches.size());
        const std::string& used = switches[i % switches.size()];
        const run::Verdict v = run::difference(run::random_program(seed, cb::toolchain::has_own_stack_segment(used)), used);
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(used + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
});

// The library's functions that are done where they are called: strlen, strcpy, strcat, strcmp, memcpy, memset and memcmp, near and far, with empty strings too.
CB_TEST("compiler_run.the_library_in_place_gives_the_same_results", [] {
    constexpr std::uint32_t kPrograms = 25;
    const std::vector<std::string> switches{"/AM /G2sw /Ox", "/AS /G3s /Oxs", "/AM /G3s /Oxsh", "/AMw /G3s /Oxs"};
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        const std::string& s = switches[i % switches.size()];
        const auto seed = static_cast<std::uint32_t>(9'000'000 + i / switches.size());
        const run::Verdict v = run::difference(run::random_program(seed, cb::toolchain::has_own_stack_segment(s)), s);
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(s + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
});

// Code that is not optimized (/Od) comes from a generator of its own.
CB_TEST("compiler_run.code_without_optimization_gives_the_same_results", [] {
    constexpr std::uint32_t kPrograms = 25;
    const std::vector<std::string> switches{"/AS /G2 /Od", "/AM /G0s /Od", "/AL /G3s /Od", "/AMw /G2s /Od"};
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        const std::string& s = switches[i % switches.size()];
        const auto seed = static_cast<std::uint32_t>(11'000'000 + i / switches.size());
        const run::Verdict v = run::difference(run::random_program(seed, cb::toolchain::has_own_stack_segment(s)), s);
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(s + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
});

// ... with calls that change SI, DI, DS and BP beside variables that are there, arguments in any registers, and results in others.
CB_TEST("compiler_run.calls_with_rules_of_their_own_are_right_without_optimization", [] {
    run::RandomProgram program;
    program.source =
        "unsigned results[32];\n"
        "int n;\n"
        "void put(unsigned v) { results[n++] = v; }\n"
        "int take(int a, int b);\n"
        "#pragma aux take = \"add si,di\" \"mov di,0FFFFh\" \"push ds\" \"mov ax,0\" \"mov ds,ax\" \"pop ds\" parm [si] [di] value [si] modify exact [ax si di];\n"
        "long far wide(long v, int by);\n"
        "#pragma aux wide parm [di si] [bx] value [cx dx] modify [ax bx si di];\n"
        "long far wide(long v, int by) { return v * by; }\n"
        "int bytes(char a, char b);\n"
        "#pragma aux bytes parm [ah] [cl] value [bx] modify [ax cx];\n"
        "int bytes(char a, char b) { return a * 256 + b; }\n"
        "int kept(int a);\n"
        "#pragma aux kept parm [dx] value [ax] modify exact [ax];\n"
        "int kept(int a) { int i, s = 0; for (i = 0; i < a; i++) s += i * a; return s; }\n"
        "int with_registers(register int a, register int b)\n"
        "{\n"
        "    int c = take(a, b);\n"
        "    put(c); put(a); put(b);\n"
        "    { long w = wide(100000L, a); put((unsigned)w); put((unsigned)(w >> 16)); }\n"
        "    put(a); put(b);\n"
        "    put(bytes((char)a, (char)b));\n"
        "    put(kept(a) + kept(b));\n"
        "    return a - b + take(b, take(a, 1));\n"
        "}\n"
        "int in_assembly(int a, register int b)\n"
        "{\n"
        "    register int s = 5;\n"
        "    int r;\n"
        "    _asm {\n"
        "        push si\n"
        "        mov ax, a\n"
        "        mov si, b\n"
        "        lea di, [si + 7]\n"
        "        add ax, di\n"
        "        pop si\n"
        "        mov r, ax\n"
        "    }\n"
        "    return r + s * 100 + b;\n"
        "}\n"
        "void _far start(void)\n"
        "{\n"
        "    put(with_registers(3, 5));\n"
        "    put(in_assembly(1000, 20));\n"
        "    put(kept(7));\n"
        "}\n";
    program.ours_alone = true;
    for (int i = 0; i < 12; ++i) program.calls.push_back("results[" + std::to_string(i) + "]");
    for (const char* switches : {"/AS /G2 /Od", "/AM /G0s /Od", "/AL /G3s /Od", "/AMw /G2s /Od"}) {
        const run::Verdict v = run::difference(program, switches);
        CB_CHECK_EQ(v.not_judged, "");
        CB_CHECK_EQ(v.differs, "");
    }
});

// Chains of tests become switches with /Oxsh where that is shorter.
CB_TEST("compiler_run.chains_of_tests_give_the_same_results", [] {
    constexpr std::uint32_t kPrograms = 40;
    const std::vector<std::string> switches{"/AM /G3s /Oxsh", "/AM /G2sw /Oxsh"};
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        const std::string& s = switches[i % switches.size()];
        const auto seed = static_cast<std::uint32_t>(10'000'000 + i / switches.size());
        const run::Verdict v = run::difference(run::random_program(seed, cb::toolchain::has_own_stack_segment(s)), s);
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(s + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
});

// ... and one that the program has itself is called, where it stands.
CB_TEST("compiler_run.a_programs_own_strlen_is_called", [] {
    run::RandomProgram program;
    program.source =
        "unsigned strlen(const char *);\nchar *strcpy(char *, const char *);\nchar text[8] = \"four\", to[8];\n"
        "int before(void) { return strlen(text); }\n"
        "#pragma function(strlen, strcpy)\nunsigned strlen(const char *p) { return *p; }\n"
        "char *strcpy(char *p, const char *q) { *p = *q; return p + 1; }\n"
        "int behind(void) { return strlen(text); }\nint copied(void) { return strcpy(to, text) - to; }\n"
        "unsigned results[4] = { 1 };\n"
        "void _far start(void) {\n    results[0] = before();\n    results[1] = behind();\n    results[2] = copied();\n    results[3] = to[0] + to[1];\n}\n";
    program.calls = {"before()", "behind()", "copied()", "to[0] + to[1]"};
    const std::vector<std::uint16_t> right{4, 'f', 1, 'f'};
    for (const char* switches : {"/AM /G2s /Oxs", "/AS /G3s /Ox", "/AMw /G3s /Oxs"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (1486982: a parameter's first value is wanted after its second one was put where it arrived; the others: two values of a variable are the same, and
// have one place; 4000045: a copy of a parameter was taken for the parameter, whose place had another value by then;
// 3200276: a test was dropped after an instruction that was written in another form later, with other flags;
// 4300163: a loop at the end of a case, whose way out went with the next case to another place;
// 5002421: a switch exchanged AX, whose 0 a case used;
// 6001235, 7000691 and 7000994: as 4300163, with a loop that is counted down;
// 9000132: the ends of a strcat and of a strcpy were taken for the same instructions)
CB_TEST("compiler_run.programs_that_went_wrong_once_are_right", [] {
    struct Program {
        std::uint32_t seed;
        const char* switches;
    };
    for (const Program& p : {Program{1486982, "/AS /G3s /Oxs"}, Program{1512307, "/AM /G2s /Oxs"}, Program{1526234, "/AS /G0 /Ox"}, Program{4000045, "/AM /G3s /Oxsh"}, Program{3200276, "/AM /G2s /Oxsh"},
                             Program{4300163, "/AMw /G2s /Oxs"},
                             Program{5002421, "/AM /G2s /Oxs"},
                             Program{6001235, "/AM /G2s /Oxs"}, Program{7000691, "/AM /G2s /Oxs"}, Program{7000994, "/AM /G3s /Ox"},
                             Program{9000132, "/AM /G3s /Oxs"}, Program{5308037, "/AMw /G3s /Oxsh"}}) {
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

// (Open Watcom's generator made one conversion of the two: 0xFFFFFFC8, not 0x0000FFC8)
CB_TEST("compiler_run.a_signed_char_made_unsigned_and_then_long_has_no_sign_above", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "unsigned long _far widened(void) { signed char c; x = y; c = (signed char)(y - 59); return (unsigned long)(unsigned)c; }\n"
        "unsigned long _far masked(void) { signed char c; x = y; c = (signed char)(y - 59); return (unsigned)c & 0xfffffff0UL; }\n"
        "long _far both_signed(void) { signed char c; x = y; c = (signed char)(y - 59); return (long)(int)c; }\n"
        "long _far both_unsigned(void) { unsigned char c; x = y; c = (unsigned char)(y - 59); return (long)(int)c; }\n"
        "unsigned results[8] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    r = widened(); results[0] = (unsigned)r; results[1] = (unsigned)(r >> 16);\n"
        "    r = masked(); results[2] = (unsigned)r; results[3] = (unsigned)(r >> 16);\n"
        "    r = both_signed(); results[4] = (unsigned)r; results[5] = (unsigned)(r >> 16);\n"
        "    r = both_unsigned(); results[6] = (unsigned)r; results[7] = (unsigned)(r >> 16);\n"
        "}\n";
    program.calls = {"widened() low", "widened() high", "masked() low", "masked() high", "both_signed() low", "both_signed() high", "both_unsigned() low", "both_unsigned() high"};
    const std::vector<std::uint16_t> right{0xFFC8, 0, 0xFFC0, 0, 0xFFC8, 0xFFFF, 0x00C8, 0};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (Open Watcom's generator made an arithmetic shift of it, for an unsigned int; an unsigned long was right, and is looked at too)
CB_TEST("compiler_run.an_unsigned_division_by_a_variable_that_is_a_power_of_two", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "unsigned _far by_16(void) { unsigned v, by = 16; x = y; v = (unsigned)(y - 4); return v / by; }\n"
        "unsigned _far by_2(void) { unsigned v, by = 2; x = y; v = (unsigned)(y - 4); return v / by; }\n"
        "unsigned long _far long_by_16(void) { unsigned long v, by = 16; x = y; v = (unsigned long)(long)(y - 4); return v / by; }\n"
        "unsigned long _far long_by_2(void) { unsigned long v, by = 2; x = y; v = (unsigned long)(long)(y - 4); return v / by; }\n"
        "int _far with_sign_by_16(void) { int v, by = 16; x = y; v = y - 40; return v / by; }\n"
        "int _far with_sign_by_2(void) { int v, by = 2; x = y; v = y - 40; return v / by; }\n"
        "unsigned results[8] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    results[0] = by_16();\n"
        "    results[1] = by_2();\n"
        "    r = long_by_16(); results[2] = (unsigned)r; results[3] = (unsigned)(r >> 16);\n"
        "    r = long_by_2(); results[4] = (unsigned)r; results[5] = (unsigned)(r >> 16);\n"
        "    results[6] = with_sign_by_16();\n"
        "    results[7] = with_sign_by_2();\n"
        "}\n";
    program.calls = {"by_16()", "by_2()", "long_by_16() low", "long_by_16() high", "long_by_2() low", "long_by_2() high", "with_sign_by_16()", "with_sign_by_2()"};
    const std::vector<std::uint16_t> right{0x0FFF, 0x7FFF, 0xFFFF, 0x0FFF, 0xFFFF, 0x7FFF, 0xFFFE, 0xFFEE};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// ((int)65280u is -256: Open Watcom's generator took 65280 % -32767)
CB_TEST("compiler_run.the_rest_of_a_constant_made_signed_is_that_of_the_signed_number", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "int _far of_int(void) { unsigned a = 65280U; int b = -32767; x = y; return (int)a % b; }\n"
        "long _far of_long(void) { unsigned long a = 4294967041UL; long b = -100; x = y; return (long)a % b; }\n"
        "int _far quotient(void) { unsigned a = 65280U; int b = -100; x = y; return (int)a / b; }\n"
        "unsigned results[4] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    results[0] = of_int();\n"
        "    r = of_long(); results[1] = (unsigned)r; results[2] = (unsigned)(r >> 16);\n"
        "    results[3] = quotient();\n"
        "}\n";
    program.calls = {"of_int()", "of_long() low", "of_long() high", "quotient()"};
    const std::vector<std::uint16_t> right{0xFF00, 0xFFC9, 0xFFFF, 2};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (Open Watcom's generator put FFFF:FFFF in DX:AX for them: a divide error)
CB_TEST("compiler_run.a_constant_made_unsigned_is_divided_without_its_sign", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "unsigned _far by_known(void) { int a = -1; unsigned b = 3; x = y; return a / b; }\n"
        "unsigned _far by_variable(void) { int a = -1; unsigned b; x = y; b = (unsigned)y; return a / b; }\n"
        "int _far with_sign(void) { unsigned a = 65407U; int b; x = y; b = y + 28; return (int)a % b; }\n"
        "unsigned results[3] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    results[0] = by_known();\n"
        "    results[1] = by_variable();\n"
        "    results[2] = with_sign();\n"
        "}\n";
    program.calls = {"by_known()", "by_variable()", "with_sign()"};
    const std::vector<std::uint16_t> right{0x5555, 0x5555, 0xFFFB};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (Open Watcom's generator compared the numbers without their conversions)
CB_TEST("compiler_run.a_comparison_for_equality_keeps_the_sign_that_is_made_wider", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "int _far a_sign_between(void) { unsigned char a, b; x = y; a = b = (unsigned char)(y - 4); return a == (signed char)b; }\n"
        "int _far not_equal(void) { unsigned char a, b; x = y; a = b = (unsigned char)(y - 4); return a != (signed char)b; }\n"
        "int _far of_words(void) { unsigned a, b; x = y; a = b = (unsigned)(y - 4); return (long)a == (long)(int)b; }\n"
        "int _far same_sign(void) { signed char a, b; x = y; a = b = (signed char)(y - 4); return a == (int)b; }\n"
        "unsigned results[4] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    results[0] = a_sign_between();\n"
        "    results[1] = not_equal();\n"
        "    results[2] = of_words();\n"
        "    results[3] = same_sign();\n"
        "}\n";
    program.calls = {"a_sign_between()", "not_equal()", "of_words()", "same_sign()"};
    const std::vector<std::uint16_t> right{0, 1, 0, 1};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (Open Watcom's front end, which our own generator has its C from too, took -16 with 32 bits)
CB_TEST("compiler_run.a_negative_constant_beside_an_unsigned_one_has_16_bits", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "int _far equal(void) { return 65520U == -16; }\n"
        "int _far less(void) { return -16 < 65521U; }\n"
        "unsigned _far divided(void) { return -16 / 1000U; }\n"
        "unsigned _far rest(void) { return (signed char)-16 % 7U; }\n"
        "unsigned _far shifted(void) { return (unsigned)-16 >> 4; }\n"
        "unsigned long _far of_long(void) { return -16 / 1000UL; }\n"
        "unsigned results[7] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    results[0] = equal();\n"
        "    results[1] = less();\n"
        "    results[2] = divided();\n"
        "    results[3] = rest();\n"
        "    results[4] = shifted();\n"
        "    r = of_long(); results[5] = (unsigned)r; results[6] = (unsigned)(r >> 16);\n"
        "}\n";
    program.calls = {"equal()", "less()", "divided()", "rest()", "shifted()", "of_long() low", "of_long() high"};
    const std::vector<std::uint16_t> right{1, 1, 65, 0, 0x0FFF, 0x8937, 0x0041};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (the division was done by the compiler with 32 bits, which the processor refuses)
CB_TEST("compiler_run.the_smallest_number_divided_by_minus_one_does_not_stop_the_compiler", [] {
    run::RandomProgram program;
    program.source =
        "int _huge x; int y = 3;\n"
        "long _far known(void) { return (-2147483647L - 1) / -1L; }\n"
        "long _far rest(void) { return (-2147483647L - 1) % -1L; }\n"
        "int _far of_int(void) { return (-32767 - 1) / -1; }\n"
        "long _far late(void) { long a = -2147483647L - 1, b = -1; x = y; return a / b; }\n"
        "unsigned results[7] = { 1 };\n"
        "void _far start(void) {\n"
        "    unsigned long r;\n"
        "    r = known(); results[0] = (unsigned)r; results[1] = (unsigned)(r >> 16);\n"
        "    r = rest(); results[2] = (unsigned)r; results[3] = (unsigned)(r >> 16);\n"
        "    results[4] = of_int();\n"
        "    r = late(); results[5] = (unsigned)r; results[6] = (unsigned)(r >> 16);\n"
        "}\n";
    program.calls = {"known() low", "known() high", "rest() low", "rest() high", "of_int()", "late() low", "late() high"};
    const std::vector<std::uint16_t> right{0, 0x8000, 0, 0, 0x8000, 0, 0x8000};
    for (const char* switches : {"/AM /G2s /Oxs", "/AMw /G3s /Oxsh"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// (Open Watcom's generator stopped with internal error 30: it wrote the SETcc of a comparison it had left out)
CB_TEST("compiler_run.an_unread_comparison_of_a_volatile_local_is_compiled", [] {
    run::RandomProgram program;
    program.source =
        "int g = 1; int a[4] = { 1, 2, 3, 4 }; int _huge x;\n"
        "int _far unread(int p) { volatile int v = p; if (g) { p = (v < a[1]); x = 2; } return v; }\n"
        "int _far read(int p) { volatile int v = p; if (g) { p = (v < a[1]); x = 2; } return p; }\n"
        "unsigned results[3] = { 1 };\n"
        "void _far start(void) {\n    results[0] = unread(5);\n    results[1] = read(5);\n    results[2] = read(1);\n}\n";
    program.calls = {"unread(5)", "read(5)", "read(1)"};
    const std::vector<std::uint16_t> right{5, 0, 1};
    for (const char* switches : {"/AM /G3s /Oxs", "/AM /G2s /Oxs"}) {
        const run::RunResult r = run::run_program(program, switches, run::MadeBy::Own, cb::fs::ScopedTempDir("cbrun").path());
        CB_CHECK_EQ(r.failed, "");
        CB_CHECK(r.results == right);
    }
});

// Programs written for what the random ones do not have: floating point, records, bit fields, huge and based data, assembly, interrupt functions, entries for Windows.
CB_TEST("compiler_run.the_programs_do_what_microsofts_did", [] {
    const run::ProgramsRun done = run::run_folder(cb::testing::data_path("build/testdata/programs16"), {}, 4);
    for (const std::string& w : done.wrong) std::cout << "  " << w << "\n";
    CB_CHECK(done.wrong.empty());
    CB_CHECK(done.programs >= 100);
});

CB_TEST("compiler_run.the_long_routines_wanted_are_written", [] {
    const std::string source = cb::build::long_routines_source({"__aFlmul", "__aNFaldiv", "__U4D"}, true);
    CB_CHECK(source.find("_aFlmul") != std::string::npos);
    CB_CHECK(source.find("_aFlshl") == std::string::npos);
    CB_CHECK(cb::build::long_routines_missing({}).empty());
});

// (a program whose results were declared another way counted as one without any, and passed whatever it did)
CB_TEST("compiler_run.results_of_any_type_are_compared", [] {
    const cb::fs::ScopedTempDir folder("cbresults");
    cb::fs::write_text(folder.path() / "a.c", "/* switches: /AM /G2s /Ox */\nint results[2]; void _far start(void) { results[1] = 7; }\n");
    cb::fs::write_text(folder.path() / "a.results", "# /AM /G2s /Ox\n0000 0008\n");
    cb::fs::write_text(folder.path() / "b.c", "void _far start(void) {}\n");
    const run::ProgramsRun done = run::run_folder(folder.path(), {}, 1, run::MadeBy::OwnFront);
    CB_CHECK_EQ(done.programs, std::size_t{2});
    CB_CHECK_EQ(done.wrong.size(), std::size_t{3});
    if (done.wrong.size() != 3) return;
    CB_CHECK_EQ(done.wrong[0], "a.c /AM /G2s /Ox: results[1] is 0007, not 0008");
    CB_CHECK_EQ(done.wrong[2], "b.c: it has no results[...]");
});
