// The RSP on the one p-code emulator against the record of the interpreter it replaced: random instructions from random states, and random programs. Every
// register, the vector registers, the accumulator, the flags, SP_STATUS, the pc, DMEM, IMEM, RDRAM, the steps, how the run ended and the display lists handed
// to the RDP, of every case, go into one digest; the interpreter's digest of the same cases (0 cases differed when both ran, 2026-12-05) is what it must be.
#include <cstdio>
#include <format>
#include <string>
#include <vector>

#include "core/crypto.hpp"
#include "core/testing.hpp"
#include "emulate/cpu/pcode_cpu_rsp.hpp"

namespace cb::emulate {
namespace {

struct Rng {
    std::uint64_t state;
    std::uint64_t next() {
        std::uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(next() % n); }
    std::uint32_t word() { return static_cast<std::uint32_t>(next()); }
};

// Values that sit at the edges of what the vector unit and the scalar unit do.
std::uint32_t edge_value(Rng& r) {
    static constexpr std::uint32_t kEdges[] = {0, 1, 2, 0x7FFF, 0x8000, 0xFFFF, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 0x4000, 0xC000, 0x00FF, 0xFF00};
    switch (r.below(4)) {
        case 0: return kEdges[r.below(std::size(kEdges))];
        case 1: return r.below(0x200) & ~r.below(4);
        default: return r.word();
    }
}

// One instruction of the RSP's repertoire (and some words it has none for).
std::uint32_t random_word(Rng& r) {
    const std::uint32_t rs = r.below(32), rt = r.below(32), rd = r.below(32), sa = r.below(32);
    const std::uint32_t imm = r.below(4) == 0 ? r.below(0x10000) : r.below(0x80);
    switch (r.below(16)) {
        case 0: case 1: case 2: {   // SPECIAL
            static constexpr unsigned kFn[] = {0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x09, 0x0D, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B, 0x18, 0x1A, 0x0C, 0x30};
            return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | kFn[r.below(std::size(kFn))];
        }
        case 3: case 4: {   // immediates and LUI
            static constexpr unsigned kOp[] = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x18, 0x19};
            return (kOp[r.below(std::size(kOp))] << 26) | (rs << 21) | (rt << 16) | imm;
        }
        case 5: case 6: {   // scalar loads and stores
            static constexpr unsigned kOp[] = {0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x28, 0x29, 0x2B, 0x22, 0x26, 0x2A, 0x2E, 0x2F};
            return (kOp[r.below(std::size(kOp))] << 26) | (rs << 21) | (rt << 16) | (r.below(2) != 0 ? imm : r.below(0x1000));
        }
        case 7: {   // branches and jumps
            const std::uint32_t off = (r.below(17) - 8) & 0xFFFF;
            switch (r.below(7)) {
                case 0: return (0x04u << 26) | (rs << 21) | (rt << 16) | off;
                case 1: return (0x05u << 26) | (rs << 21) | (rt << 16) | off;
                case 2: return ((0x06u + r.below(2)) << 26) | (rs << 21) | off;
                case 3: return (0x01u << 26) | (rs << 21) | (std::array<std::uint32_t, 6>{0, 1, 0x10, 0x11, 0x02, 0x12}[r.below(6)] << 16) | off;
                case 4: return (0x02u << 26) | r.below(64);
                case 5: return (0x03u << 26) | r.below(64);
                default: return (rs << 21) | (rd << 11) | (r.below(2) != 0 ? 0x08u : 0x09u);   // JR JALR
            }
        }
        case 8: {   // coprocessor 0
            static constexpr unsigned kRs[] = {0, 4, 0, 4, 2, 5};
            return (0x10u << 26) | (kRs[r.below(std::size(kRs))] << 21) | (rt << 16) | (r.below(16) << 11);
        }
        case 9: {   // moves to and from the vector unit
            static constexpr unsigned kRs[] = {0, 2, 4, 6, 1, 3, 5};
            return (0x12u << 26) | (kRs[r.below(std::size(kRs))] << 21) | (rt << 16) | (rd << 11) | (r.below(16) << 7);
        }
        case 10: case 11: {   // vector loads and stores
            return ((r.below(2) != 0 ? 0x32u : 0x3Au) << 26) | (rs << 21) | (rt << 16) | (r.below(14) << 11) | (r.below(16) << 7) | r.below(0x80);
        }
        case 12: return r.word();
        default: {   // the vector computations
            static constexpr unsigned kFn[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x13, 0x14, 0x15, 0x1D,
                                               0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37};
            const unsigned fn = r.below(8) == 0 ? r.below(64) : kFn[r.below(std::size(kFn))];
            return (0x12u << 26) | (1u << 25) | (r.below(16) << 21) | (rt << 16) | (rs << 11) | (rd << 6) | fn;
        }
    }
}

constexpr std::uint32_t kBreak = 0x0000000D;

struct Case {
    Bytes sp = Bytes(2 * pcode_cpu::rsp::kMemSize, 0);
    Bytes rdram = Bytes(0x4000, 0);
    std::array<std::uint32_t, 32> r{};
    std::array<std::array<std::uint16_t, 8>, 32> v{};
    std::array<std::uint64_t, 8> acc{};
    std::uint16_t vco = 0, vcc = 0;
    std::uint8_t vce = 0;
    std::uint32_t pc = 0;
    std::uint64_t steps = 0;
};

Case make_case(Rng& r, unsigned words) {
    Case c;
    for (std::size_t i = 0; i < c.sp.size(); ++i) c.sp[i] = static_cast<std::uint8_t>(r.next());
    for (std::size_t i = 0; i < c.rdram.size(); ++i) c.rdram[i] = static_cast<std::uint8_t>(i * 131 + r.below(256) / 64);
    for (unsigned i = 1; i < 32; ++i) c.r[i] = edge_value(r);
    for (auto& reg : c.v)
        for (auto& lane : reg) lane = static_cast<std::uint16_t>(edge_value(r));
    for (auto& a : c.acc) a = r.next() & 0xFFFFFFFFFFFFull;
    c.vco = static_cast<std::uint16_t>(r.word());
    c.vcc = static_cast<std::uint16_t>(r.word());
    c.vce = static_cast<std::uint8_t>(r.word());
    for (unsigned i = 0; i < words; ++i) {
        const std::uint32_t w = i + 1 == words ? kBreak : random_word(r);
        for (unsigned b = 0; b < 4; ++b) c.sp[pcode_cpu::rsp::kMemSize + i * 4 + b] = static_cast<std::uint8_t>(w >> (24 - 8 * b));
    }
    c.steps = words * 4;
    return c;
}

// The same run on a core, as text: everything that is state when it ends.
template <class Core, class RunFn>
std::string run_case(Case c, RunFn run_core) {
    Core sp(c.sp, c.rdram);
    for (unsigned i = 0; i < 32; ++i) sp.gpr(i) = c.r[i];
    for (unsigned i = 0; i < 32; ++i) sp.vr(i) = c.v[i];
    for (unsigned i = 0; i < 8; ++i) sp.set_acc(i, c.acc[i]);
    sp.set_flags(c.vco, c.vcc, c.vce);
    std::string lists;
    sp.on_dpc = [&](std::uint32_t start, std::uint32_t end, bool xbus) { lists += std::format("[{:X} {:X} {}]", start, end, xbus); };
    const auto result = run_core(sp, c.pc, c.steps);
    std::string text = std::format("steps={} broke={} fault={} pc={:03X} status={:X} vco={:04X} vcc={:04X} vce={:02X} lists={}\n", result.steps, result.broke,
                                   result.fault.value_or("-"), sp.pc(), sp.status(), sp.vco(), sp.vcc(), sp.vce(), lists);
    for (unsigned i = 0; i < 32; ++i) text += std::format("{:X} ", sp.gpr(i));
    for (unsigned i = 0; i < 32; ++i)
        for (unsigned l = 0; l < 8; ++l) text += std::format("{:X} ", sp.vr(i)[l]);
    for (unsigned i = 0; i < 8; ++i) text += std::format("{:X} ", sp.acc(i));
    for (unsigned a = 0; a < 16; ++a) text += std::format("c{:X} ", sp.cop0(a));
    text += std::format("sp={:08X} rdram={:08X}", crypto::crc32(c.sp), crypto::crc32(c.rdram));
    return text;
}

std::string on_pcode(const Case& c) {
    return run_case<pcode_cpu::rsp::Rsp>(c, [](pcode_cpu::rsp::Rsp& sp, std::uint32_t pc, std::uint64_t steps) { return pcode_cpu::run(sp, pc, steps); });
}

// The digest of `count` cases of `words` words each.
std::uint32_t digest_of(std::uint64_t seed, unsigned count, unsigned words) {
    Rng r{seed};
    std::uint32_t digest = 0;
    for (unsigned n = 0; n < count; ++n) {
        const std::string a = on_pcode(make_case(r, words));
        digest = crypto::crc32(ByteView(reinterpret_cast<const std::uint8_t*>(a.data()), a.size()), digest);
    }
    return digest;
}

}  // namespace

CB_TEST("emulate.pcode_cpu.rsp_one_random_instruction_as_the_interpreter_ran_it", [] {
    CB_CHECK_EQ(digest_of(20261205, 30000, 2), 0x70605A00u);
});

CB_TEST("emulate.pcode_cpu.rsp_random_programs_as_the_interpreter_ran_them", [] {
    CB_CHECK_EQ(digest_of(20261206, 6000, 24), 0x934A187Eu);
});

}  // namespace cb::emulate
