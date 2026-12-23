// cb-unity: alone
// The Switch lane's AArch64 on the p-code core (pcode_cpu_a64.cpp) against Unicorn's AArch64 (QEMU's translator, CPU model "max"): COMPARE AND SWAP of every size and form, the
// registers and the data memory they leave. (The Advanced SIMD and floating-point words are checked against Unicorn in pcode_ops_a64_test.cpp; the hand-written tests of every
// instruction group and of the data aborts are emulate.a64.* in emulate/a64_test.cpp.)
#include <bit>
#include <cstdio>
#include <format>
#include <map>
#include <memory>
#include <random>
#include <string>

#include "core/env.hpp"
#include "core/testing.hpp"
#include "decompile/a64.hpp"
#include "emulate/a64.hpp"
#include "emulate/cpu/pcode_cpu_a64.hpp"
#include "emulate/cpu/pcode_cpu_a64_unicorn.hpp"

namespace cb {
namespace {

namespace ea = cb::emulate::a64;
namespace da = cb::decompile::a64;

constexpr std::uint64_t kCode = 0x10000, kCodeSize = 0x1000, kData = 0x100000, kDataSize = 0x10000, kRo = 0x200000, kRoSize = 0x1000;

// What one run leaves: the registers, the way it ended and what changed in memory.
struct Outcome {
    emulate::pcode_cpu::A64End end;
    ea::Registers regs;
    std::uint64_t steps = 0;
    std::vector<std::pair<std::uint64_t, std::uint8_t>> changes;
};

struct Case {
    ea::Regions regions;
    ea::Registers regs;
};

Outcome play(const Case& c, std::uint64_t max_steps) {
    ea::Memory memory(c.regions);
    memory.map_writable(kData, kDataSize);
    ea::Cpu cpu(memory);
    cpu.regs = c.regs;
    Outcome o;
    o.end = emulate::pcode_cpu::run_a64(cpu, max_steps);
    o.regs = cpu.regs;
    o.steps = cpu.steps;
    o.changes = memory.changes(1 << 20);
    return o;
}

std::uint64_t value(std::mt19937_64& rng) {
    switch (rng() % 14) {
        case 0: return 0;
        case 1: return 1;
        case 2: return ~0ull;
        case 3: return rng() % 64;
        case 4: return 0x7FFFFFFFull + rng() % 3 - 1;
        case 5: return 0x80000000ull + rng() % 3 - 1;
        case 6: return 0x7FFFFFFFFFFFFFFFull + rng() % 3 - 1;
        case 7: return 0x8000000000000000ull;
        case 8: case 9: return kData + rng() % (kDataSize - 0x100);
        case 10: return (kData + rng() % (kDataSize - 0x100)) & ~7ull;
        case 11: return kRo + rng() % kRoSize;
        case 12: return kCode + (rng() % kCodeSize & ~3ull);
        default: return rng();
    }
}

// A 64-bit pattern that is interesting as a double, as two singles, as a half, or just bits.
std::uint64_t vector_value(std::mt19937_64& rng) {
    static const double specials[] = {0.0, -0.0, 1.0, -1.0, 0.5, 2.0, 3.5, -7.25, 1e300, -1e300, 1e-300, 4.9e-324, 65504.0, 65520.0, 1e10, 123456789.0, 0.1, 1.0 / 3.0};
    static const float fspecials[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, 2.0f, 3.5f, -7.25f, 3e38f, -3e38f, 1e-38f, 1e-45f, 65504.0f, 1e10f, 16777216.0f, 0.1f};
    const auto single = [&] { return std::bit_cast<std::uint32_t>(fspecials[rng() % std::size(fspecials)]); };
    switch (rng() % 10) {
        case 0: case 1: return std::bit_cast<std::uint64_t>(specials[rng() % std::size(specials)]);
        case 2: case 3: return static_cast<std::uint64_t>(single()) | (rng() % 2 ? static_cast<std::uint64_t>(single()) << 32 : 0);
        case 4: return 0x7FF8000000000000ull | (rng() % 2);   // NaN
        case 5: return rng() % 2 ? 0x7FF0000000000000ull : 0xFFF0000000000000ull;   // infinity
        case 6: return 0x7FC00000u | (rng() % 2 ? 0x80000000u : 0);
        case 7: return rng() % 100000;
        default: return rng();
    }
}

Case make_case(std::mt19937_64& rng, const std::vector<std::uint32_t>& words) {
    Case c;
    auto regions = std::make_shared<std::vector<ea::Region>>();
    ea::Region code;
    code.address = kCode;
    for (const std::uint32_t w : words)
        for (unsigned i = 0; i < 4; ++i) code.bytes.push_back(static_cast<std::uint8_t>(w >> (8 * i)));
    code.bytes.resize(kCodeSize, 0);
    regions->push_back(std::move(code));
    ea::Region ro;
    ro.address = kRo;
    for (std::size_t i = 0; i < kRoSize; ++i) ro.bytes.push_back(static_cast<std::uint8_t>(rng()));
    regions->push_back(std::move(ro));
    ea::Region data;   // (the data: the writable memory starts from this)
    data.address = kData;
    data.writable = true;
    for (std::size_t i = 0; i < kDataSize; ++i) data.bytes.push_back(static_cast<std::uint8_t>(rng() % 5 == 0 ? rng() : i * 7));
    regions->push_back(std::move(data));
    c.regions = regions;
    for (std::uint64_t& x : c.regs.x) x = value(rng);
    c.regs.x[30] = ea::kReturnAddress;
    c.regs.sp = kData + 0x8000 + (rng() % 0x100 & ~0xFull);
    c.regs.pc = kCode;
    c.regs.nzcv = static_cast<std::uint32_t>(rng() & 0xF0000000u);
    for (ea::V128& v : c.regs.v) v = {vector_value(rng), rng() % 3 == 0 ? vector_value(rng) : 0};
    c.regs.tpidr_el0 = kData + 0x4000;
    c.regs.tpidrro_el0 = kData + 0x5000;
    return c;
}

// A word the lane's decoder knows, drawn from the instruction rows evenly: `per_row` of each row at most.
struct Word {
    std::uint32_t word;
    std::uint16_t row;
    da::Op op;
    std::string mnemonic;
};

std::vector<Word> draw_words(std::mt19937_64& rng, unsigned per_row, unsigned attempts) {
    std::map<std::uint16_t, unsigned> taken;
    std::vector<Word> words;
    for (unsigned n = 0; n < attempts; ++n) {
        std::uint32_t w = static_cast<std::uint32_t>(rng());
        if (rng() % 4 == 0) w = (w & 0xFFFF03E0u) | ((rng() % 32) << 5) | (w & 31);   // (a base of 31, the stack pointer, or a nearby register)
        const std::optional<da::Insn> insn = da::decode_word(w, kCode);
        if (!insn) continue;
        if (insn->op == da::Op::Svc || insn->op == da::Op::Brk || insn->op == da::Op::Hlt || insn->op == da::Op::Udf) {
            if (taken[insn->row]++ >= per_row / 8 + 1) continue;
        } else if (taken[insn->row]++ >= per_row) {
            continue;
        }
        if (insn->op == da::Op::LdStPair && (w >> 22 & 1) && (w & 31) == (w >> 10 & 31)) continue;   // (a pair load into one register twice: the manual leaves which value stays unpredictable)
        words.push_back({w, insn->row, insn->op, std::string(insn->mnemonic)});
    }
    return words;
}

bool touches_memory(da::Op op) {
    switch (op) {
        case da::Op::LdStImm: case da::Op::LdStReg: case da::Op::LdLit: case da::Op::LdStPair: case da::Op::LdStExcl: case da::Op::LdStAtomic: case da::Op::SimdLdStMulti:
        case da::Op::SimdLdStSingle: case da::Op::Sys: case da::Op::Sysl: return true;
        default: return false;
    }
}

bool is_flow(da::Op op) {
    switch (op) {
        case da::Op::B: case da::Op::Bl: case da::Op::BCond: case da::Op::Cbz: case da::Op::Tbz: case da::Op::Br: case da::Op::Blr: case da::Op::Ret: case da::Op::Eret: case da::Op::Svc:
        case da::Op::Hvc: case da::Op::Smc: case da::Op::Brk: case da::Op::Hlt: case da::Op::Udf: return true;
        default: return false;
    }
}

// What the lane left against what Unicorn leaves after the first `count` words of `words`: the registers (general, stack pointer, vector, flags) and the data memory.
// Empty: the same. `ran` says whether Unicorn could run them (it faults on a CPU feature it lacks, or on the read-only region it has no copy of).
std::string against_unicorn(emulate::a64_uc::Unicorn& unicorn, const Case& c, const std::vector<std::uint32_t>& words, std::size_t count, const Outcome& lane, bool& ran) {
    std::vector<std::uint8_t> data(emulate::a64_uc::kDataBytes);
    {
        ea::Memory memory(c.regions);
        memory.read_bytes(kData, data.size(), data.data());
    }
    const std::vector<std::uint8_t> before = data;
    ea::Registers want;
    std::string why, out;
    ran = emulate::a64_uc::run_unicorn_program(unicorn, words, count, c.regs, data, want, why);
    if (!ran) return {};
    const auto reg = [&](const std::string& name, std::uint64_t unicorn_value, std::uint64_t lane_value) {
        if (unicorn_value != lane_value) out += std::format("{}[unicorn {:X} lane {:X}] ", name, unicorn_value, lane_value);
    };
    for (unsigned i = 0; i < 31; ++i) reg(std::format("x{}", i), want.x[i], lane.regs.x[i]);
    reg("sp", want.sp, lane.regs.sp);
    reg("nzcv", want.nzcv, lane.regs.nzcv);
    for (unsigned i = 0; i < 32; ++i) {
        reg(std::format("v{}.lo", i), want.v[i].lo, lane.regs.v[i].lo);
        reg(std::format("v{}.hi", i), want.v[i].hi, lane.regs.v[i].hi);
    }
    std::vector<std::pair<std::uint64_t, std::uint8_t>> changed;
    for (std::uint64_t i = 0; i < kDataSize; ++i)
        if (data[i] != before[i]) changed.emplace_back(kData + i, data[i]);
    if (changed != lane.changes) out += "memory[unicorn differs] ";
    return out;
}

// Random words (and programs of them) on the lane and on Unicorn: where the lane runs them to the end and Unicorn can too, every register and the data memory must be the same.
void compare_random(bool single, const char* title) {
    std::mt19937_64 rng(single ? 20261201 : 20261202);
    const unsigned scale = [] {
        const auto given = env::get("CB_PCODE_EXHAUSTIVE");
        return given && !given->empty() && *given != "0" ? static_cast<unsigned>(std::strtoul(given->c_str(), nullptr, 10)) : 1u;
    }();
    const std::vector<Word> words = draw_words(rng, single ? 24 * scale : 10 * scale, single ? 3000000 : 1500000);
    emulate::a64_uc::Unicorn unicorn(true);
    std::map<std::string, unsigned> by_kind;
    std::map<std::string, std::string> example;
    unsigned runs = 0, compared = 0, different = 0, lane_stopped = 0, unicorn_lacks = 0;
    std::uint64_t executed = 0;
    emulate::pcode_cpu::reset_a64_share();
    std::vector<std::uint32_t> pool;   // (the straight-line words programs are made of)
    for (const Word& w : words)
        if (!is_flow(w.op)) pool.push_back(w.word);
    const unsigned program_count = static_cast<unsigned>(words.size() / 6);
    const unsigned total = single ? static_cast<unsigned>(words.size()) : program_count;
    for (unsigned n = 0; n < total; ++n) {
        std::vector<std::uint32_t> code;
        std::string culprit_name = "?";
        if (single) {
            code = {words[n].word, 0xD65F03C0u /* ret */};
            culprit_name = words[n].mnemonic;
        } else {
            for (unsigned k = 0; k < 24; ++k) code.push_back(pool[rng() % pool.size()]);
            code.push_back(0xD65F03C0u);
        }
        const Case c = make_case(rng, code);
        Outcome lane = play(c, single ? 1 : 40);
        ++runs;
        executed += lane.steps;
        std::size_t count = code.size() - 1;
        if (lane.end.end != ea::End::Return && !(single && lane.end.end == ea::End::Limit)) {   // (a stop: an abort, an instruction the lane does not run)
            // A program is compared up to the instruction it stopped on (straight-line words: the ones before it ran to their end); a single word has nothing before it.
            const std::uint64_t at = lane.regs.pc;
            if (single || at < kCode || (at - kCode) / 4 == 0 || (at - kCode) / 4 >= code.size() - 1) {
                ++lane_stopped;
                continue;
            }
            count = static_cast<std::size_t>((at - kCode) / 4);
            lane = play(c, count);
            if (lane.end.end != ea::End::Limit) {
                ++lane_stopped;
                continue;
            }
        }
        bool ran = false;
        std::string fields = against_unicorn(unicorn, c, code, count, lane, ran);
        if (!ran) {
            ++unicorn_lacks;
            continue;
        }
        ++compared;
        if (fields.empty()) continue;
        ++different;
        if (!single) {   // (a program: the first instruction after which they differ)
            for (unsigned k = 1; k <= count; ++k) {
                const Outcome part = play(c, k);
                bool part_ran = false;
                const std::string diff = against_unicorn(unicorn, c, code, k, part, part_ran);
                if (part_ran && !diff.empty()) {
                    const auto insn = da::decode_word(code[k - 1], kCode + 4 * (k - 1));
                    culprit_name = insn ? std::string(insn->mnemonic) : "?";
                    fields = std::format("[step {} {:08X}] ", k, code[k - 1]) + diff;
                    break;
                }
            }
        } else {
            fields = std::format("{:08X} ", code[0]) + fields;
            const std::uint32_t w0 = code[0];
            fields += std::format("(in: vn {:X}:{:X} vm {:X} va {:X} vd {:X})", c.regs.v[w0 >> 5 & 31].hi, c.regs.v[w0 >> 5 & 31].lo, c.regs.v[w0 >> 16 & 31].lo, c.regs.v[w0 >> 10 & 31].lo, c.regs.v[w0 & 31].lo);
        }
        const std::string key = std::string(single ? "1: " : "N: ") + culprit_name;
        ++by_kind[key];
        if (!example.count(key)) example[key] = fields;
    }
    const emulate::pcode_cpu::A64Share share = emulate::pcode_cpu::a64_share();
    std::printf("pcode_cpu %s: %u runs, %llu instructions, %u compared with Unicorn (%u stopped on the lane, %u Unicorn could not run), %u differ; steps on the emulator %llu, on the adapter itself %llu, made again after a refused access %llu\n", title, runs,
                static_cast<unsigned long long>(executed), compared, lane_stopped, unicorn_lacks, different, static_cast<unsigned long long>(share.emulator), static_cast<unsigned long long>(share.adapter),
                static_cast<unsigned long long>(share.replayed));
    unsigned shown = 0;
    for (const auto& [k, count] : by_kind)
        if (++shown <= 600) std::printf("    %u x %s   e.g. %s\n", count, k.c_str(), example[k].substr(0, 500).c_str());
    CB_CHECK(share.emulator > 0);
    CB_CHECK(compared > runs / 4);
    CB_CHECK_EQ(different, 0u);
}

}  // namespace

// Load-exclusive, clear and store-exclusive sequences on a few addresses (a store-exclusive of the size of the load before it, on the same base, its status in a register of its own):
// the monitor must be the manual's, as Unicorn has it.
void compare_exclusives() {
    std::mt19937_64 rng(20261203);
    emulate::a64_uc::Unicorn unicorn(true);
    unsigned runs = 0, different = 0, unicorn_lacks = 0;
    emulate::pcode_cpu::reset_a64_share();
    for (unsigned n = 0; n < 4000; ++n) {
        std::vector<std::uint32_t> code;
        for (unsigned k = 0; k < 4; ++k) {
            const std::uint32_t size = static_cast<std::uint32_t>(rng() % 4) << 30, rt = static_cast<std::uint32_t>(3 + rng() % 7), rt2 = static_cast<std::uint32_t>(3 + rng() % 7);
            const std::uint32_t rs = static_cast<std::uint32_t>(10 + rng() % 3), rn = rng() % 8 == 0 ? 31 : static_cast<std::uint32_t>(1 + rng() % 2), order = static_cast<std::uint32_t>(rng() % 2) << 15;
            const bool pair = rng() % 3 == 0, wide = rng() % 2 != 0;
            if (pair && rt == rt2) continue;
            const std::uint32_t pair_size = wide ? 0x40000000u : 0;
            if (pair) code.push_back(0x887F0000u | pair_size | order | rt2 << 10 | rn << 5 | rt);   // ldxp, ldaxp
            else code.push_back(0x085F7C00u | size | order | rn << 5 | rt);                           // ldxr, ldaxr
            if (rng() % 4 == 0) code.push_back(0xD503305Fu);                                        // clrex
            if (pair) code.push_back(0x88200000u | pair_size | order | rs << 16 | rt2 << 10 | rn << 5 | rt);   // stxp, stlxp
            else code.push_back(0x08007C00u | size | order | rs << 16 | rn << 5 | rt);                          // stxr, stlxr
        }
        code.push_back(0xD65F03C0u);
        Case c = make_case(rng, code);
        c.regs.x[1] = kData + 0x100 + 16 * (rng() % 3);
        c.regs.x[2] = rng() % 2 ? c.regs.x[1] : kData + 0x100 + 16 * (rng() % 3);
        c.regs.sp = c.regs.x[1];
        const Outcome lane = play(c, 40);
        ++runs;
        bool ran = false;
        const std::string fields = lane.end.end == ea::End::Return ? against_unicorn(unicorn, c, code, code.size() - 1, lane, ran) : std::string();
        if (!ran) {
            ++unicorn_lacks;
            continue;
        }
        if (fields.empty()) continue;
        if (++different <= 6) std::printf("  program %u: %s\n", n, fields.substr(0, 300).c_str());
    }
    const emulate::pcode_cpu::A64Share share = emulate::pcode_cpu::a64_share();
    std::printf("pcode_cpu a64 exclusives: %u runs, %u differ from Unicorn, %u not compared; steps on the emulator %llu, on the adapter %llu\n", runs, different, unicorn_lacks,
                static_cast<unsigned long long>(share.emulator), static_cast<unsigned long long>(share.adapter));
    CB_CHECK(unicorn_lacks < runs / 4);
    CB_CHECK_EQ(different, 0u);
}

// COMPARE AND SWAP (CAS, CASA, CASAL, CASL, with B and H) and CASP of every size, on the lane (the description with the adapter's fixes) and on Unicorn (CPU model
// "max", which has the 8.1 atomics): the registers and the data memory they leave must be the same.
void compare_and_swap() {
    std::mt19937_64 rng(20261204);
    emulate::a64_uc::Unicorn unicorn(true);
    unsigned runs = 0, different = 0, unicorn_lacks = 0;
    std::map<std::string, std::pair<unsigned, unsigned>> by_kind;   // (runs, differences) of each form
    for (unsigned n = 0; n < 6000; ++n) {
        const bool pair = rng() % 3 == 0;
        const unsigned size = pair ? 2 + static_cast<unsigned>(rng() % 2) : static_cast<unsigned>(rng() % 4);   // (CASP: 32 or 64 bits a register)
        unsigned rs = static_cast<unsigned>(rng() % 8), rt = static_cast<unsigned>(rng() % 8);
        if (pair && rng() % 10 != 0) rs &= ~1u, rt &= ~1u;   // (an odd register of a pair is undefined: a tenth of the words)
        if (!pair && rng() % 12 == 0) rs = 31;   // (the zero register: compares against zero, discards the old value)
        if (rng() % 12 == 0 && !pair) rt = 31;
        const std::uint32_t acquire = static_cast<std::uint32_t>(rng() % 2), release = static_cast<std::uint32_t>(rng() % 2);
        const std::uint32_t word = pair ? (size - 2) << 30 | 0x08207C00u | acquire << 22 | release << 15 | rs << 16 | 8u << 5 | rt
                                        : size << 30 | 0x08A07C00u | acquire << 22 | release << 15 | rs << 16 | 8u << 5 | rt;
        Case c = make_case(rng, {word, 0xD65F03C0u});
        c.regs.x[8] = kData + 0x100 + 16 * (rng() % 8);
        {   // (make the comparison succeed half the time)
            ea::Memory memory(c.regions);
            const unsigned bytes = 1u << size;
            const std::uint64_t mask = bytes == 8 ? ~0ull : (1ull << (8 * bytes)) - 1;
            for (unsigned i = 0; i < (pair ? 2u : 1u); ++i) {
                std::uint64_t old = 0;
                memory.read(c.regs.x[8] + i * bytes, bytes, old);
                if (rs + i < 31 && rng() % 2 == 0) c.regs.x[rs + i] = old | (rng() % 2 ? ~mask : 0);
            }
        }
        const Outcome lane = play(c, 4);
        ++runs;
        std::string fields;
        // Unicorn: the registers and the data window after the one instruction (when the lane ran it)
        if (lane.end.end == ea::End::Return) {
            ea::Registers want;
            std::string why;
            std::vector<std::uint8_t> data(emulate::a64_uc::kDataBytes);
            {
                ea::Memory memory(c.regions);
                memory.map_writable(kData, kDataSize);
                memory.read_bytes(kData, data.size() < kDataSize ? data.size() : kDataSize, data.data());
            }
            ea::Registers in = c.regs;
            if (emulate::a64_uc::run_unicorn_data(unicorn, word, in, data, want, why)) {
                std::vector<std::pair<std::uint64_t, std::uint8_t>> changed;   // (what Unicorn changed, as Memory::changes lists it)
                ea::Memory memory(c.regions);
                memory.map_writable(kData, kDataSize);
                for (std::uint64_t i = 0; i < kDataSize; ++i) {
                    std::uint8_t b = 0;
                    memory.read_bytes(kData + i, 1, &b);
                    if (b != data[i]) changed.emplace_back(kData + i, data[i]);
                }
                for (unsigned i = 0; i < 31; ++i)
                    if (want.x[i] != lane.regs.x[i]) fields += std::format("x{}[unicorn {:X} lane {:X}] ", i, want.x[i], lane.regs.x[i]);
                if (changed != lane.changes) fields += "memory[unicorn differs] ";
            } else {
                ++unicorn_lacks;
            }
        }
        auto& kind = by_kind[std::format("{}{}", pair ? "casp" : "cas", 8 << size)];
        ++kind.first;
        if (!fields.empty()) ++kind.second;
        if (!fields.empty() && ++different <= 6) std::printf("  cas %08X: %s\n", word, fields.substr(0, 400).c_str());
    }
    std::printf("pcode_cpu a64 compare-and-swap: %u runs, %u differ (the lane against Unicorn), Unicorn could not run %u\n", runs, different, unicorn_lacks);
    for (const auto& [name, counts] : by_kind) std::printf("    %s: %u runs, %u differ\n", name.c_str(), counts.first, counts.second);
    CB_CHECK_EQ(different, 0u);
}

}  // namespace cb

CB_TEST("emulate.pcode_cpu.a64_instructions_run_as_on_unicorn", [] { cb::testing::require_unicorn(); cb::compare_random(true, "a64 instructions"); });

CB_TEST("emulate.pcode_cpu.a64_programs_run_as_on_unicorn", [] { cb::testing::require_unicorn(); cb::compare_random(false, "a64 programs"); });

CB_TEST("emulate.pcode_cpu.a64_exclusives_run_as_on_unicorn", [] { cb::testing::require_unicorn(); cb::compare_exclusives(); });

CB_TEST("emulate.pcode_cpu.a64_compare_and_swap_runs_as_the_manual_says", [] { cb::testing::require_unicorn(); cb::compare_and_swap(); });
