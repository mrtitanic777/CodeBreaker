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
#include "build/x86cc/x86cc.hpp"
#include "build/x86link/x86link.hpp"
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
// __global_unwind2. Each step adds its digit to `log`.
CB_TEST("library_routines32.exceptions_of_windows_are_handled", [] {
    if (!sys::kWindows || !build::x86cc::available() || !build::x86link::available()) return;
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
    const auto compiled = build::x86cc::compile(build::x86cc::Target::i386, {"-bt=nt", "-zq", "-w0", "-s", "-zl", "-ecd", "-4r", "-zmss", "-oilr", "t.c"}, dir.path());
    CB_CHECK_EQ(compiled.out + compiled.err, "");
    const Bytes object = fs::read_file(dir.path() / "t.obj");
    const std::set<std::string> wanted = build::library_routines32_missing({&object, 1}, {});
    const std::vector<std::string> imports{"import '__local_unwind2' 'CRTDLL'.'_local_unwind2'"};
    CB_CHECK(!build::library_routines32_missing({&object, 1}, imports).contains("__local_unwind2"));
    for (const char* name : {"__except_handler3", "__global_unwind2", "__local_unwind2", "__abnormal_termination", "__except_list"}) CB_CHECK(wanted.contains(name));
    fs::write_file(dir.path() / "library.obj", build::library_routines32_object(wanted));
    const auto linked = build::x86link::link({"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start@0'", "option", "nodefaultlibs", "name", "t.exe", "file", "t.obj,library.obj",
                                              "import", "'_ExitProcess@4'", "KERNEL32.ExitProcess", "import", "'_RaiseException@16'", "KERNEL32.RaiseException", "import", "'_RtlUnwind@16'", "KERNEL32.RtlUnwind"},
                                             dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(20);
    CB_CHECK_EQ(process::run(spec).exit_code, 100u);
});
