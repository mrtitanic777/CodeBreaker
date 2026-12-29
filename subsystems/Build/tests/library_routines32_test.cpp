// The routines of the C library that 32-bit code calls: assembled by CodeBreaker's assembler and run in the emulator.
#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <set>
#include <string>
#include <string_view>

#include "build/functions.hpp"
#include "build/library_routines32.hpp"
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
});
