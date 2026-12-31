// The routines of the C library that 32-bit code calls: assembled by CodeBreaker's assembler and run in the emulator.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <set>
#include <string>
#include <string_view>

#include "build/functions.hpp"
#include "build/library_routines32.hpp"
#include "build/own_front.hpp"
#include "build/own_tools.hpp"
#include "build/period_link.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "core/unicorn_api.hpp"
#include "decompile/c_text.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace {

using namespace cb;

constexpr std::uint32_t kCode = 0x10000, kStack = 0x40000, kStackSize = 0x10000, kTop = kStack + 0x8000;

// `body` calls routines; it is run to its `hlt`. -> EDX:EAX.
struct Outcome {
    std::uint64_t result = 0;
    std::uint32_t esp = 0;
};
Outcome run(const std::string& body, const std::set<std::string>& names) {
    std::string source = "org 10000h\n" + build::library_routines32_source(names);
    source = text::replace_all(source, "segment _TEXT use32 class=CODE align=16\n", body + "    hlt\n");
    source = text::replace_all(source, "extern _RtlUnwind@16\n", "");
    build::x86asm::Request request;
    request.cwd = "C:/t";
    request.args = {"-f", "bin", "-w-all", "-o", "t.bin", "t.asm"};
    request.files["C:/t/t.asm"] = Bytes(source.begin(), source.end());
    const auto made = build::x86asm::assemble(request);
    CB_CHECK_EQ(made.messages, "");
    CB_CHECK_EQ(made.files.size(), std::size_t(1));
    const Bytes code = made.files.begin()->second;
    const auto& uc = emu::unicorn::api();
    const emu::unicorn::Handle engine(UC_ARCH_X86, UC_MODE_32);
    emu::unicorn::check(uc.uc_mem_map(engine.get(), 0, 0x1000, UC_PROT_ALL), "uc_mem_map");
    emu::unicorn::check(uc.uc_mem_map(engine.get(), kCode, 0x10000, UC_PROT_ALL), "uc_mem_map");
    emu::unicorn::check(uc.uc_mem_map(engine.get(), kStack, kStackSize, UC_PROT_ALL), "uc_mem_map");
    emu::unicorn::check(uc.uc_mem_write(engine.get(), kCode, code.data(), code.size()), "uc_mem_write");
    std::uint32_t esp = kTop, eax = 0, edx = 0;
    emu::unicorn::check(uc.uc_reg_write(engine.get(), UC_X86_REG_ESP, &esp), "uc_reg_write");
    emu::unicorn::check(uc.uc_emu_start(engine.get(), kCode, 0, 0, 100000), "uc_emu_start");
    uc.uc_reg_read(engine.get(), UC_X86_REG_EAX, &eax);
    uc.uc_reg_read(engine.get(), UC_X86_REG_EDX, &edx);
    uc.uc_reg_read(engine.get(), UC_X86_REG_ESP, &esp);
    return {(static_cast<std::uint64_t>(edx) << 32) | eax, esp};
}

std::string pushed(std::uint64_t v) { return std::format("    push dword {}\n    push dword {}\n", v >> 32, v & 0xFFFFFFFFu); }

}  // namespace

CB_TEST("library_routines32.integers_of_8_bytes_are_multiplied_divided_and_shifted", [] {
    const std::set<std::string> divide = {"codebreaker_divide"};
    const auto two = [&](std::string_view name, std::uint64_t a, std::uint64_t b) {
        std::set<std::string> names = divide;
        names.emplace(name);
        const Outcome o = run(pushed(b) + pushed(a) + std::format("    call {}\n", name), names);
        CB_CHECK_EQ(o.esp, kTop);
        return o.result;
    };
    constexpr std::array<std::uint64_t, 9> kNumbers = {1, 7, 0xFFFFFFFFull, 0x100000000ull, 0x123456789ABCDEFull, 0x8000000000000000ull, ~0ull, static_cast<std::uint64_t>(-1000000007ll), 0xFFFFFFFF00000001ull};
    for (const std::uint64_t a : kNumbers)
        for (const std::uint64_t b : kNumbers) {
            CB_CHECK_EQ(two("__allmul", a, b), a * b);
            CB_CHECK_EQ(two("__aulldiv", a, b), a / b);
            CB_CHECK_EQ(two("__aullrem", a, b), a % b);
            if (a == 0x8000000000000000ull && b == ~0ull) continue;
            CB_CHECK_EQ(two("__alldiv", a, b), static_cast<std::uint64_t>(static_cast<std::int64_t>(a) / static_cast<std::int64_t>(b)));
            CB_CHECK_EQ(two("__allrem", a, b), static_cast<std::uint64_t>(static_cast<std::int64_t>(a) % static_cast<std::int64_t>(b)));
        }
    const auto shifted = [](std::string_view name, std::uint64_t a, int by) {
        return run(std::format("    mov eax, {}\n    mov edx, {}\n    mov ecx, {}\n    call {}\n", a & 0xFFFFFFFFu, a >> 32, by, name), {std::string(name)}).result;
    };
    constexpr std::uint64_t kValue = 0x9ABCDEF012345678ull;
    for (const int by : {0, 1, 31, 32, 33, 63}) {
        CB_CHECK_EQ(shifted("__allshl", kValue, by), kValue << by);
        CB_CHECK_EQ(shifted("__aullshr", kValue, by), kValue >> by);
        CB_CHECK_EQ(shifted("__allshr", kValue, by), static_cast<std::uint64_t>(static_cast<std::int64_t>(kValue) >> by));
    }
    CB_CHECK_EQ(shifted("__allshl", kValue, 64), 0ull);
    CB_CHECK_EQ(shifted("__allshr", kValue, 64), ~0ull);
});

CB_TEST("library_routines32.floats_go_towards_0_and_a_large_frame_is_made", [] {
    CB_CHECK_EQ(run("    push dword 0C0200000h\n    fld dword [esp]\n    pop eax\n    call __ftol\n", {"__ftol"}).result, static_cast<std::uint64_t>(-2));   // -2.5
    const Outcome o = run("    mov eax, 3004h\n    call __chkstk\n", {"__chkstk"});
    CB_CHECK_EQ(o.esp, kTop - 0x3004);
});

CB_TEST("library_routines32.those_the_compiler_calls_by_itself", [] {
    for (const std::string_view name : {"__ftol", "__allmul", "__chkstk", "__CIpow", "__EH_prolog"}) CB_CHECK(build::is_compilers_routine32(name));
    for (const std::string_view name : {"_ftol", "_sin", "_floor", "__purecall", "_main"}) CB_CHECK(!build::is_compilers_routine32(name));   // (called where the C says so, or no routine)
});

CB_TEST("library_routines32.imports_that_the_compiler_calls", [] {
    const std::vector<std::string> imports = {"_ftol", "_CIpow", "_CInothing", "_except_handler3", "floor", "HeapAlloc"};
    CB_CHECK(build::imported_routines32(imports) == std::vector<std::string>({"_ftol", "_CIpow"}));
});

// A block with a __finally inside a block with an __except: leaving both runs the __finally once, and it is told so.
CB_TEST("library_routines32.a_finally_is_called_when_its_block_is_left", [] {
    const std::set<std::string> names = {"__local_unwind2", "__abnormal_termination", "codebreaker_unwinding"};
    const Outcome o = run("    push ebp\n    mov ebp, esp\n    push dword 1\n    push dword table\n    push dword 0\n    push dword 0\n    sub esp, 16\n    mov dword [fs:0], 0\n    xor edi, edi\n"
                          "    lea eax, [ebp-16]\n    push dword -1\n    push eax\n    call __local_unwind2\n    add esp, 8\n    mov eax, [count]\n    mov edx, [ebp-4]\n    mov esp, ebp\n    pop ebp\n    hlt\n"
                          "finally:\n    call __abnormal_termination\n    inc eax\n    add [count], eax\n    ret\nwrong:\n    add dword [count], 100\n    ret\n"
                          "count: dd 0\ntable: dd -1, wrong, wrong, 0, 0, finally\n",
                          names);
    CB_CHECK_EQ(o.result, 0xFFFFFFFF00000002ull);
    CB_CHECK_EQ(o.esp, kTop);
});

CB_TEST("library_routines32.the_builds_switches_stay_as_they_are_without_the_variable", [] {
    if (build::functions::with_wincompiler()) return;
    const auto plain = decompile::c_text::cflags();
    CB_CHECK(std::ranges::equal(build::functions::cflags32(), plain));
    CB_CHECK_EQ(build::functions::made_by(), "");      // (nor do kept verdicts depend on our compilers)
});

// Compiled by our generator, linked with the routines and run by Windows itself: its exceptions come to __except_handler3, and RtlUnwind back to
// __global_unwind2. Each step adds its digit to `log`, a variable without a value: the routine of that name must not take its place.
CB_TEST("library_routines32.exceptions_of_windows_are_handled", [] {
    if (!sys::kWindows || !build::own_tools::available() || !build::period_link::available()) return;
    const fs::ScopedTempDir dir("cb-library32");
    fs::write_text(dir.path() / "t.c",
                   "int _abnormal_termination(void);\nunsigned long _exception_code(void);\n"
                   "void __stdcall ExitProcess(unsigned);\nvoid __stdcall RaiseException(unsigned long, unsigned long, unsigned long, void *);\n"
                   "int log;\nvoid __cdecl add(int digit) { log = log * 10 + digit; }\n"
                   "int __cdecl filter(int code, int wanted, int digit, int answer) { add(digit); return code == wanted ? answer : 0; }\n"
                   // a frame of its own whose __finally runs while the system unwinds
                   "void __cdecl inner(int *p) { __try { __try { *p = 1; } __except (filter(_exception_code(), 7, 1, 1)) { add(9); } } __finally { add(_abnormal_termination() ? 3 : 8); } add(9); }\n"
                   "void __cdecl fault(void) { __try { inner(0); add(9); } __except (filter(_exception_code(), 0xC0000005, 2, 1)) { add(4); } add(5); }\n"
                   "int __cdecl leaves(void) { __try { return 6; } __finally { add(_abnormal_termination() ? 6 : 8); } }\n"
                   "void __cdecl goes_on(void) { __try { RaiseException(0x1234, 0, 0, 0); add(7); } __except (filter(_exception_code(), 0x1234, 1, -1)) { add(9); } }\n"
                   "void __stdcall start(void) { int kept = 100; fault(); if (log != 12345) ExitProcess(log); log = 0; if (leaves() != 6 || log != 6) ExitProcess(1000 + log);\n"
                   "  log = 0; goes_on(); if (log != 17) ExitProcess(2000 + log); ExitProcess(kept); }\n");
    const auto compiled = build::own_front::compile_as_cl(build::Processor::i386, {"/c", "/NF", "/Zl", "/w", "/Gz", "/O1", "/Oi", "t.c"}, dir.path());
    CB_CHECK_EQ(std::to_string(compiled.exit_code) + compiled.out, "0t.c\n");
    const Bytes object = fs::read_file(dir.path() / "t.obj");
    const std::set<std::string> wanted = build::library_routines32_missing({&object, 1});
    for (const char* name : {"__except_handler3", "__global_unwind2", "__local_unwind2", "__abnormal_termination", "__except_list"}) CB_CHECK(wanted.contains(name));
    fs::write_file(dir.path() / "library.obj", build::library_routines32_object(wanted));
    const auto linked = build::period_link::link({"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start@0'", "option", "nodefaultlibs", "name", "t.exe", "file", "t.obj,library.obj",
                                              "import", "'_ExitProcess@4'", "KERNEL32.ExitProcess", "import", "'_RaiseException@16'", "KERNEL32.RaiseException", "import", "'_RtlUnwind@16'", "KERNEL32.RtlUnwind"},
                                             dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(20);
    CB_CHECK_EQ(process::run(spec).exit_code, 100u);
});

// What the library of Visual C++ 2.0 gives for these, bit for bit: run by the processor (the emulator's logarithms have fewer digits). The program ends
// with 100, or with the number of the first wrong one.
CB_TEST("library_routines32.the_mathematics_gives_the_librarys_results", [] {
    if (!sys::kWindows || !build::own_tools::available() || !build::period_link::available()) return;
    const fs::ScopedTempDir dir("cb-library32-math");
    fs::write_text(dir.path() / "t.c",
                   "typedef double (__cdecl *One)(double); typedef double (__cdecl *Two)(double, double);\n"
                   "double __cdecl exp(double), __cdecl acos(double), __cdecl asin(double), __cdecl cosh(double), __cdecl sinh(double), __cdecl tanh(double), __cdecl sin(double);\n"
                   "double __cdecl cos(double), __cdecl tan(double), __cdecl atan(double), __cdecl log(double), __cdecl log10(double), __cdecl sqrt(double), __cdecl floor(double);\n"
                   "double __cdecl ceil(double), __cdecl fabs(double), __cdecl pow(double, double), __cdecl fmod(double, double), __cdecl atan2(double, double);\n"
                   "void __stdcall ExitProcess(unsigned);\nint _fltused;\n"
                   "struct { One f; unsigned x[2], result[2]; } ones[] = {\n"
                   "  {exp, 0x00000000, 0x3ff00000, 0x8b145769, 0x4005bf0a}, {exp, 0x00000000, 0xc02a0000, 0x3b981d98, 0x3ec2f605},\n"
                   "  {exp, 0x5f150000, 0xc085b89f, 0x5b077ccd, 0x0142912f}, {acos, 0x00000000, 0x3ff00000, 0x00000000, 0x00000000},\n"
                   "  {acos, 0x84000000, 0xbfecd71f, 0xa37238fd, 0x40058c37}, {acos, 0xec800000, 0xbfec9e14, 0xf807461f, 0x40056bd5},\n"
                   "  {asin, 0x00000000, 0x3ff00000, 0x54442d18, 0x3ff921fb}, {asin, 0x84000000, 0xbfecd71f, 0xf2a044e2, 0xbff1f673},\n"
                   "  {asin, 0xec800000, 0xbfec9e14, 0x9bca5f25, 0xbff1b5b0}, {cosh, 0x00000000, 0x3ff00000, 0x51d9f550, 0x3ff8b075},\n"
                   "  {cosh, 0x73570000, 0xc084ab93, 0x1f83c663, 0x7b833e59}, {cosh, 0x0b800000, 0x3fec7ad3, 0xeeed96fb, 0x3ff6c423},\n"
                   "  {sinh, 0x00000000, 0x3ff00000, 0xc44eb982, 0x3ff2cd9f}, {sinh, 0x73570000, 0xc084ab93, 0x1f83c663, 0xfb833e59},\n"
                   "  {sinh, 0x0b800000, 0x3fec7ad3, 0x3e6cb987, 0x3ff03215}, {tanh, 0x00000000, 0x3ff00000, 0xb514f394, 0x3fe85efa},\n"
                   "  {tanh, 0x00000000, 0xc0260000, 0xffb352dd, 0xbfefffff}, {tanh, 0x00000000, 0xc0100000, 0x708a0b42, 0xbfeffa81},\n"
                   "  {sin, 0x00000000, 0x3ff00000, 0x8f090cee, 0x3feaed54}, {sin, 0x3ef00000, 0x404fa8b8, 0x395f65df, 0x3fdde8c1},\n"
                   "  {sin, 0x45800000, 0x400de69a, 0x2047dfcb, 0xbfe1f683}, {cos, 0x00000000, 0x3ff00000, 0x0fb5068c, 0x3fe14a28},\n"
                   "  {cos, 0x3ef00000, 0x404fa8b8, 0xfac5a718, 0x3fec4a66}, {cos, 0x45800000, 0x400de69a, 0x8b2184cf, 0xbfea7b91},\n"
                   "  {tan, 0x00000000, 0x3ff00000, 0x5cbee3a6, 0x3ff8eb24}, {tan, 0x3ef00000, 0x404fa8b8, 0x28b2db13, 0x3fe0ea57},\n"
                   "  {tan, 0x45800000, 0x400de69a, 0xd1ddad4c, 0x3fe5b48c}, {atan, 0x00000000, 0x3ff00000, 0x54442d18, 0x3fe921fb},\n"
                   "  {atan, 0x00000000, 0xc0260000, 0x8c1acbd1, 0xbff7aea3}, {atan, 0x00000000, 0xc0100000, 0x951e9cfd, 0xbff5368c},\n"
                   "  {log, 0x00000000, 0x3fe00000, 0xfefa39ef, 0xbfe62e42}, {log, 0x3ef00000, 0x404fa8b8, 0x4ae74421, 0x401097ba},\n"
                   "  {log, 0x45800000, 0x400de69a, 0x1debe2cf, 0x3ff51858}, {log10, 0x00000000, 0x3fe00000, 0x509f79ff, 0xbfd34413},\n"
                   "  {log10, 0x3ef00000, 0x404fa8b8, 0x0e543361, 0x3ffcd30f}, {log10, 0x45800000, 0x400de69a, 0xebc12884, 0x3fe252ad},\n"
                   "  {sqrt, 0x00000000, 0x3ff00000, 0x00000000, 0x3ff00000}, {sqrt, 0x4ae90000, 0x407efaa3, 0xd8c55de5, 0x40364376},\n"
                   "  {sqrt, 0x7d800000, 0x3fe412cb, 0x7ef701fe, 0x3fe95838}, {floor, 0x00000000, 0x3ff00000, 0x00000000, 0x3ff00000},\n"
                   "  {floor, 0x3ef00000, 0x404fa8b8, 0x00000000, 0x404f8000}, {floor, 0xdec00000, 0x401e7275, 0x00000000, 0x401c0000},\n"
                   "  {ceil, 0x00000000, 0x3ff00000, 0x00000000, 0x3ff00000}, {ceil, 0x00000000, 0xc0260000, 0x00000000, 0xc0260000},\n"
                   "  {ceil, 0x00000000, 0xc0100000, 0x00000000, 0xc0100000}, {fabs, 0x00000000, 0x3ff00000, 0x00000000, 0x3ff00000},\n"
                   "  {fabs, 0x00000000, 0xc0260000, 0x00000000, 0x40260000}, {fabs, 0x00000000, 0xc0100000, 0x00000000, 0x40100000},\n"
                   "};\n"
                   "struct { Two f; unsigned x[2], y[2], result[2]; } twos[] = {\n"
                   "  {pow, 0x00000000, 0x40140000, 0x32f00000, 0x403ae1f9, 0x37950548, 0x43d56713}, {pow, 0xbd600000, 0x407b18e5, 0x10000000, 0xbff85b81, 0x2b1a40f3, 0x3f195ad6},\n"
                   "  {pow, 0xb8000000, 0x3fc3eee0, 0x00000000, 0x40280000, 0xbb0a79c8, 0x3debf506}, {fmod, 0x00000000, 0x00100000, 0x00000001, 0x00000000, 0x00000000, 0x00000000},\n"
                   "  {fmod, 0x39800000, 0xc014427c, 0x19c813e8, 0x422eae96, 0x39800000, 0xc014427c}, {fmod, 0x51d2b2a0, 0x7edab240, 0x00000000, 0xc0330000, 0x00000000, 0x00000000},\n"
                   "  {atan2, 0x00000001, 0x00000000, 0x00000000, 0xbff00000, 0x54442d18, 0x400921fb}, {atan2, 0x92e01a44, 0xb409b040, 0xcd534594, 0x6d2f422c, 0x804411e6, 0x86ca4c40},\n"
                   "  {atan2, 0x00000000, 0xbff00000, 0x25000000, 0xbfe36960, 0x2016f200, 0xc000edb3},\n"
                   "};\n"
                   "void __stdcall start(void) { int i; union { double d; unsigned w[2]; } r;\n"
                   "  for (i = 0; i < sizeof ones / sizeof ones[0]; i++) { r.d = ones[i].f(*(double *)ones[i].x); if (r.w[0] != ones[i].result[0] || r.w[1] != ones[i].result[1]) ExitProcess(1000 + i); }\n"
                   "  for (i = 0; i < sizeof twos / sizeof twos[0]; i++) { r.d = twos[i].f(*(double *)twos[i].x, *(double *)twos[i].y); if (r.w[0] != twos[i].result[0] || r.w[1] != twos[i].result[1]) ExitProcess(2000 + i); }\n"
                   "  ExitProcess(100); }\n");
    const auto compiled = build::own_front::compile_as_cl(build::Processor::i386, {"/c", "/NF", "/Zl", "/w", "/Od", "t.c"}, dir.path());
    CB_CHECK_EQ(compiled.exit_code, 0);
    const Bytes object = fs::read_file(dir.path() / "t.obj");
    const std::set<std::string> wanted = build::library_routines32_missing({&object, 1});
    for (const char* name : {"_pow", "__CIpow", "codebreaker_power_of_two", "_floor", "_sin"}) CB_CHECK(wanted.contains(name));
    fs::write_file(dir.path() / "library.obj", build::library_routines32_object(wanted));
    const auto linked = build::period_link::link({"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start@0'", "option", "nodefaultlibs", "name", "t.exe", "file", "t.obj,library.obj",
                                              "import", "'_ExitProcess@4'", "KERNEL32.ExitProcess"},
                                             dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(20);
    CB_CHECK_EQ(process::run(spec).exit_code, 100u);
});
