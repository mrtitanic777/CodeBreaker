#include "build/long_routines16.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <set>
#include <string>

#include "build/codegen16/long_routines.hpp"
#include "core/bytes.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "core/unicorn_api.hpp"
#include "formats/omf.hpp"
#include "toolchain/x86asm/x86asm.hpp"

// The routines as our assembler makes them, run in real mode.

namespace {

using namespace cb;
namespace codegen16 = build::codegen16;
using codegen16::LongForm;
using codegen16::LongOperator;

constexpr std::uint16_t kCode = 0x1000, kStack = 0x9000, kNumber = 0x500;   // offsets in the one segment, 0

struct Outcome {
    std::uint32_t result = 0, rest = 0;   // DX:AX, CX:BX
    std::uint16_t sp = 0, bp = 0, si = 0, di = 0;
    std::uint32_t number = 0;             // at kNumber
    Bytes stack;                          // the 16 bytes at SP
};

// `body` calls a routine (near, or far with this segment's number pushed by `push cs`); it is run to its `hlt`.
Outcome run(const std::string& body, const std::string& name, bool far_code, std::uint32_t number = 0) {
    std::string source = build::long_routines_assembly({name}, far_code, "CODE16", "CODE");
    source = text::replace_all(source, "segment CODE16 class=CODE align=2\n", body + "    hlt\n");
    source = text::replace_all(source, "extern __AHSHIFT\n", "__AHSHIFT equ 12\n");
    build::x86asm::Request request;
    request.cwd = "C:/t";
    request.args = {"-f", "bin", "-w-all", "-o", "t.bin", "t.asm"};
    source = std::format("org {}\n", kCode) + source;
    request.files["C:/t/t.asm"] = Bytes(source.begin(), source.end());
    const auto made = build::x86asm::assemble(request);
    CB_CHECK_EQ(made.messages, "");
    CB_CHECK_EQ(made.files.size(), std::size_t(1));
    if (made.files.empty()) return {};
    const Bytes code = made.files.begin()->second;
    const auto& uc = emu::unicorn::api();
    const emu::unicorn::Handle engine(UC_ARCH_X86, UC_MODE_16);
    emu::unicorn::check(uc.uc_mem_map(engine.get(), 0, 0x10000, UC_PROT_ALL), "uc_mem_map");
    emu::unicorn::check(uc.uc_mem_write(engine.get(), kCode, code.data(), code.size()), "uc_mem_write");
    emu::unicorn::check(uc.uc_mem_write(engine.get(), kNumber, &number, 4), "uc_mem_write");
    const auto set = [&](int reg, std::uint16_t v) { emu::unicorn::check(uc.uc_reg_write(engine.get(), reg, &v), "uc_reg_write"); };
    const auto get = [&](int reg) {
        std::uint16_t v = 0;
        uc.uc_reg_read(engine.get(), reg, &v);
        return v;
    };
    set(UC_X86_REG_SP, kStack);
    set(UC_X86_REG_BP, 0x1111);
    set(UC_X86_REG_SI, 0x2222);
    set(UC_X86_REG_DI, 0x3333);
    emu::unicorn::check(uc.uc_emu_start(engine.get(), kCode, 0, 0, 100000), "uc_emu_start");
    Outcome o;
    o.result = static_cast<std::uint32_t>(get(UC_X86_REG_DX)) << 16 | get(UC_X86_REG_AX);
    o.rest = static_cast<std::uint32_t>(get(UC_X86_REG_CX)) << 16 | get(UC_X86_REG_BX);
    o.sp = get(UC_X86_REG_SP), o.bp = get(UC_X86_REG_BP), o.si = get(UC_X86_REG_SI), o.di = get(UC_X86_REG_DI);
    uc.uc_mem_read(engine.get(), kNumber, &o.number, 4);
    o.stack.resize(16);
    uc.uc_mem_read(engine.get(), o.sp, o.stack.data(), o.stack.size());
    return o;
}

std::string call(const std::string& name, bool far_code) { return std::format("{}    call {}\n", far_code ? "    push cs\n" : "", name); }
std::string pushed(std::uint32_t v) { return std::format("    push word {}\n    push word {}\n", v >> 16, v & 0xFFFF); }
std::string in_registers(std::string_view high, std::string_view low, std::uint32_t v) { return std::format("    mov {}, {}\n    mov {}, {}\n", low, v & 0xFFFF, high, v >> 16); }

void check_kept(const Outcome& o) {
    CB_CHECK_EQ(o.sp, kStack);
    CB_CHECK_EQ(o.bp, 0x1111);
    CB_CHECK_EQ(o.si, 0x2222);
    CB_CHECK_EQ(o.di, 0x3333);
}

std::uint32_t right(LongOperator op, std::uint32_t a, std::uint32_t b) {
    const auto sa = static_cast<std::int32_t>(a), sb = static_cast<std::int32_t>(b);
    switch (op) {
    case LongOperator::Mul: return a * b;
    case LongOperator::Div: return static_cast<std::uint32_t>(sa / sb);
    case LongOperator::UnsignedDiv: return a / b;
    case LongOperator::Rem: return static_cast<std::uint32_t>(sa % sb);
    case LongOperator::UnsignedRem: return a % b;
    case LongOperator::Shl: return a << b;
    case LongOperator::Shr: return static_cast<std::uint32_t>(sa >> b);
    case LongOperator::UnsignedShr: return a >> b;
    }
    return 0;
}

constexpr std::array<std::uint32_t, 8> kNumbers = {1, 7, 0xFFFF, 0x10000, 0x12345678, 0x80000000, 0xFFFFFFFF, 0xFFFF0001};

}  // namespace

CB_TEST("long_routines16.assembled_they_multiply_divide_and_shift", [] {
    const std::size_t half = codegen16::kLongRoutines / 2;
    for (std::size_t i = 0; i < codegen16::kLongRoutines; ++i) {
        const std::string name(codegen16::kLongRoutineNames[i]);
        const bool far_code = i >= half;
        const auto form = static_cast<LongForm>(i / codegen16::kLongOperators % codegen16::kLongForms);
        const auto op = static_cast<LongOperator>(i % codegen16::kLongOperators);
        const bool shifts = op == LongOperator::Shl || op == LongOperator::Shr || op == LongOperator::UnsignedShr;
        const auto one = [&](std::uint32_t a, std::uint32_t b) {
            std::string body;
            if (form == LongForm::Values) {
                body = shifts ? in_registers("dx", "ax", a) + std::format("    mov cl, {}\n", b) : pushed(b) + pushed(a);
            } else {
                body = shifts ? std::format("    push word {}\n", b) : pushed(b);
                body += (form == LongForm::Far ? std::string("    push ds\n") : std::string()) + std::format("    push word {}\n", kNumber);
            }
            const Outcome o = run(body + call(name, far_code), name, far_code, a);
            CB_CHECK_EQ(o.result, right(op, a, b));
            if (form != LongForm::Values) CB_CHECK_EQ(o.number, right(op, a, b));
            check_kept(o);
        };
        for (const std::uint32_t a : kNumbers) {
            if (shifts) {
                for (const std::uint32_t b : {0u, 1u, 15u, 16u, 31u}) one(a, b);
            } else {
                for (const std::uint32_t b : kNumbers)
                    if (a != 0x80000000 || b != 0xFFFFFFFF || op == LongOperator::Mul) one(a, b);
            }
        }
    }
});

CB_TEST("long_routines16.assembled_open_watcoms_own_give_the_rest_too", [] {
    for (const bool far_code : {false, true})
        for (const std::uint32_t a : kNumbers)
            for (const std::uint32_t b : kNumbers) {
                const std::string body = in_registers("dx", "ax", a) + in_registers("cx", "bx", b);
                const auto of = [&](const std::string& name) {
                    const Outcome o = run(body + call(name, far_code), name, far_code);
                    check_kept(o);
                    return o;
                };
                CB_CHECK_EQ(of("__U4M").result, a * b);
                CB_CHECK_EQ(of("__U4D").result, a / b);
                CB_CHECK_EQ(of("__U4D").rest, a % b);
                if (a == 0x80000000 && b == 0xFFFFFFFF) continue;
                CB_CHECK_EQ(of("__I4D").result, right(LongOperator::Div, a, b));
                CB_CHECK_EQ(of("__I4D").rest, right(LongOperator::Rem, a, b));
            }
});

CB_TEST("long_routines16.assembled_the_others", [] {
    for (const bool far_code : {false, true}) {
        const std::string kind = far_code ? "F" : "N";
        // the frame is that much lower, and what was on the stack before it is where it was
        const Outcome frame = run("    push word 7\n    mov ax, 100\n" + call("__a" + kind + "chkstk", far_code), "__a" + kind + "chkstk", far_code);
        CB_CHECK_EQ(frame.sp, kStack - 2 - 100);
        // (with the size in CX: what `r` stands for, the other registers keep the arguments)
        const Outcome kept = run("    push word 7\n    mov ax, 5\n    mov dx, 6\n    mov cx, 100\n" + call("__a" + kind + "rchkstk", far_code), "__a" + kind + "rchkstk", far_code);
        CB_CHECK_EQ(kept.sp, kStack - 2 - 100);
        CB_CHECK_EQ(kept.result, 0x00060005u);
        CB_CHECK_EQ(kept.si, 0x2222);
        CB_CHECK_EQ(kept.bp, 0x1111);
        // 3000:0010 - 1000:0020, with segments 1000h apart for 64 KB
        const Outcome far_apart = run(pushed(0x10000020) + pushed(0x30000010) + call("__a" + kind + "ahdiff", far_code), "__a" + kind + "ahdiff", far_code);
        CB_CHECK_EQ(far_apart.result, 0x1FFF0u);
        check_kept(far_apart);
        const Outcome whole = run("    push word 0C020h\n    push word 0\n    mov bp, sp\n    fld dword [bp]\n    add sp, 4\n    mov bp, 1111h\n" + call("__a" + kind + "ftol", far_code), "__a" + kind + "ftol", far_code);
        CB_CHECK_EQ(whole.result, static_cast<std::uint32_t>(-2));   // -2.5
        check_kept(whole);
        for (const std::uint32_t by : {0u, 1u, 16u, 31u}) {
            const std::string body = in_registers("dx", "ax", 0x92345679) + std::format("    mov cl, {}\n", by);
            const std::uint32_t left = by == 0 ? 0x92345679 : 0x92345679u << by | 0x92345679u >> (32 - by), to_right = by == 0 ? 0x92345679 : 0x92345679u >> by | 0x92345679u << (32 - by);
            CB_CHECK_EQ(run(body + call("__a" + kind + "llrot", far_code), "__a" + kind + "llrot", far_code).result, left);
            CB_CHECK_EQ(run(body + call("__a" + kind + "lrrot", far_code), "__a" + kind + "lrrot", far_code).result, to_right);
        }
    }
});

CB_TEST("long_routines16.an_object_holds_the_routines_asked_for", [] {
    const std::set<std::string> names = {"__aFlmul", "__aFulmul", "__aFahdiff", "__fac"};
    const auto [publics, externals] = formats::omf::names_of(build::long_routines_object(names, true, "longs_TEXT", "XCODE"));
    CB_CHECK(publics == names);
    CB_CHECK(externals == std::set<std::string>{"__AHSHIFT"});
});
