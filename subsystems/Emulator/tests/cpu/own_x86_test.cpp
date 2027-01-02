// cb-unity: alone (file-local names that other files in a batch also use)
// CodeBreaker's own 16-bit and 32-bit x86 machines (emulate/cpu/own_x86.hpp) beside Unicorn: the same instruction from the same state, for random instructions, and the state after it.
// Where Unicorn is not (the 32-bit program) there is nothing to compare with.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "core/error.hpp"
#include "core/testing.hpp"
#include "core/unicorn_api.hpp"
#include "emulate/cpu/own_x86.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/x86.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

using namespace cb;

namespace {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using emu::unicorn::Api;

constexpr u32 kTable = 0x1000;   // the descriptors of 32-bit code
constexpr u32 kCode = 0x10000, kData = 0x20000, kStack = 0x30000, kEnd = 0x40000;
constexpr int kGeneral[8] = {UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX, UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI};
constexpr std::array<u8, 11> kPrefixBytes = {0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0x66, 0x67, 0xF0, 0xF2, 0xF3};
constexpr int kSegments[6] = {UC_X86_REG_ES, UC_X86_REG_CS, UC_X86_REG_SS, UC_X86_REG_DS, UC_X86_REG_FS, UC_X86_REG_GS};

struct State {
    u32 general[8]{}, flags = 0, ip = 0;
    u16 segments[6]{};
    std::array<u8, 16> xmm[8]{};
    std::vector<u8> memory;
    std::string accesses;
    uc_err error = UC_ERR_OK;
};

struct Side {
    const Api& api;
    uc_engine* uc = nullptr;
    std::string log;
    bool wrote_code = false;
    int bits_;
    Side(const Api& a, int bits) : api(a), bits_(bits) { open(); }
    void open() {
        if (uc != nullptr) api.uc_close(uc);
        const int bits = bits_;
        if (const uc_err e = api.uc_open(UC_ARCH_X86, bits == 16 ? UC_MODE_16 : UC_MODE_32, &uc); e != UC_ERR_OK) throw Error(std::format("uc_open: {}", static_cast<int>(e)));
        api.uc_mem_map(uc, 0, kEnd, UC_PROT_ALL);
        uc_hook hook = 0;
        api.uc_hook_add(uc, &hook, UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, reinterpret_cast<void*>(&access), this, 1, 0);
        api.uc_hook_add(uc, &hook, UC_HOOK_CODE, reinterpret_cast<void*>(&code), this, 1, 0);
    }
    ~Side() { api.uc_close(uc); }
    static void access(uc_engine*, uc_mem_type type, u64 at, int size, std::int64_t value, void* self) {
        if (type != UC_MEM_READ && at < kData && at + static_cast<u64>(size) > kCode) static_cast<Side*>(self)->wrote_code = true;
        static_cast<Side*>(self)->log += std::format("{}{:x}:{}={:x} ", type == UC_MEM_READ ? 'r' : 'w', at, size, type == UC_MEM_READ ? 0 : static_cast<u64>(value) & (size >= 8 ? ~u64{0} : (u64{1} << (8 * size)) - 1));
    }
    static void code(uc_engine*, u64 at, u32 size, void* self) { static_cast<Side*>(self)->log += std::format("@{:x}+{} ", at, size); }

    State run(const State& before, int bits, std::size_t count) {
        api.uc_ctl(uc, static_cast<uc_control_type>(UC_CTL_WRITE(UC_CTL_TB_FLUSH, 0)));
        api.uc_mem_write(uc, 0, before.memory.data(), before.memory.size());
        for (int i = 0; i < 8; ++i) api.uc_reg_write(uc, kGeneral[i], &before.general[i]);
        if (bits == 32) {
            uc_x86_mmr table{};
            table.base = kTable;
            table.limit = 0x3F;
            api.uc_reg_write(uc, UC_X86_REG_GDTR, &table);
        }
        for (const int i : {1, 2, 0, 3, 4, 5}) api.uc_reg_write(uc, kSegments[i], &before.segments[i]);
        for (int i = 0; i < 8; ++i) api.uc_reg_write(uc, UC_X86_REG_XMM0 + i, before.xmm[i].data());
        api.uc_reg_write(uc, UC_X86_REG_EFLAGS, &before.flags);
        log.clear();
        wrote_code = false;
        State after;
        after.error = api.uc_emu_start(uc, kCode, ~u64{0}, 0, count);
        after.accesses = log;
        for (int i = 0; i < 8; ++i) api.uc_reg_read(uc, kGeneral[i], &after.general[i]);
        for (int i = 0; i < 6; ++i) api.uc_reg_read(uc, kSegments[i], &after.segments[i]);
        for (int i = 0; i < 8; ++i) api.uc_reg_read(uc, UC_X86_REG_XMM0 + i, after.xmm[i].data());
        api.uc_reg_read(uc, UC_X86_REG_EFLAGS, &after.flags);
        api.uc_reg_read(uc, UC_X86_REG_EIP, &after.ip);
        after.memory.resize(kEnd);
        api.uc_mem_read(uc, 0, after.memory.data(), kEnd);
        return after;
    }
};

std::string difference(const State& own, const State& theirs, u32 start, const std::string& key) {
    std::string out;
    const auto say = [&](std::string_view what, u64 a, u64 b) {
        if (a != b) out += std::format(" {} {:x} not {:x};", what, a, b);
    };
    // (told to run one instruction, Unicorn stops before it says that it was no good one, and says that there is nothing where a jump goes)
    const bool untold = theirs.error == UC_ERR_OK && theirs.ip == start && (own.error == UC_ERR_INSN_INVALID || own.error == UC_ERR_EXCEPTION);
    if (own.error == UC_ERR_OK && theirs.error == UC_ERR_FETCH_UNMAPPED && (own.ip != start || own.segments[1] != theirs.segments[1] || own.segments[1] == kCode >> 4 || start == 0)) return out;
    const bool both = own.error == UC_ERR_INSN_INVALID && theirs.error == UC_ERR_READ_UNMAPPED;   // (LOCK where it may not be: Unicorn reads the operand first)
    if (!untold && !both) say("error", own.error, theirs.error);
    if (untold || both || (own.error != UC_ERR_OK && own.error == theirs.error)) return out;   // (what an instruction that fails had done already is nobody's to use)
    static constexpr const char* kNames[8] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    for (int i = 0; i < 8; ++i) say(kNames[i], own.general[i], theirs.general[i]);
    for (int i = 0; i < 6; ++i) say("segment", own.segments[i], theirs.segments[i]);
    for (int i = 0; i < 8; ++i)
        if (own.xmm[i] != theirs.xmm[i]) out += std::format(" xmm{};", i);
    say("flags", own.flags, theirs.flags);
    say("eip", own.ip, theirs.ip);
    if (own.memory != theirs.memory) out += " memory;";
    // (An SSE or MMX operand is read in pieces of another size, and only the half of it that is used; Unicorn has INS write twice.)
    static constexpr std::string_view kPieces[] = {"0f1", "0f2", "0f5", "0f6", "0f7", "0fc6", "0fd", "0fe", "0ff", "6c", "6d"};
    const bool pieces = std::any_of(std::begin(kPieces), std::end(kPieces), [&](std::string_view p) { return key.starts_with(p); });
    if (own.accesses != theirs.accesses && !pieces) out += std::format(" accesses [{}] not [{}];", own.accesses, theirs.accesses);
    return out;
}

// The opcodes with something of their own to say for a comparison of one instruction (the prefixes are drawn apart).
bool skipped(const std::vector<u8>& code, std::size_t at, int bits) {
    const u8 op = code[at], next = code[at + 1];
    if (op == 0xF4 || op == 0x62 || op == 0xC4 || op == 0xC5 || (op >= 0xD8 && op <= 0xDF) || op == 0x9B) return true;   // HLT, BOUND; VEX and EVEX forms; the x87 has its own test
    if (code[0] == 0xF0 && ((op >= 0x30 && op <= 0x33) || ((op == 0xF6 || op == 0xF7) && (code[at + 1] & 0x38) == 0x18))) return true;   // LOCK XOR of a register with itself, LOCK NEG: wrong in Unicorn
    if (op == 0xF1 || (op == 0x90 && code[0] == 0xF0)) return true;                              // ICEBP and LOCK NOP: invalid to Unicorn
    if ((op == 0xF6 || op == 0xF7) && (code[at + 1] & 0x38) == 8) return true;                   // the second TEST, also
    if (op == 0xC8 && std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), u8{0x66}) != 0) return true;   // ENTER with a 16-bit operand sets BP, not EBP as in Unicorn
    if (bits == 32 && op == 0xCF) return true;                                                   // IRET with a random flag for virtual-8086 mode
    if (bits == 16 && (op == 0xCA || op == 0xCB)) return true;                                   // a hook on memory makes Unicorn forget where a real mode RETF goes
    if ((op == 0xC6 || op == 0xC7) && code[at + 1] >= 0xF8) return true;                          // XABORT, XBEGIN
    if (op == 0x8F && (code[at + 1] & 0x38) != 0) return true;                                   // (no such form)
    if (op == 0xC2 || op == 0xCA) return (code[at + 2] & 0x80) != 0;                             // (Unicorn takes a count from 8000h up for a negative one)
    if (std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), u8{0xF2}) != 0 && std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), u8{0xF3}) != 0) return true;
    if (op != 0x0F) return false;
    const bool wide = (next >= 0x10 && next <= 0x17) || (next >= 0x28 && next <= 0x2F) || (next >= 0x50 && next <= 0x7F) || next == 0xC2 || (next >= 0xC4 && next <= 0xC6) || next >= 0xD0;
    const auto prefixes = [&](std::initializer_list<u8> which) { return std::count_if(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), [&](u8 b) { return std::find(which.begin(), which.end(), b) != which.end(); }); };
    if (next == 0xC3 && prefixes({0x66, 0xF2, 0xF3}) != 0) return true;     // (the length table has none)
    if ((wide || next == 0xC3) && (prefixes({0xF0}) != 0 || prefixes({0x66, 0xF2, 0xF3}) > 1)) return true;
    if ((next == 0x12 || next == 0x16) && code[at + 2] >= 0xC0 && prefixes({0x66}) != 0) return true;   // (no such forms, these four)
    if ((next == 0x71 || next == 0x72 || next == 0x73) && code[at + 2] < 0xC0) return true;
    if (next == 0xD6 && prefixes({0xF2, 0xF3}) != 0) return true;
    if (next == 0x50 && code[at + 2] < 0xC0) return true;       // (no such form)
    if (next >= 0x18 && next <= 0x1C) return true;              // (hints: some have forms that Unicorn refuses, some that the length table does not know)
    if (bits == 16 && wide) return true;   // (SSE is switched off in Unicorn's 16-bit machine)
    if (code[at + 2] >= 0xC0 && std::find(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), 0xF0) != code.begin() + static_cast<std::ptrdiff_t>(at)) return true;   // LOCK BTS of a register ends the whole process in Unicorn
    return next <= 0x0F || (next >= 0x20 && next <= 0x27) || (next >= 0x30 && next <= 0x3F) || next == 0xA2 || next == 0xAA || next == 0xAE || next == 0xC7 || next == 0xFF || next == 0xB9 || next == 0x6C || next == 0x6D || next == 0x78 || next == 0x79 || next == 0xA6 || next == 0xA7 || next == 0xB8;
}

struct Drawn {
    State before;
    std::string text, key;
};

Drawn draw(std::mt19937& random, int bits) {
    const auto below = [&](u32 n) { return static_cast<u32>(random() % n); };
    Drawn d;
    State& s = d.before;
    s.memory.assign(kEnd, 0);
    std::vector<u8> code;
    std::size_t at = 0;
    do {
        code.clear();
        static constexpr u8 kPrefixes[] = {0x66, 0x67, 0xF2, 0xF3, 0x26, 0x2E, 0x36, 0x3E, 0xF0};
        for (u32 n = below(3); n > 0; --n) code.push_back(kPrefixes[below(below(3) != 0 ? 2 : code.empty() ? 9 : 8)]);   // (LOCK first, or not at all)
        at = code.size();
        if (below(3) == 0) code.push_back(0x0F);
        while (code.size() < 16) code.push_back(static_cast<u8>(below(4) == 0 ? below(4) : below(256)));
    } while (skipped(code, at, bits) || std::find(kPrefixBytes.begin(), kPrefixBytes.end(), code[at]) != kPrefixBytes.end());
    std::copy(code.begin(), code.end(), s.memory.begin() + kCode);
    static const std::vector<u8> kNoise = [] {   // (another part of it each time)
        std::mt19937 fixed(1);
        std::vector<u8> noise(kEnd);
        for (u8& b : noise) b = static_cast<u8>(fixed());
        return noise;
    }();
    std::copy_n(kNoise.begin() + below(kData), kEnd - kData, s.memory.begin() + kData);
    for (u32& r : s.general) r = below(3) == 0 ? below(40) : static_cast<u32>(random());
    if (bits == 32) {
        for (const int r : {3, 5, 6, 7}) s.general[r] = kData + 0x4000 + below(0x4000);
        s.general[4] = kStack + 0x4000 + 4 * below(0x1000);
        if (below(2) == 0) s.general[0] = kData + below(0x1000);
        // none; flat code; flat data; data, code and read-only data from 0x8000 on; a 16-bit stack; data that is not present
        static constexpr u64 kDescriptors[8] = {0, 0x00CF9A000000FFFF, 0x00CF92000000FFFF, 0x00CF92008000FFFF, 0x00CF9A008000FFFF, 0x00CF90008000FFFF, 0x000092030000FFFF, 0x00CF12000000FFFF};
        std::memcpy(s.memory.data() + kTable, kDescriptors, sizeof kDescriptors);
        for (u16& r : s.segments) r = below(4) == 0 ? 0x18 : 0x10;
        s.segments[1] = 0x08;
        s.segments[2] = 0x10;
        if (below(4) == 0) s.general[0] = 8 * below(9);   // (a selector, now and then)
    } else {
        for (const int r : {3, 5, 6, 7}) s.general[r] = 0x4000 + below(0x4000);
        s.general[4] = 0x4000 + 2 * below(0x2000);
        for (u16& r : s.segments) r = kData >> 4;
        s.segments[1] = kCode >> 4;
        s.segments[2] = kStack >> 4;
    }
    for (auto& x : s.xmm)
        for (u8& b : x) b = static_cast<u8>(random());
    s.flags = 2 | (random() & 0xCD5);
    for (int i = 0; i < 12; ++i) d.text += std::format("{:02x}", code[static_cast<std::size_t>(i)]);
    for (std::size_t i = 0; i < at; ++i) d.key += std::format("{:02x} ", code[i]);
    d.key = code[at] == 0x0F ? std::format("0f{:02x}/{}", code[at + 1], (code[at + 2] >> 3) & 7) : std::format("{:02x}/{}", code[at], (code[at + 1] >> 3) & 7);
    return d;
}

void compare(int bits, int cases) {
    testing::require_unicorn();
    Side own(emulate::own_x86::table(), bits), theirs(emu::unicorn::api(), bits);
    std::mt19937 random(20261223);
    std::map<std::string, std::pair<int, std::string>> wrong;
    for (int i = 0; i < cases; ++i) {
        const Drawn d = draw(random, bits);
        const State a = own.run(d.before, bits, 1);
        const State b = theirs.run(d.before, bits, 1);
        testing::count_check();
        const u32 start = bits == 16 ? 0 : kCode;
        const bool in_code = own.wrote_code;   // (Unicorn begins again when the page it runs in is written)
        if (const std::string how = in_code ? "" : difference(a, b, start, d.key); !how.empty())
            if (auto& w = wrong[d.key]; w.first++ == 0) w.second = std::format("{} (flags {:x}, ecx {:x}):{}", d.text, d.before.flags, d.before.general[1], how);
        if (bits == 32 && (b.error != UC_ERR_OK || b.segments[1] != d.before.segments[1] || a.error != UC_ERR_OK)) {   // (a far transfer or a failure may leave another privilege level)
            own.open();
            theirs.open();
        }
    }
    for (const auto& [key, w] : wrong) testing::record_failure(__FILE__, __LINE__, std::format("{} {} times, first {}", key, w.first, w.second));
}

// Four values loaded, one x87 instruction, and what the stack holds after it.
void compare_x87(int cases) {
    testing::require_unicorn();
    Side own(emulate::own_x86::table(), 32), theirs(emu::unicorn::api(), 32);
    std::mt19937 random(87);
    std::map<std::string, std::pair<int, std::string>> wrong;
    for (int i = 0; i < cases; ++i) {
        State s = draw(random, 32).before;
        const auto below = [&](u32 n) { return static_cast<u32>(random() % n); };
        for (int k = 0; k < 6; ++k) {
            const double v = below(3) == 0 ? static_cast<double>(static_cast<int>(below(2001)) - 1000) : (static_cast<double>(static_cast<int>(random())) / static_cast<double>(1 + below(100000)));
            std::memcpy(s.memory.data() + kData + 8 * k, &v, 8);
        }
        std::vector<u8> code{0xDB, 0xE3};   // fninit
        const auto absolute = [&](u8 op, u8 field, u32 at) {
            code.insert(code.end(), {op, static_cast<u8>(5 | (field << 3)), static_cast<u8>(at), static_cast<u8>(at >> 8), static_cast<u8>(at >> 16), static_cast<u8>(at >> 24)});
        };
        for (u32 k = 0; k < 4; ++k) absolute(0xDD, 0, kData + 8 * k);   // fld qword
        const u32 drawn = below(256);
        const u8 op = static_cast<u8>(0xD8 + below(8)), form = static_cast<u8>(drawn >= 0xC0 && !(op == 0xD9 && drawn >= 0xE0) && !(op == 0xDF && drawn == 0xE0) ? drawn & ~4u : drawn), field = (form >> 3) & 7;   // (ST4 to ST7 are empty)
        if (form < 0xC0) {
            if ((op == 0xD9 && (field == 1 || (field >= 4 && field != 5 && field != 7))) || (op == 0xDB && (field == 4 || field == 6)) || (op == 0xDD && field >= 4 && field != 7) || (op == 0xDF && (field == 4 || field == 6)) || (op == 0xDD && field == 5) || (op == 0xDB && field == 5)) continue;
            if (op == 0xD9 && field == 5) continue;   // (a random control word; FLDENV, FSAVE and BCD: not compared)
            absolute(op, field, kData + 32);
        } else {
            const bool known = op == 0xD8 || (op == 0xD9 && (form < 0xD1 || form == 0xE0 || form == 0xE1 || form == 0xE4 || (form >= 0xE8 && form <= 0xEE) || form == 0xF5 || form == 0xF7 || form == 0xF8 || form == 0xFA || form == 0xFC)) ||
                               (op == 0xDA && (form < 0xE0 || form == 0xE9)) || (op == 0xDB && (form < 0xE0 || (form >= 0xE8 && form < 0xF8))) || (op == 0xDC && (form < 0xD0 || form >= 0xE0)) ||
                               (op == 0xDD && (form < 0xC8 || (form >= 0xD0 && form < 0xF0))) || (op == 0xDE && (form < 0xD0 || form == 0xD9 || form >= 0xE0)) || (op == 0xDF && (form == 0xE0 || (form >= 0xE8 && form < 0xF8)));
            if (!known || (op == 0xDD && form < 0xC8)) continue;   // (FFREE: Unicorn reads the register all the same)
            code.insert(code.end(), {op, form});
        }
        code.insert(code.end(), {0x9C, 0x8F, 0x05, 0x80, 0x00, 0x02, 0x00});                  // pushfd / pop [flags]: before FNSTSW
        absolute(0xDD, 7, kData + 0x84);                                                      // fnstsw word
        for (u32 k = 0; k < 2; ++k) absolute(0xDD, 3, kData + 0x100 + 8 * k);                 // fstp qword
        std::copy(code.begin(), code.end(), s.memory.begin() + kCode);
        const std::size_t count = 1 + 4 + 1 + 2 + 1 + 2;
        State a = own.run(s, 32, count), b = theirs.run(s, 32, count);
        testing::count_check();
        std::string how = a.error != b.error ? std::format(" error {} not {};", static_cast<int>(a.error), static_cast<int>(b.error)) : "";
        if (how.empty())
            for (u32 k = kData + 32; k < kData + 0x120; k += 2)
                if (k == kData + 0x80 && op >= 0xDB) {   // FCOMI clears OF, SF and AF; Unicorn leaves them
                    a.memory[k] &= 0x6F, b.memory[k] &= 0x6F, a.memory[k + 1] &= 0xF7, b.memory[k + 1] &= 0xF7;
                } else if (k == kData + 0x84) {   // Unicorn tells of a division by zero, but of no other exception nor of rounding up (x87_arithmetic_test.cpp has a processor's)
                    a.memory[k] &= 0x04, b.memory[k] &= 0x04, a.memory[k + 1] &= 0x7D, b.memory[k + 1] &= 0x7D;
                    if (form == 0xFA) a.memory[k + 1] &= 0xFB, b.memory[k + 1] &= 0xFB;   // (and sets C2 for the root of a negative number)
                }
        if (how.empty())
            for (u32 k = kData + 32; k < kData + 0x120; k += 2)
                if (u16 x = 0, y = 0; (std::memcpy(&x, a.memory.data() + k, 2), std::memcpy(&y, b.memory.data() + k, 2), x != y && !(k % 8 == 6 && (x & 0x7FF0) == 0x7FF0 && ((x ^ y) & 0x7FF7) == 0))) how += std::format(" [{:x}] {:04x} not {:04x};", k - kData, x, y);
        if (!how.empty())
            if (auto& w = wrong[form < 0xC0 ? std::format("{:02x}/{} memory", op, field) : std::format("{:02x} {:02x}", op, form)]; w.first++ == 0) w.second = how;
    }
    for (const auto& [key, w] : wrong) testing::record_failure(__FILE__, __LINE__, std::format("{} {} times, first {}", key, w.first, w.second));
}

}  // namespace

CB_TEST("emulate.own_x86.instructions_of_32_bit_code_run_as_unicorn_does", [] { compare(32, 5000); });
CB_TEST("emulate.own_x86.x87_instructions_run_as_unicorn_does", [] { compare_x87(3000); });
CB_TEST("emulate.own_x86.instructions_of_16_bit_code_run_as_unicorn_does", [] { compare(16, 5000); });

// (the decompiler's XML parser keeps its state in globals: machines opened at the same time on several threads corrupted each other's description)
CB_TEST("emulate.own_x86.machines_open_on_many_threads_at_once", [] {
    std::atomic<int> opened = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&, t] {
            const auto machine = t % 2 == 0 ? emulate::own_x86::open_machine(32) : emulate::own_x86::open_machine_64();
            if (machine->map(0x1000, 0x1000, nullptr) == UC_ERR_OK) ++opened;
        });
    for (std::thread& t : threads) t.join();
    CB_CHECK_EQ(opened.load(), 8);
});
