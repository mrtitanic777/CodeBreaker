// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/cpu/own_x86.cpp -- the 16-bit and 32-bit x86 machine of own_x86.hpp.
//
// What it does as Unicorn 2.1.4 (QEMU 5) does it, because the recorded runs hold it: a hook on a memory access is called before the memory is looked at; loading a segment register
// in protected mode reads its descriptor (two accesses of 4 bytes) and marks it accessed; a REP instruction is one step for each repetition and one more that finds the count zero;
// the flags the processor leaves undefined (MUL's SF ZF PF, OF of a shift by more than 1); an interrupt's hook sees the instruction pointer past the instruction; limits are not checked.
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "base/config.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/x87_remainder.hpp"
#include "decompile/engine/pcode_emulator.hh"
#include "emulate/cpu/own_x86.hpp"
#include "emulate/cpu/pcode_cpu_x86_cpuid.hpp"
#include "emulate/cpu/pcode_ops_x86.hpp"
#include "emulate/cpu/x87_arithmetic.hpp"
#include "emulate/cpu/x87_math.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/x86.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace cb::emulate::own_x86 {

namespace sl = cb::decompile::sleigh;

namespace {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using RegRef = sl::Emulator::RegRef;

constexpr u64 kPage = 0x1000;

enum Gpr { kAx, kCx, kDx, kBx, kSp, kBp, kSi, kDi };
enum Seg { kEs, kCs, kSs, kDs, kFs, kGs };
enum Flag { kCf, kPf, kAf, kZf, kSf, kTf, kIf, kDf, kOf, kIopl, kNt, kRf, kVm, kAc, kVif, kVip, kId, kFlags };
constexpr const char* kFlagName[kFlags] = {"CF", "PF", "AF", "ZF", "SF", "TF", "IF", "DF", "OF", "IOPL", "NT", "RF", "VM", "AC", "VIF", "VIP", "ID"};
constexpr unsigned kFlagBit[kFlags] = {0, 2, 4, 6, 7, 8, 9, 10, 11, 12, 14, 16, 17, 18, 19, 20, 21};

// The exceptions of the processor the machine raises.
enum Vector { kDivide = 0, kBound = 5, kInvalid = 6, kNotPresent = 11, kStackFault = 12, kProtection = 13 };

std::filesystem::path languages() {
    if (const auto env = cb::env::path("CB_LANGUAGES_DIR")) return *env;
    return config::current().checkout_root() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
}

// The processor's description, read once and lent to one machine at a time.
struct Description {
    Description() : emu(languages() / "x86.sla", {{"addrsize", 1}, {"opsize", 1}, {"protectedMode", 1}}) {
        static constexpr const char* kGpr[8] = {"EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI"};
        for (int i = 0; i < 8; ++i) gpr[i] = emu.regRef(kGpr[i]);
        for (int i = 0; i < kFlags; ++i) flag[i] = emu.regRef(kFlagName[i]);
        status = emu.regRef("FPUStatusWord");
        control = emu.regRef("FPUControlWord");
        tags = emu.regRef("FPUTagWord");
        for (unsigned i = 0; i < 8; ++i) stack[i] = emu.regRef("ST" + std::to_string(i)).offset;
        for (unsigned i = 0; i < 4; ++i) condition[i] = emu.regRef("C" + std::to_string(i));
        mxcsr = emu.regRef("MXCSR");
        context = pcode_ops_x86::make_context(emu);
        binding = pcode_ops_x86::bind(emu, context);
    }
    sl::Emulator emu;
    RegRef gpr[8], flag[kFlags], status, control, mxcsr, tags, condition[4];
    u64 stack[8] = {};   // where ST0 to ST7 are
    pcode_ops_x86::Context context;
    pcode_ops::Binding binding;
};

std::vector<std::unique_ptr<Description>>& idle_descriptions() {
    thread_local std::vector<std::unique_ptr<Description>> idle;
    return idle;
}

// Thrown through the hand-written instructions: the instruction cannot be finished.
struct Raise {
    int vector;   // an exception of the processor, or
    uc_err error = UC_ERR_OK;   // an access outside the memory (vector < 0)
};

struct Segment {
    u16 selector = 0;
    u32 base = 0;
    bool big = false;   // the descriptor's D or B bit: 32-bit code, a 32-bit stack pointer
};
struct Table {
    u32 base = 0, limit = 0;
    u16 selector = 0;
    u32 flags = 0;
};

class Machine final : public Engine {
public:
    explicit Machine(int bits) : sixteen_(bits == 16), protected_(bits == 32) {
        auto& idle = idle_descriptions();
        if (idle.empty()) {
            d_ = std::make_unique<Description>();
        } else {
            d_ = std::move(idle.back());
            idle.pop_back();
        }
        emu_ = &d_->emu;
        emu_->clearMemory();
        emu_->flushDecoded();
        const std::vector<u8> zeros(kRegisterBytes, 0);
        emu_->write(0, zeros.data(), zeros.size(), "register");
        control_ |= protected_ ? 1u : 0u;
        for (Segment& s : seg_) s.big = protected_;
        emu_->setReg(d_->control, 0x37F);
        emu_->setReg(d_->mxcsr, 0x1F80);
        set_code_size(protected_);
        emu_->onRead([this](std::string_view space, u64 address, unsigned size, u64& value) {
            if (space != "ram") return false;
            value = fault_ ? 0 : described_read(static_cast<u32>(address), size);
            return true;
        });
        emu_->onWrite([this](std::string_view space, u64 address, unsigned size, u64 value) {
            if (space != "ram") return false;
            if (!fault_) described_write(static_cast<u32>(address), size, value);
            return true;
        });
        emu_->onUserOp([this](sl::Emulator&, const std::string& name, const std::vector<u64>&, u64&) { return harmless(name); });
    }
    ~Machine() override {
        emu_->onRead({});
        emu_->onWrite({});
        emu_->onUserOp({});
        emu_->clearMemory();
        idle_descriptions().push_back(std::move(d_));
    }

    // ---- memory
    uc_err map(u64 address, u64 size, void* host) override {
        if (size == 0 || address % kPage != 0 || size % kPage != 0) return UC_ERR_ARG;
        for (const Region& r : regions_)
            if (address < r.end && r.begin < address + size) return UC_ERR_MAP;
        regions_.push_back({address, address + size, static_cast<u8*>(host)});
        hosted_ = hosted_ || host != nullptr;
        last_region_ = 0;
        return UC_ERR_OK;
    }
    uc_err unmap(u64 address, u64 size) override {
        if (size == 0) return UC_ERR_OK;
        if (address % kPage != 0 || size % kPage != 0) return UC_ERR_ARG;
        if (!mapped(address, size)) return UC_ERR_NOMEM;
        std::vector<Region> kept;
        for (const Region& r : regions_) {
            if (r.begin < address) kept.push_back({r.begin, std::min(r.end, address), r.host});
            if (r.end > address + size) kept.push_back({std::max(r.begin, address + size), r.end, r.host == nullptr ? nullptr : r.host + (std::max(r.begin, address + size) - r.begin)});
        }
        regions_ = std::move(kept);
        last_region_ = 0;
        const std::vector<u8> zeros(kPage, 0);
        for (u64 at = 0; at < size; at += kPage) emu_->writeHeld(address + at, zeros.data(), kPage);
        forget_code();
        return UC_ERR_OK;
    }
    uc_err read(u64 address, void* out, std::size_t size) override {
        if (!mapped(address, size)) return UC_ERR_READ_UNMAPPED;
        fetch(address, static_cast<u8*>(out), size);
        return UC_ERR_OK;
    }
    uc_err write(u64 address, const void* data, std::size_t size) override {
        if (!mapped(address, size)) return UC_ERR_WRITE_UNMAPPED;
        if (size == 0) return UC_ERR_OK;
        place(address, static_cast<const u8*>(data), size);
        changed(address, size);
        return UC_ERR_OK;
    }

    // ---- registers
    uc_err reg_read(int id, void* out) override;
    uc_err reg_write(int id, const void* value) override;
    struct State final : Saved {
        std::vector<u8> registers;
        std::array<Segment, 6> segments;
        std::array<Table, 4> tables;
        u32 eip = 0, top = 0, used = 0, control = 0;
        unsigned level = 0;
        bool in_protected_mode = false;
    };
    std::unique_ptr<Saved> save() override {
        auto s = std::make_unique<State>();
        s->registers.resize(kRegisterBytes);
        emu_->read(0, s->registers.data(), kRegisterBytes, "register");
        std::copy(std::begin(seg_), std::end(seg_), s->segments.begin());
        s->tables = {gdt_, ldt_, idt_, task_};
        s->eip = eip_, s->top = top_, s->used = used_, s->control = control_, s->level = level_, s->in_protected_mode = protected_;
        return s;
    }
    void restore(const Saved& saved) override {
        const State& s = static_cast<const State&>(saved);
        emu_->write(0, s.registers.data(), kRegisterBytes, "register");
        std::copy(s.segments.begin(), s.segments.end(), std::begin(seg_));
        gdt_ = s.tables[0], ldt_ = s.tables[1], idt_ = s.tables[2], task_ = s.tables[3];
        top_ = s.top, used_ = s.used, control_ = s.control, level_ = s.level, protected_ = s.in_protected_mode;
        set_eip(s.eip);
        set_code_size(seg_[kCs].big);
    }

    // ---- hooks
    uc_err hook_add(uc_hook* handle, int types, void* callback, void* user, u64 begin, u64 end, int insn) override {
        auto h = std::make_shared<Hook>(Hook{++last_hook_, types, callback, user, begin, end, insn});
        *handle = h->handle;
        hooks_.push_back(h);
        sort_hooks();
        return UC_ERR_OK;
    }
    uc_err hook_del(uc_hook handle) override {
        const auto it = std::find_if(hooks_.begin(), hooks_.end(), [&](const auto& h) { return h->handle == handle; });
        if (it == hooks_.end()) return UC_ERR_ARG;
        (*it)->types = 0;   // (it may be running: its place in the lists goes when they are made again)
        hooks_.erase(it);
        sort_hooks();
        return UC_ERR_OK;
    }
    void forget_code() override {
        blocks_.clear();
        code_pages_.clear();
        last_code_page_ = ~u64{0};
    }

    // ---- running
    void stop() override { stop_ = true; }
    uc_err start(u64 begin, u64 until, u64 timeout_us, std::size_t count) override {
        eip_ = sixteen_ ? static_cast<u32>(begin - (u64{seg_[kCs].selector} << 4)) & 0xFFFF : static_cast<u32>(begin);
        stop_ = false;
        far_ = false;
        bool block = true;
        std::size_t executed = 0;
        const auto began = std::chrono::steady_clock::now();
        while (!stop_) {
            const u32 pc = seg_[kCs].base + eip_;
            if (count != 0 && executed >= count) break;
            if (pc == until && (!far_ || mapped(pc, 1))) break;   // (a far transfer: Unicorn looks at the page it goes to before it sees that this is the end)
            if (timeout_us != 0 && (executed & 0x3FF) == 0x3FF && std::chrono::steady_clock::now() - began > std::chrono::microseconds(timeout_us)) break;
            moved_ = false;
            if (!mapped(pc, 1)) {
                if (const uc_err e = unmapped(UC_HOOK_MEM_FETCH_UNMAPPED, UC_MEM_FETCH_UNMAPPED, UC_ERR_FETCH_UNMAPPED, pc, 1, 0); e != UC_ERR_OK) return e;
                if (stop_) break;
                if (moved_ || pc == until) continue;
            }
            if (block && !on_block_.empty()) {
                const auto hooks = on_block_;
                const u32 size = block_size(pc, until);
                for (const auto& h : hooks)
                    if (h->covers(pc)) reinterpret_cast<uc_cb_hookcode_t>(h->callback)(self(), pc, size, h->user);
                if (stop_) break;
                if (moved_) continue;
            }
            block = false;
            if (!on_code_.empty()) {
                const auto hooks = on_code_;
                const u32 size = length(pc);
                for (const auto& h : hooks)
                    if (h->covers(pc)) reinterpret_cast<uc_cb_hookcode_t>(h->callback)(self(), pc, size, h->user);
                if (stop_) break;
                if (moved_) {
                    block = true;
                    continue;
                }
            }
            block_ends_ = false;
            halted_ = false;
            far_ = false;
            if (const uc_err e = step(pc); e != UC_ERR_OK) return e;
            ++executed;
            block = block_ends_;
            if (halted_) break;
        }
        return UC_ERR_OK;
    }

private:
    static constexpr std::size_t kRegisterBytes = 0x2000;
    struct Region {
        u64 begin, end;
        u8* host;   // the caller's own memory; none: the emulator's
    };
    struct Hook {
        uc_hook handle;
        int types;
        void* callback;
        void* user;
        u64 begin, end;
        int insn;
        bool covers(u64 address) const { return types != 0 && (begin > end || (begin <= address && address <= end)); }
    };
    using Hooks = std::vector<std::shared_ptr<Hook>>;

    uc_engine* self() { return reinterpret_cast<uc_engine*>(static_cast<Engine*>(this)); }
    void sort_hooks() {
        const auto with = [&](int types) {
            Hooks out;
            for (const auto& h : hooks_)
                if ((h->types & types) != 0) out.push_back(h);
            return out;
        };
        on_code_ = with(UC_HOOK_CODE);
        on_block_ = with(UC_HOOK_BLOCK);
        on_read_ = with(UC_HOOK_MEM_READ);
        on_write_ = with(UC_HOOK_MEM_WRITE);
        on_interrupt_ = with(UC_HOOK_INTR);
        on_instruction_ = with(UC_HOOK_INSN);
        on_unmapped_ = with(UC_HOOK_MEM_READ_UNMAPPED | UC_HOOK_MEM_WRITE_UNMAPPED | UC_HOOK_MEM_FETCH_UNMAPPED);
    }

    // ---- memory, as the program sees it
    bool mapped(u64 address, u64 size) {
        if (last_region_ < regions_.size() && address >= regions_[last_region_].begin && address + size <= regions_[last_region_].end) return true;
        const u64 end = address + size;
        while (address < end) {
            const auto r = std::find_if(regions_.begin(), regions_.end(), [&](const Region& x) { return address >= x.begin && address < x.end; });
            if (r == regions_.end()) return false;
            last_region_ = static_cast<std::size_t>(r - regions_.begin());
            address = r->end;
        }
        return true;
    }
    // The bytes at a mapped address, wherever they are kept.
    template <class Work>
    void each_part(u64 address, std::size_t size, const Work& work) {   // work(region, address, offset in the buffer, size)
        for (std::size_t done = 0; done < size;) {
            const auto r = std::find_if(regions_.begin(), regions_.end(), [&](const Region& x) { return address + done >= x.begin && address + done < x.end; });
            const std::size_t part = r == regions_.end() ? size - done : static_cast<std::size_t>(std::min<u64>(size - done, r->end - address - done));
            work(r == regions_.end() || r->host == nullptr ? nullptr : r->host + (address + done - r->begin), address + done, done, part);
            done += part;
        }
    }
    void fetch(u64 address, u8* out, std::size_t size) {
        if (!hosted_) return emu_->read(address, out, size);
        each_part(address, size, [&](const u8* host, u64 at, std::size_t done, std::size_t part) { host != nullptr ? static_cast<void>(std::memcpy(out + done, host, part)) : emu_->read(at, out + done, part); });
    }
    void place(u64 address, const u8* data, std::size_t size) {
        if (!hosted_) return emu_->write(address, data, size);
        each_part(address, size, [&](u8* host, u64 at, std::size_t done, std::size_t part) { host != nullptr ? static_cast<void>(std::memcpy(host, data + done, part)) : emu_->write(at, data + done, part); });
    }
    u64 fetch_value(u64 address, unsigned size) {
        if (!hosted_) return emu_->readValue(address, size);
        u64 v = 0;
        fetch(address, reinterpret_cast<u8*>(&v), size);
        return v;
    }
    void place_value(u64 address, unsigned size, u64 value) {
        if (!hosted_) return emu_->writeValue(address, size, value);
        place(address, reinterpret_cast<const u8*>(&value), size);
    }
    // The emulator decodes from its own memory: the code there is brought up to the caller's.
    void show_code(u64 pc) {
        if (!hosted_) return;
        std::array<u8, 16> now{}, shown{};
        fetch(pc, now.data(), now.size());
        emu_->read(pc, shown.data(), shown.size());
        if (now != shown) emu_->write(pc, now.data(), now.size());
    }
    uc_err unmapped(int hook, uc_mem_type type, uc_err error, u64 address, unsigned size, u64 value) {
        const auto hooks = on_unmapped_;
        for (const auto& h : hooks)
            if ((h->types & hook) != 0 && h->covers(address) && reinterpret_cast<uc_cb_eventmem_t>(h->callback)(self(), type, address, static_cast<int>(size), static_cast<std::int64_t>(value), h->user))
                return mapped(address, size) ? UC_ERR_OK : UC_ERR_MAP;
        return error;
    }
    // A read or write by the program: the hooks, then the memory. False: outside it (error_ says).
    bool program_read(u32 at, unsigned size, u64& value) {
        if (!on_read_.empty()) {
            const auto hooks = on_read_;
            for (const auto& h : hooks)
                if (h->covers(at)) reinterpret_cast<uc_cb_hookmem_t>(h->callback)(self(), UC_MEM_READ, at, static_cast<int>(size), 0, h->user);
        }
        if (!mapped(at, size) && (error_ = unmapped(UC_HOOK_MEM_READ_UNMAPPED, UC_MEM_READ_UNMAPPED, UC_ERR_READ_UNMAPPED, at, size, 0)) != UC_ERR_OK) return false;
        value = fetch_value(at, size);
        return true;
    }
    bool program_write(u32 at, unsigned size, u64 value) {
        if (size < 8) value &= (u64{1} << (8 * size)) - 1;
        if (!on_write_.empty()) {
            const auto hooks = on_write_;
            for (const auto& h : hooks)
                if (h->covers(at)) reinterpret_cast<uc_cb_hookmem_t>(h->callback)(self(), UC_MEM_WRITE, at, static_cast<int>(size), static_cast<std::int64_t>(value), h->user);
        }
        if (!mapped(at, size) && (error_ = unmapped(UC_HOOK_MEM_WRITE_UNMAPPED, UC_MEM_WRITE_UNMAPPED, UC_ERR_WRITE_UNMAPPED, at, size, value)) != UC_ERR_OK) return false;
        if (journal_size_ < journal_.size()) journal_[journal_size_++] = {at, size, fetch_value(at, size)};
        place_value(at, size, value);
        changed(at, size);
        return true;
    }
    void changed(u64 address, u64 size) {   // (a block's size is remembered: not past a change of its code)
        if (code_pages_.empty()) return;
        for (u64 page = address / kPage; page <= (address + size - 1) / kPage; ++page)
            if (code_pages_.contains(page)) return forget_code();
    }
    u32 get(int segment, u32 offset, unsigned size) {
        u64 value = 0;
        if (!program_read(seg_[segment].base + offset, size, value)) throw Raise{-1, error_};
        return static_cast<u32>(value);
    }
    void put(int segment, u32 offset, unsigned size, u32 value) {
        if (!program_write(seg_[segment].base + offset, size, value)) throw Raise{-1, error_};
    }
    // The description gives offsets in the segment of the instruction's one memory operand. It reads an operand as often as its formulas name it; the processor once.
    u64 described_read(u32 offset, unsigned size) {
        const u32 at = seg_[operand_segment_].base + offset;
        for (unsigned i = 0; i < reads_; ++i)
            if (read_[i].address == at && read_[i].size == size) return fetch_value(at, size);
        if (reads_ < read_.size()) read_[reads_++] = {at, size, 0};
        u64 value = 0;
        fault_ = !program_read(at, size, value);
        return value;
    }
    void described_write(u32 offset, unsigned size, u64 value) {
        fault_ = !program_write(seg_[operand_segment_].base + offset, size, value);
    }

    // ---- registers
    u32 r32(unsigned i) const { return static_cast<u32>(emu_->reg(d_->gpr[i])); }
    void w32(unsigned i, u32 v) { emu_->setReg(d_->gpr[i], v); }
    u32 reg(unsigned i, unsigned size) const {
        if (size == 4) return r32(i);
        if (size == 2) return r32(i) & 0xFFFF;
        return i < 4 ? r32(i) & 0xFF : (r32(i - 4) >> 8) & 0xFF;
    }
    void set_reg(unsigned i, unsigned size, u32 v) {
        if (size == 4) return w32(i, v);
        if (size == 2) return w32(i, (r32(i) & 0xFFFF0000u) | (v & 0xFFFF));
        if (i < 4) return w32(i, (r32(i) & 0xFFFFFF00u) | (v & 0xFF));
        w32(i - 4, (r32(i - 4) & 0xFFFF00FFu) | ((v & 0xFF) << 8));
    }
    bool flag(Flag f) const { return emu_->reg(d_->flag[f]) != 0; }
    void set_flag(Flag f, bool on) { emu_->setReg(d_->flag[f], on ? 1 : 0); }
    u32 flags() const {
        u32 v = 2;
        for (int i = 0; i < kFlags; ++i) v |= static_cast<u32>(emu_->reg(d_->flag[i])) << kFlagBit[i];
        return v;
    }
    void set_flags(u32 v, u32 mask = ~u32{0}) {
        for (int i = 0; i < kFlags; ++i)
            if ((mask >> kFlagBit[i]) & 1) emu_->setReg(d_->flag[i], (v >> kFlagBit[i]) & (i == kIopl ? 3u : 1u));
    }
    void set_result(u32 v, unsigned size) {   // SF, ZF and PF of a result
        v = cut(v, size);
        set_flag(kZf, v == 0);
        set_flag(kSf, (v >> (8 * size - 1)) != 0);
        set_flag(kPf, (std::popcount(v & 0xFF) & 1) == 0);
    }
    static u32 cut(u64 v, unsigned size) { return static_cast<u32>(size == 4 ? v & 0xFFFFFFFFu : v & ((u64{1} << (8 * size)) - 1)); }
    static std::int64_t extend(u32 v, unsigned size) { return size == 1 ? static_cast<std::int8_t>(v) : size == 2 ? static_cast<std::int16_t>(v) : static_cast<std::int32_t>(v); }
    void set_eip(u32 v) {
        eip_ = v;
        moved_ = true;
    }
    void set_code_size(bool big) {
        if (code_big_ == static_cast<int>(big)) return;
        code_big_ = big;
        emu_->setContext("addrsize", big ? 1 : 0);
        emu_->setContext("opsize", big ? 1 : 0);
        forget_code();
    }

    // ---- segments
    struct Descriptor {
        u32 low = 0, high = 0;
        u32 address = 0;
        u32 base() const { return (low >> 16) | ((high & 0xFF) << 16) | (high & 0xFF000000u); }
        u32 limit() const {
            const u32 l = (low & 0xFFFF) | (high & 0xF0000);
            return (high & 0x800000) != 0 ? (l << 12) | 0xFFF : l;
        }
        bool big() const { return (high & 0x400000) != 0; }
        unsigned level() const { return (high >> 13) & 3; }
        bool memory() const { return (high & 0x1000) != 0; }
        bool code() const { return memory() && (high & 0x800) != 0; }
        bool conforming() const { return (high & 0x400) != 0; }
        bool open() const { return (high & 0x200) != 0; }   // code: readable; data: writable
        bool present() const { return (high & 0x8000) != 0; }
    };
    unsigned level() const { return level_; }
    // The descriptor of `selector`; false: it is outside its table. `program`: the program loads it, not a caller writing the register (which looks at the
    // second half first, too). The hooks see the reads either way.
    bool descriptor(u16 selector, Descriptor& out, bool program) {
        const Table& t = (selector & 4) != 0 ? ldt_ : gdt_;
        const u32 index = selector & 0xFFF8u;
        if (index + 7 > t.limit) return false;
        out.address = t.base + index;
        u64 low = 0, high = 0;
        if (!program && !program_read(out.address + 4, 4, high)) throw Raise{-1, error_};
        if (!program_read(out.address, 4, low) || !program_read(out.address + 4, 4, high)) throw Raise{-1, error_};
        out.low = static_cast<u32>(low);
        out.high = static_cast<u32>(high);
        return true;
    }
    void mark_accessed(const Descriptor& d) {
        if ((d.high & 0x100) == 0 && !program_write(d.address + 4, 4, d.high | 0x100)) throw Raise{-1, error_};
    }
    void load_segment(int which, u16 selector, bool program = true) {
        Segment& s = seg_[which];
        if (!protected_) {
            s.selector = selector;   // (what else the register held in protected mode stays)
            s.base = static_cast<u32>(selector) << 4;
            far_ = far_ || (which == kCs && program);
            return;
        }
        if ((selector & 0xFFFC) == 0) {
            if (which == kSs || (which == kCs && program)) throw Raise{kProtection};
            s = {selector, 0, false};
            if (which == kCs) set_code_size(false);
            return;
        }
        Descriptor d;
        if (!descriptor(selector, d, program) || !d.memory()) throw Raise{kProtection};
        const unsigned asked = selector & 3;
        if (which == kSs) {
            if (d.code() || !d.open() || asked != level() || d.level() != level()) throw Raise{kProtection};
        } else if (which != kCs) {
            if (d.code() && !d.open()) throw Raise{kProtection};
            if (!(d.code() && d.conforming()) && std::max(level(), asked) > d.level()) throw Raise{kProtection};
        } else if (program && !d.code()) {
            throw Raise{kProtection};
        }
        if (!d.present()) throw Raise{which == kSs ? kStackFault : kNotPresent};
        if (which != kCs || !program) mark_accessed(d);   // (a far transfer does not mark its segment)
        s = {selector, d.base(), d.big()};
        if (which == kSs) level_ = d.level();
        if (which == kCs) {
            far_ = program;
            set_code_size(s.big);
        }
    }

    // ---- the stack
    u32 stack_mask() const { return seg_[kSs].big ? 0xFFFFFFFFu : 0xFFFFu; }
    void set_sp(u32 v) { seg_[kSs].big ? w32(kSp, v) : set_reg(kSp, 2, v); }
    void push(u32 v, unsigned size) {
        const u32 sp = (r32(kSp) - size) & stack_mask();
        put(kSs, sp, size, v);
        set_sp(sp);
    }
    u32 peek(u32 above, unsigned size) { return get(kSs, (r32(kSp) + above) & stack_mask(), size); }
    void drop(u32 bytes) { set_sp((r32(kSp) + bytes) & stack_mask()); }
    u32 pop(unsigned size) {
        const u32 v = peek(0, size);
        drop(size);
        return v;
    }

    // ---- reading an instruction
    struct Operand {
        bool memory = false;
        unsigned reg = 0;
        int segment = kDs;
        u32 offset = 0;
    };
    u8 next8() { return code_[at_++]; }
    u32 next(unsigned size) {
        u32 v = 0;
        for (unsigned i = 0; i < size; ++i) v |= static_cast<u32>(next8()) << (8 * i);
        return v;
    }
    // The ModRM operand: `field_` gets the byte's reg field. Reads the SIB byte and the displacement.
    Operand operand() {
        const u8 m = next8();
        const unsigned mod = m >> 6, rm = m & 7;
        field_ = (m >> 3) & 7;
        Operand o;
        if (mod == 3) {
            o.reg = rm;
            return o;
        }
        o.memory = true;
        if (address_ == 4) {
            unsigned base = rm;
            u32 at = 0;
            if (rm == 4) {
                const u8 sib = next8();
                base = sib & 7;
                if (((sib >> 3) & 7) != 4) at += r32((sib >> 3) & 7) << (sib >> 6);
            }
            if (base == 5 && mod == 0) {
                at += next(4);
            } else {
                at += r32(base) + (base == kSp ? popped_ : 0);
                if (base == kSp || base == kBp) o.segment = kSs;
            }
            if (mod == 1) at += static_cast<u32>(extend(next(1), 1));
            if (mod == 2) at += next(4);
            o.offset = at;
        } else {
            static constexpr int kBase[8] = {kBx, kBx, kBp, kBp, kSi, kDi, kBp, kBx}, kIndex[8] = {kSi, kDi, kSi, kDi, -1, -1, -1, -1};
            u32 at = 0;
            if (rm == 6 && mod == 0) {
                at = next(2);
            } else {
                at = r32(static_cast<unsigned>(kBase[rm])) + (kIndex[rm] >= 0 ? r32(static_cast<unsigned>(kIndex[rm])) : 0);
                if (kBase[rm] == kBp) o.segment = kSs;
            }
            if (mod == 1) at += static_cast<u32>(extend(next(1), 1));
            if (mod == 2) at += next(2);
            o.offset = at & 0xFFFF;
        }
        if (override_ >= 0) o.segment = override_;
        return o;
    }
    u32 load(const Operand& o, unsigned size) { return o.memory ? get(o.segment, o.offset, size) : reg(o.reg, size); }
    void store(const Operand& o, unsigned size, u32 v) { o.memory ? put(o.segment, o.offset, size, v) : set_reg(o.reg, size, v); }

    // ---- arithmetic: ADD OR ADC SBB AND SUB XOR CMP, by the number the opcodes have for them
    u32 arithmetic(unsigned op, u32 a, u32 b, unsigned size) {
        const unsigned top = 8 * size - 1;
        const u32 carry = (op == 2 || op == 3) && flag(kCf) ? 1 : 0;
        u64 r = 0;
        if (op == 1 || op == 4 || op == 6) {
            r = op == 1 ? a | b : op == 4 ? a & b : a ^ b;
            set_flag(kCf, false);
            set_flag(kOf, false);
            set_flag(kAf, false);
        } else if (op == 0 || op == 2) {
            r = u64{a} + b + carry;
            set_flag(kCf, (r >> (top + 1)) != 0);
            set_flag(kOf, (((a ^ r) & (b ^ r)) >> top & 1) != 0);
            set_flag(kAf, ((a ^ b ^ r) & 0x10) != 0);
        } else {
            r = u64{a} - b - carry;
            set_flag(kCf, u64{a} < u64{b} + carry);
            set_flag(kOf, (((a ^ b) & (a ^ r)) >> top & 1) != 0);
            set_flag(kAf, ((a ^ b ^ r) & 0x10) != 0);
        }
        set_result(static_cast<u32>(r), size);
        return cut(r, size);
    }
    u32 increment(u32 a, unsigned size, bool down) {   // (INC and DEC keep CF)
        const bool carry = flag(kCf);
        const u32 r = arithmetic(down ? 5 : 0, a, 1, size);
        set_flag(kCf, carry);
        return r;
    }
    // ROL ROR RCL RCR SHL SHR SAL SAR
    u32 shift(unsigned op, u32 a, unsigned count, unsigned size) {
        const unsigned bits = 8 * size, top = bits - 1;
        count &= 31;
        if (op == 2 || op == 3) {
            const unsigned n = size == 4 ? count : count % (bits + 1);
            if (n == 0) return a;
            u64 wide = u64{a} | (u64{flag(kCf)} << bits);   // bits + 1 of them turn
            const u64 mask = (u64{1} << (bits + 1)) - 1;
            wide = op == 2 ? ((wide << n) | (wide >> (bits + 1 - n))) & mask : ((wide >> n) | (wide << (bits + 1 - n))) & mask;
            const u32 r = cut(wide, size);
            set_flag(kCf, ((wide >> bits) & 1) != 0);
            set_flag(kOf, ((a ^ r) >> top & 1) != 0);
            return r;
        }
        if (count == 0) return a;
        if (op < 2) {
            const unsigned n = count % bits;
            const u32 r = n == 0 ? a : op == 0 ? cut((u64{a} << n) | (a >> (bits - n)), size) : cut((u64{a} >> n) | (u64{a} << (bits - n)), size);
            const bool high = ((r >> top) & 1) != 0;
            set_flag(kCf, op == 0 ? (r & 1) != 0 : high);
            set_flag(kOf, op == 0 ? high != ((r & 1) != 0) : high != (((r >> (top - 1)) & 1) != 0));
            return r;
        }
        u64 before = 0;   // the value one place short of done: its last bit is the carry
        u32 r = 0;
        if (op == 7) {
            const std::int64_t wide = extend(a, size);
            before = static_cast<u64>(wide >> (count - 1));
            r = cut(static_cast<u64>(wide >> count), size);
        } else if (op == 5) {
            before = u64{a} >> (count - 1);
            r = cut(u64{a} >> count, size);
        } else {
            before = u64{a} << (count - 1);
            r = cut(u64{a} << count, size);
        }
        set_flag(kCf, op == 5 || op == 7 ? (before & 1) != 0 : ((before >> top) & 1) != 0);
        set_flag(kOf, ((before ^ r) >> top & 1) != 0);
        set_flag(kAf, false);
        set_result(r, size);
        return r;
    }
    void multiply(u32 b, unsigned size, bool is_signed) {
        const u32 a = reg(kAx, size);
        const u64 r = is_signed ? static_cast<u64>(extend(a, size) * extend(b, size)) : u64{a} * b;
        const u32 low = cut(r, size), high = cut(r >> (8 * size), size);
        if (size == 1) {
            set_reg(kAx, 2, static_cast<u32>(r));
        } else {
            set_reg(kAx, size, low);
            set_reg(kDx, size, high);
        }
        const bool over = is_signed ? high != cut(static_cast<u64>(extend(low, size) >> 32 >> 31), size) : high != 0;
        set_flag(kCf, over);
        set_flag(kOf, over);
        set_flag(kAf, false);
        set_result(low, size);
    }
    void divide(u32 b, unsigned size, bool is_signed) {
        if (b == 0) throw Raise{kDivide};
        const u64 a = size == 1 ? reg(kAx, 2) : (u64{reg(kDx, size)} << (8 * size)) | reg(kAx, size);
        u32 quotient = 0, rest = 0;
        if (is_signed) {
            const std::int64_t wide = size == 4 ? static_cast<std::int64_t>(a) : size == 2 ? static_cast<std::int32_t>(a) : static_cast<std::int16_t>(a), by = extend(b, size);
            if (wide == INT64_MIN && by == -1) throw Raise{kDivide};
            const std::int64_t q = wide / by;
            if (q != extend(cut(static_cast<u64>(q), size), size)) throw Raise{kDivide};
            quotient = cut(static_cast<u64>(q), size);
            rest = cut(static_cast<u64>(wide % by), size);
        } else {
            if (a / b != cut(a / b, size)) throw Raise{kDivide};
            quotient = cut(a / b, size);
            rest = cut(a % b, size);
        }
        if (size == 1) {
            set_reg(kAx, 2, quotient | (rest << 8));
        } else {
            set_reg(kAx, size, quotient);
            set_reg(kDx, size, rest);
        }
    }
    void decimal(u8 op) {   // DAA DAS AAA AAS
        u32 al = reg(kAx, 1);
        const u32 ah = reg(kAx + 4, 1);
        const bool carry = flag(kCf), half = flag(kAf) || (al & 0xF) > 9;
        set_flag(kAf, half);
        if (op == 0x27 || op == 0x2F) {
            const int sign = op == 0x27 ? 1 : -1;
            const u32 was = al;
            bool out = false;
            if (half) {
                out = op == 0x2F && (al < 6 || carry);
                al = (al + static_cast<u32>(6 * sign)) & 0xFF;
            }
            if (was > 0x99 || carry) {
                al = (al + static_cast<u32>(0x60 * sign)) & 0xFF;
                out = true;
            }
            set_reg(kAx, 1, al);
            set_flag(kCf, out);
            set_flag(kOf, false);
            set_result(al, 1);
            return;
        }
        if (half) {
            const u32 over = op == 0x37 ? (al > 0xF9 ? 1 : 0) : (al < 6 ? 1 : 0);
            set_reg(kAx, 2, op == 0x37 ? (((ah + 1 + over) & 0xFF) << 8) | ((al + 6) & 0xF) : (((ah - 1 - over) & 0xFF) << 8) | ((al - 6) & 0xF));
        } else {
            set_reg(kAx, 1, al & 0xF);
        }
        set_flag(kCf, half);
    }

    // ---- one instruction
    // Whether what comes after the instruction at `p` is a new block to Unicorn's translator.
    static bool ends_block(std::span<const u8> p, bool in_protected_mode) {
        std::size_t i = 0;
        bool repeated = false;
        for (; i < 10; ++i) {
            const u8 b = p[i];
            if (b == 0xF2 || b == 0xF3) repeated = true;
            else if (b != 0x66 && b != 0x67 && b != 0xF0 && b != 0x26 && b != 0x2E && b != 0x36 && b != 0x3E && b != 0x64 && b != 0x65) break;
        }
        const u8 op = p[i], next = p[i + 1];
        if ((op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3) || (op >= 0xE8 && op <= 0xEB) || op == 0xC2 || op == 0xC3 || (op >= 0xCA && op <= 0xCF) || op == 0x9A || op == 0xF4 || op == 0xF1 ||
            op == 0x9D || op == 0xFB || op == 0x17)
            return true;
        if (repeated && ((op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF) || (op >= 0x6C && op <= 0x6F))) return true;
        if (op == 0xFF) return ((next >> 3) & 7) >= 2 && ((next >> 3) & 7) <= 5;
        if (op == 0x0F) return (next >= 0x80 && next <= 0x8F) || next == 0x0B || next == 0x05 || next == 0x34;
        if (in_protected_mode && (op == 0x8E || op == 0x07 || op == 0x1F || op == 0xC4 || op == 0xC5)) return true;
        return op == 0x8E && ((next >> 3) & 7) == kSs;
    }
    // (A LOCK prefix where the processor refuses one: Unicorn runs most of them, so they have a length.)
    u32 length(u32 pc) {
        show_code(pc);
        const auto n = static_cast<u32>(emu_->length(pc));
        if (n != 0 || emu_->readValue(pc, 1) != 0xF0) return n;
        const auto rest = static_cast<u32>(emu_->length(pc + 1));
        return rest == 0 ? 0 : rest + 1;
    }
    u32 block_size(u32 pc, u64 until) {
        const u64 key = (until << 32) ^ pc;
        if (const auto it = blocks_.find(key); it != blocks_.end()) return it->second;
        u32 at = pc;
        while (at - pc < kPage - 32) {
            const u32 n = length(at);
            if (n == 0 || !mapped(at, n)) break;
            code_pages_.insert(at / kPage);
            code_pages_.insert((at + n - 1) / kPage);
            u8 bytes[16];
            fetch(at, bytes, sizeof bytes);
            at += n;
            if (at == until || ends_block(bytes, protected_)) break;
        }
        return blocks_[key] = at == pc ? 1 : at - pc;
    }

    struct Kept {
        u32 gpr[8];
        u32 flags;
        Segment seg[6];
    };
    uc_err step(u32 pc) {
        Kept kept;
        for (unsigned i = 0; i < 8; ++i) kept.gpr[i] = r32(i);
        kept.flags = flags();
        std::copy(std::begin(seg_), std::end(seg_), kept.seg);
        journal_size_ = 0;
        fault_ = false;
        moved_ = false;
        const u32 eip = eip_;
        Raise raised{-1};
        try {
            fetch(pc, code_.data(), code_.size());
            execute(pc);
            if (!moved_) eip_ = seg_[kCs].big ? eip + at_ : (eip + at_) & 0xFFFF;
            else block_ends_ = true;
            return UC_ERR_OK;
        } catch (const Raise& r) {
            raised = r;
        }
        for (std::size_t i = journal_size_; i-- > 0;) place_value(journal_[i].address, journal_[i].size, journal_[i].old);
        for (unsigned i = 0; i < 8; ++i) w32(i, kept.gpr[i]);
        set_flags(kept.flags);
        std::copy(std::begin(kept.seg), std::end(kept.seg), seg_);
        set_code_size(seg_[kCs].big);
        eip_ = eip;
        if (raised.vector < 0) return raised.error;
        if (raised.vector == kInvalid) return UC_ERR_INSN_INVALID;
        return interrupt(static_cast<u32>(raised.vector));
    }
    uc_err interrupt(u32 number) {
        block_ends_ = true;
        if (number == kInvalid) return UC_ERR_INSN_INVALID;   // (never asked about)
        if (on_interrupt_.empty()) return UC_ERR_EXCEPTION;
        const auto hooks = on_interrupt_;
        for (const auto& h : hooks)
            if (h->types != 0) reinterpret_cast<uc_cb_hookintr_t>(h->callback)(self(), number, h->user);
        return UC_ERR_OK;
    }
    void software_interrupt(u32 number) {
        eip_ += at_;
        moved_ = true;
        if (const uc_err e = interrupt(number); e != UC_ERR_OK) throw Raise{-1, e};
    }
    void jump(u32 to, unsigned size) { set_eip(size == 2 ? to & 0xFFFF : to); }
    void jump_by(std::int64_t by, unsigned size) { jump(static_cast<u32>(eip_ + at_ + static_cast<u32>(by)), size); }
    void far_jump(u16 selector, u32 offset) {
        load_segment(kCs, selector);
        if (protected_) seg_[kCs].selector = static_cast<u16>((selector & ~3u) | level_);
        set_eip(seg_[kCs].big ? offset : offset & 0xFFFF);
    }
    void far_call(u16 selector, u32 offset, unsigned size) {
        const u32 back = eip_ + at_;
        const Segment from = seg_[kCs];
        load_segment(kCs, selector);
        if (protected_) seg_[kCs].selector = static_cast<u16>((selector & ~3u) | level_);
        push(from.selector, size);
        push(back, size);
        set_eip(offset);
    }
    void far_return(unsigned size, u32 more, bool with_flags) {
        const u32 offset = peek(0, size), selector = peek(size, size) & 0xFFFF;
        const u32 loaded = with_flags ? peek(2 * size, size) : 0;
        load_segment(kCs, static_cast<u16>(selector));
        if (protected_) level_ = selector & 3;
        drop((with_flags ? 3 : 2) * size + more);
        if (with_flags) set_flags(loaded, size == 2 ? 0xFFFF : 0x257FD5);
        set_eip(offset);
    }
    bool condition(unsigned c) const {
        bool v = false;
        switch (c >> 1) {
            case 0: v = flag(kOf); break;
            case 1: v = flag(kCf); break;
            case 2: v = flag(kZf); break;
            case 3: v = flag(kCf) || flag(kZf); break;
            case 4: v = flag(kSf); break;
            case 5: v = flag(kPf); break;
            case 6: v = flag(kSf) != flag(kOf); break;
            default: v = flag(kZf) || flag(kSf) != flag(kOf); break;
        }
        return v != ((c & 1) != 0);
    }
    u32 port_in(u32 port, unsigned size) {
        const auto hooks = on_instruction_;
        u32 v = 0;
        for (const auto& h : hooks)
            if (h->types != 0 && h->insn == UC_X86_INS_IN) v = reinterpret_cast<uc_cb_insn_in_t>(h->callback)(self(), port, static_cast<int>(size), h->user);
        return v;
    }
    void port_out(u32 port, unsigned size, u32 value) {
        const auto hooks = on_instruction_;
        for (const auto& h : hooks)
            if (h->types != 0 && h->insn == UC_X86_INS_OUT) reinterpret_cast<uc_cb_insn_out_t>(h->callback)(self(), port, static_cast<int>(size), value, h->user);
    }
    void string_instruction(u8 op) {
        const u32 mask = address_ == 4 ? 0xFFFFFFFFu : 0xFFFFu;
        const unsigned size = (op & 1) != 0 ? operand_ : 1;
        if (repeat_ != 0 && (r32(kCx) & mask) == 0) return;
        const u32 step = flag(kDf) ? 0u - size : size;
        const int from = override_ >= 0 ? override_ : kDs;
        const u32 si = r32(kSi) & mask, di = r32(kDi) & mask;
        bool moves_si = false, moves_di = false, compares = false;
        switch (op & 0xFE) {
            case 0xA4: put(kEs, di, size, get(from, si, size)); moves_si = moves_di = true; break;
            case 0xA6: {
                lockable(false);
                const u32 b = get(kEs, di, size);
                arithmetic(7, get(from, si, size), b, size);
                moves_si = moves_di = compares = true;
                break;
            }
            case 0xAA: put(kEs, di, size, reg(kAx, size)); moves_di = true; break;
            case 0xAC: set_reg(kAx, size, get(from, si, size)); moves_si = true; break;
            case 0xAE: lockable(false); arithmetic(7, reg(kAx, size), get(kEs, di, size), size); moves_di = compares = true; break;
            case 0x6C: put(kEs, di, size, port_in(reg(kDx, 2), size)); moves_di = true; break;
            default: port_out(reg(kDx, 2), size, get(from, si, size)); moves_si = true; break;
        }
        if (moves_si) set_reg(kSi, address_, si + step);
        if (moves_di) set_reg(kDi, address_, di + step);
        if (repeat_ == 0) return;
        set_reg(kCx, address_, r32(kCx) - 1);
        if (compares && flag(kZf) != (repeat_ == 0xF3)) return;
        moved_ = true;   // (again: the instruction pointer stays)
    }

    void execute(u32 pc) {
        at_ = 0;
        operand_ = seg_[kCs].big ? 4 : 2;
        address_ = operand_;
        override_ = -1;
        repeat_ = 0;
        lock_ = false;
        popped_ = 0;
        for (bool prefix = true; prefix;) {
            switch (code_[at_]) {
                case 0x66: operand_ = seg_[kCs].big ? 2 : 4; break;
                case 0x67: address_ = seg_[kCs].big ? 2 : 4; break;
                case 0x26: override_ = kEs; break;
                case 0x2E: override_ = kCs; break;
                case 0x36: override_ = kSs; break;
                case 0x3E: override_ = kDs; break;
                case 0x64: override_ = kFs; break;
                case 0x65: override_ = kGs; break;
                case 0xF2: case 0xF3: repeat_ = code_[at_]; break;
                case 0xF0: lock_ = true; break;
                default: prefix = false; continue;
            }
            if (++at_ > 14) throw Raise{kInvalid};
        }
        const u8 op = next8();
        const unsigned size = (op & 1) != 0 ? operand_ : 1;
        if (op < 0x40 && (op & 7) < 6) {
            const unsigned which = op >> 3;
            if ((op & 7) >= 4) {
                lockable(false);
                const u32 r = arithmetic(which, reg(kAx, size), next(size), size);
                if (which != 7) set_reg(kAx, size, r);
                return;
            }
            const Operand o = operand();
            const bool to_register = (op & 2) != 0;
            lockable(o.memory && !to_register && which != 7);
            const u32 there = load(o, size), here = reg(field_, size);
            const u32 r = to_register ? arithmetic(which, here, there, size) : arithmetic(which, there, here, size);
            if (which == 7) return;
            if (to_register) set_reg(field_, size, r);
            else store(o, size, r);
            return;
        }
        switch (op) {
            case 0x06: case 0x0E: case 0x16: case 0x1E: return push(seg_[op >> 3].selector, operand_);
            case 0x07: case 0x17: case 0x1F: {
                const u32 v = peek(0, operand_);
                load_segment(op >> 3, static_cast<u16>(v));
                block_ends_ = protected_ || op == 0x17;
                return drop(operand_);
            }
            case 0x27: case 0x2F: case 0x37: case 0x3F: return decimal(op);
            case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
            case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
                lockable(false);
                return set_reg(op & 7, operand_, increment(reg(op & 7, operand_), operand_, op >= 0x48));
            case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: return push(reg(op & 7, operand_), operand_);
            case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: return set_reg(op & 7, operand_, pop(operand_));
            case 0x60: {
                const u32 sp = r32(kSp);
                for (unsigned i = 0; i < 8; ++i) put(kSs, (sp - 8 * operand_ + i * operand_) & stack_mask(), operand_, reg(7 - i, operand_));
                return drop(0u - 8 * operand_);
            }
            case 0x61:
                for (unsigned i = 0; i < 8; ++i)
                    if (7 - i != kSp) set_reg(7 - i, operand_, peek(i * operand_, operand_));
                return drop(8 * operand_);
            case 0x62: {
                const Operand o = operand();
                if (!o.memory) throw Raise{kInvalid};
                const std::int64_t low = extend(get(o.segment, o.offset, operand_), operand_), high = extend(get(o.segment, o.offset + operand_, operand_), operand_), v = extend(reg(field_, operand_), operand_);
                if (v < low || v > high) throw Raise{kBound};
                return;
            }
            case 0x63: {   // ARPL
                const Operand o = operand();
                if (!protected_) throw Raise{kInvalid};
                const u32 a = load(o, 2), b = reg(field_, 2);
                const bool less = (a & 3) < (b & 3);
                store(o, 2, less ? (a & ~3u) | (b & 3) : a);
                return set_flag(kZf, less);
            }
            case 0x68: return push(next(operand_), operand_);
            case 0x6A: return push(static_cast<u32>(extend(next(1), 1)), operand_);
            case 0x69: case 0x6B: {
                const Operand o = operand();
                const u32 a = load(o, operand_);
                const std::int64_t b = op == 0x6B ? extend(next(1), 1) : extend(next(operand_), operand_);
                return signed_product(a, b);
            }
            case 0x6C: case 0x6D: case 0x6E: case 0x6F:
            case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: return string_instruction(op);
            case 0x80: case 0x81: case 0x82: case 0x83: {
                const Operand o = operand();
                const unsigned n = op == 0x81 ? operand_ : op == 0x83 ? operand_ : 1;
                lockable(o.memory && field_ != 7);
                const u32 a = load(o, n);
                const u32 b = op == 0x81 ? next(operand_) : cut(static_cast<u64>(extend(next(1), 1)), n);
                const u32 r = arithmetic(field_, a, b, n);
                if (field_ != 7) store(o, n, r);
                return;
            }
            case 0x84: case 0x85: {
                const Operand o = operand();
                arithmetic(4, load(o, size), reg(field_, size), size);
                return;
            }
            case 0xA8: case 0xA9: arithmetic(4, reg(kAx, size), next(size), size); return;
            case 0x86: case 0x87: {
                const Operand o = operand();
                const u32 a = load(o, size), b = reg(field_, size);
                store(o, size, b);
                return set_reg(field_, size, a);
            }
            case 0x88: case 0x89: {
                const Operand o = operand();
                return store(o, size, reg(field_, size));
            }
            case 0x8A: case 0x8B: {
                const Operand o = operand();
                return set_reg(field_, size, load(o, size));
            }
            case 0x8D: {
                const Operand o = operand();
                if (!o.memory) throw Raise{kInvalid};
                return set_reg(field_, operand_, o.offset);
            }
            case 0x90: return;
            case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
                const u32 a = reg(kAx, operand_);
                set_reg(kAx, operand_, reg(op & 7, operand_));
                return set_reg(op & 7, operand_, a);
            }
            case 0x98: return set_reg(kAx, operand_, static_cast<u32>(extend(reg(kAx, operand_ / 2), operand_ / 2)));
            case 0x99: return set_reg(kDx, operand_, extend(reg(kAx, operand_), operand_) < 0 ? ~u32{0} : 0);
            case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
                const u32 at = next(address_);
                const int in = override_ >= 0 ? override_ : kDs;
                return op < 0xA2 ? set_reg(kAx, size, get(in, at, size)) : put(in, at, size, reg(kAx, size));
            }
            case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: return set_reg(op & 7, 1, next(1));
            case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: return set_reg(op & 7, operand_, next(operand_));
            case 0xC6: case 0xC7: {
                const Operand o = operand();
                if (field_ != 0) throw Raise{kInvalid};
                return store(o, size, next(size));
            }
            case 0xD7: {
                const u32 at = r32(kBx) + reg(kAx, 1);
                return set_reg(kAx, 1, get(override_ >= 0 ? override_ : kDs, address_ == 2 ? at & 0xFFFF : at, 1));
            }
            case 0x8C: {
                const Operand o = operand();
                if (field_ > 5) throw Raise{kInvalid};
                return store(o, o.memory ? 2 : operand_, seg_[field_].selector);
            }
            case 0x8E: {
                const Operand o = operand();
                if (field_ > 5 || field_ == kCs) throw Raise{kInvalid};
                const auto which = static_cast<int>(field_);
                load_segment(which, static_cast<u16>(load(o, 2)));
                block_ends_ = protected_ || which == kSs;
                return;
            }
            case 0x8F: {
                const u32 v = peek(0, operand_);
                popped_ = operand_;   // (an operand that uses ESP uses it as it is after the pop)
                const Operand o = operand();
                if (o.memory) store(o, operand_, v);
                drop(operand_);
                if (!o.memory) set_reg(o.reg, operand_, v);
                return;
            }
            case 0x9A: {
                const u32 offset = next(operand_);
                const u32 selector = next(2);
                return far_call(static_cast<u16>(selector), offset, operand_);
            }
            case 0x9B: return;
            case 0x9E: return set_flags(reg(kAx + 4, 1), 0xD5);
            case 0x9F: return set_reg(kAx + 4, 1, flags() & 0xFF);
            case 0x9C: return push(flags() & (operand_ == 2 ? 0xFFFFu : 0xFCFFFFu), operand_);
            case 0x9D: {
                const u32 v = pop(operand_);
                block_ends_ = true;
                return set_flags(v, operand_ == 2 ? 0x7FD5u : 0x247FD5u);
            }
            case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
                const Operand o = operand();
                const u32 a = load(o, size);
                const u32 count = op < 0xD0 ? next(1) : op < 0xD2 ? 1 : reg(kCx, 1);
                return store(o, size, shift(field_, a, count, size));
            }
            case 0xC2: {
                const u32 more = next(2);
                const u32 to = peek(0, operand_);
                drop(operand_ + more);
                return jump(to, operand_);
            }
            case 0xC3: return jump(pop(operand_), operand_);
            case 0xC4: case 0xC5:
                if ((code_[at_] >> 6) == 3) return described(pc);   // (a VEX prefix)
                return load_far(op == 0xC4 ? kEs : kDs);
            case 0xC8: {
                const u32 locals = next(2), depth = next(1) & 31;
                const u32 bp = reg(kBp, operand_);
                push(bp, operand_);
                const u32 frame = r32(kSp);
                if (depth != 0) {
                    for (unsigned i = 1; i < depth; ++i) push(get(kSs, (r32(kBp) - i * operand_) & stack_mask(), operand_), operand_);
                    push(frame, operand_);
                }
                set_reg(kBp, operand_, frame);
                return drop(0u - locals);
            }
            case 0xC9: {
                const u32 at = r32(kBp) & stack_mask();
                const u32 v = get(kSs, at, operand_);
                set_sp((at + operand_) & stack_mask());
                return set_reg(kBp, operand_, v);
            }
            case 0xCA: {
                const u32 more = next(2);
                return far_return(operand_, more, false);
            }
            case 0xCB: return far_return(operand_, 0, false);
            case 0xCC: return software_interrupt(3);
            case 0xCD: return software_interrupt(next(1));
            case 0xCE: return flag(kOf) ? software_interrupt(4) : void();
            case 0xCF: return far_return(operand_, 0, true);
            case 0xD4: {
                const u32 by = next(1), al = reg(kAx, 1);
                if (by == 0) throw Raise{kDivide};
                set_reg(kAx, 2, ((al / by) << 8) | (al % by));
                return set_logic(al % by);
            }
            case 0xD5: {
                const u32 by = next(1), r = (reg(kAx + 4, 1) * by + reg(kAx, 1)) & 0xFF;
                set_reg(kAx, 2, r);
                return set_logic(r);
            }
            case 0xD6: return set_reg(kAx, 1, flag(kCf) ? 0xFF : 0);
            case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
                const std::int64_t by = extend(next(1), 1);
                if (op != 0xE3) set_reg(kCx, address_, r32(kCx) - 1);
                const bool zero = reg(kCx, address_) == 0;
                const bool go = op == 0xE3 ? zero : !zero && (op == 0xE2 || flag(kZf) == (op == 0xE1));
                block_ends_ = true;
                return go ? jump_by(by, operand_) : void();
            }
            case 0xE4: case 0xE5: { const u32 port = next(1); return set_reg(kAx, size, port_in(port, size)); }
            case 0xE6: case 0xE7: { const u32 port = next(1); return port_out(port, size, reg(kAx, size)); }
            case 0xEC: case 0xED: return set_reg(kAx, size, port_in(reg(kDx, 2), size));
            case 0xEE: case 0xEF: return port_out(reg(kDx, 2), size, reg(kAx, size));
            case 0xE8: {
                const std::int64_t by = extend(next(operand_), operand_);
                push(eip_ + at_, operand_);
                return jump_by(by, operand_);
            }
            case 0xE9: { const std::int64_t by = extend(next(operand_), operand_); return jump_by(by, operand_); }
            case 0xEB: { const std::int64_t by = extend(next(1), 1); return jump_by(by, operand_); }
            case 0xEA: {
                const u32 offset = next(operand_);
                return far_jump(static_cast<u16>(next(2)), offset);
            }
            case 0xF1: return software_interrupt(1);
            case 0xF4: halted_ = true; return;
            case 0xF5: return set_flag(kCf, !flag(kCf));
            case 0xF6: case 0xF7: {
                const Operand o = operand();
                if (field_ == 2 || field_ == 3) lockable(o.memory);
                const u32 a = load(o, size);
                switch (field_) {
                    case 0: case 1: arithmetic(4, a, next(size), size); return;
                    case 2: return store(o, size, ~a);
                    case 3: return store(o, size, arithmetic(5, 0, a, size));
                    case 4: case 5: return multiply(a, size, field_ == 5);
                    default: return divide(a, size, field_ == 7);
                }
            }
            case 0xF8: case 0xF9: return set_flag(kCf, op == 0xF9);
            case 0xFA: case 0xFB: block_ends_ = op == 0xFB; return set_flag(kIf, op == 0xFB);
            case 0xFC: case 0xFD: return set_flag(kDf, op == 0xFD);
            case 0xFE: case 0xFF: {
                const Operand o = operand();
                if (op == 0xFE && field_ > 1) throw Raise{kInvalid};
                if (field_ < 2) lockable(o.memory);
                switch (field_) {
                    case 0: case 1: return store(o, size, increment(load(o, size), size, field_ == 1));
                    case 2: {
                        const u32 to = load(o, operand_);
                        push(eip_ + at_, operand_);
                        return jump(to, operand_);
                    }
                    case 4: return jump(load(o, operand_), operand_);
                    case 6: return push(load(o, operand_), operand_);
                    case 3: case 5: {
                        if (!o.memory) throw Raise{kInvalid};
                        const u32 offset = get(o.segment, o.offset, operand_);
                        const auto selector = static_cast<u16>(get(o.segment, o.offset + operand_, 2));
                        return field_ == 3 ? far_call(selector, offset, operand_) : far_jump(selector, offset);
                    }
                    default: throw Raise{kInvalid};
                }
            }
            case 0x0F: return two_byte(pc);
            default: break;
        }
        if (op >= 0x70 && op <= 0x7F) {
            const std::int64_t by = extend(next(1), 1);
            block_ends_ = true;
            return condition(op & 15) ? jump_by(by, operand_) : void();
        }
        described(pc);
    }
    void lockable(bool here) const {
        if (lock_ && !here) throw Raise{kInvalid};
    }
    void set_logic(u32 r) {
        set_flag(kCf, false);
        set_flag(kOf, false);
        set_flag(kAf, false);
        set_result(r, 1);
    }
    // A conversion to a 32-bit integer: 80000000 for a value that has none.
    u32 to_integer(double v, bool truncates) const {
        const unsigned rounding = truncates ? 3 : (static_cast<u32>(emu_->reg(d_->mxcsr)) >> 13) & 3;
        v = rounding == 0 ? std::nearbyint(v) : rounding == 1 ? std::floor(v) : rounding == 2 ? std::ceil(v) : std::trunc(v);
        return v >= -2147483648.0 && v < 2147483648.0 ? static_cast<u32>(static_cast<std::int32_t>(v)) : 0x80000000u;
    }
    void signed_product(u32 a, std::int64_t b) {
        const std::int64_t wide = extend(a, operand_) * b;
        const u32 r = cut(static_cast<u64>(wide), operand_);
        const bool over = wide != extend(r, operand_);
        set_reg(field_, operand_, r);
        set_flag(kCf, over);
        set_flag(kOf, over);
        set_flag(kAf, false);
        set_result(r, operand_);
    }
    void load_far(int which) {   // LES LDS LSS LFS LGS
        const Operand o = operand();
        if (!o.memory) throw Raise{kInvalid};
        const unsigned to = field_;
        const u32 offset = get(o.segment, o.offset, operand_);
        load_segment(which, static_cast<u16>(get(o.segment, o.offset + operand_, 2)));
        set_reg(to, operand_, offset);
        block_ends_ = protected_ || which == kSs;
    }
    void set_control(u32 value) {
        control_ = value | 0x10;
        protected_ = (value & 1) != 0;
        if (!protected_) level_ = 0;
        block_ends_ = true;
    }
    void two_byte(u32 pc) {
        const u8 op = next8();
        if (op >= 0x80 && op <= 0x8F) {
            const std::int64_t by = extend(next(operand_), operand_);
            block_ends_ = true;
            return condition(op & 15) ? jump_by(by, operand_) : void();
        }
        if (op >= 0x40 && op <= 0x4F) {
            const Operand o = operand();
            const u32 v = load(o, operand_);
            return set_reg(field_, operand_, condition(op & 15) ? v : reg(field_, operand_));
        }
        if (op >= 0x90 && op <= 0x9F) {
            const Operand o = operand();
            return store(o, 1, condition(op & 15) ? 1 : 0);
        }
        if (op >= 0xC8 && op <= 0xCF) {
            if (operand_ == 2) return set_reg(op & 7, 2, 0);   // (undefined; what processors do)
            const u32 v = r32(op & 7);
            return w32(op & 7, (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24));
        }
        const unsigned size = (op & 1) != 0 ? operand_ : 1;
        switch (op) {
            case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F: operand(); return;   // (hints, and what was added in their place)
            case 0xA3: case 0xAB: case 0xB3: case 0xBB: case 0xBA: {   // BT, BTS, BTR, BTC
                Operand o = operand();
                unsigned what = (op >> 3) & 3;
                u32 bit = 0;
                if (op == 0xBA) {
                    if (field_ < 4) throw Raise{kInvalid};
                    what = field_ & 3;
                    bit = next(1);
                } else {
                    const std::int64_t distance = extend(reg(field_, operand_), operand_);
                    bit = static_cast<u32>(distance);
                    if (o.memory) o.offset += static_cast<u32>((distance >> (operand_ == 4 ? 5 : 4)) * operand_);
                    if (address_ == 2) o.offset &= 0xFFFF;
                }
                if (what != 0) lockable(o.memory);
                const u32 v = load(o, operand_), mask = u32{1} << (bit & (8 * operand_ - 1));
                if (what != 0) store(o, operand_, what == 1 ? v | mask : what == 2 ? v & ~mask : v ^ mask);
                return set_flag(kCf, (v & mask) != 0);
            }
            case 0xB0: case 0xB1: {   // CMPXCHG
                const Operand o = operand();
                lockable(o.memory);
                const u32 there = load(o, size), a = reg(kAx, size), v = reg(field_, size);
                store(o, size, a == there ? v : there);
                arithmetic(7, a, there, size);
                return a == there ? void() : set_reg(kAx, size, there);
            }
            case 0xC0: case 0xC1: {   // XADD
                const Operand o = operand();
                lockable(o.memory);
                const u32 there = load(o, size), v = reg(field_, size);
                const u32 sum = arithmetic(0, there, v, size);
                if (o.memory) store(o, size, sum);
                set_reg(field_, size, there);
                return o.memory ? void() : store(o, size, sum);
            }
            case 0xC3: {   // MOVNTI
                const Operand o = operand();
                if (!o.memory) throw Raise{kInvalid};
                return store(o, 4, r32(field_));
            }
            case 0xB8: {   // POPCNT
                if (repeat_ != 0xF3) throw Raise{kInvalid};
                const Operand o = operand();
                const u32 v = load(o, operand_);
                set_reg(field_, operand_, static_cast<u32>(std::popcount(v)));
                set_logic(1);
                set_flag(kPf, false);
                return set_flag(kZf, v == 0);
            }
            case 0x00: {
                const Operand o = operand();
                if (!protected_ || field_ > 5) throw Raise{kInvalid};
                switch (field_) {
                    case 0: return store(o, o.memory ? 2 : operand_, ldt_.selector);
                    case 1: return store(o, o.memory ? 2 : operand_, task_.selector);
                    case 2: {
                        ldt_.selector = static_cast<u16>(load(o, 2));
                        Descriptor d;
                        if ((ldt_.selector & 0xFFFC) != 0 && descriptor(ldt_.selector, d, true)) ldt_ = {d.base(), d.limit(), ldt_.selector, 0};
                        return;
                    }
                    case 3: task_.selector = static_cast<u16>(load(o, 2)); return;
                    default: {   // VERR, VERW
                        const auto selector = static_cast<u16>(load(o, 2));
                        Descriptor d;
                        const bool found = (selector & 0xFFFC) != 0 && descriptor(selector, d, true) && d.memory() && (d.conforming() && d.code() ? true : std::max(level(), selector & 3u) <= d.level());
                        return set_flag(kZf, found && (field_ == 4 ? !d.code() || d.open() : !d.code() && d.open()));
                    }
                }
            }
            case 0x01: {
                const Operand o = operand();
                if (field_ == 4) return store(o, o.memory ? 2 : operand_, control_);
                if (field_ == 6) return set_control((control_ & ~0xEu) | (load(o, 2) & 0xF));   // (it cannot leave protected mode)
                if (!o.memory) throw Raise{kInvalid};
                Table& t = field_ == 0 || field_ == 2 ? gdt_ : idt_;
                if (field_ == 7) return;
                if (field_ < 2) {
                    put(o.segment, o.offset, 2, t.limit);
                    return put(o.segment, o.offset + 2, 4, operand_ == 2 ? t.base & 0xFFFFFF : t.base);
                }
                if (field_ > 3) throw Raise{kInvalid};
                t.limit = get(o.segment, o.offset, 2);
                t.base = get(o.segment, o.offset + 2, 4) & (operand_ == 2 ? 0xFFFFFFu : 0xFFFFFFFFu);
                return;
            }
            case 0x02: case 0x03: {   // LAR, LSL
                const Operand o = operand();
                if (!protected_) throw Raise{kInvalid};
                const unsigned to = field_;
                const auto selector = static_cast<u16>(load(o, 2));
                Descriptor d;
                bool found = (selector & 0xFFFC) != 0 && descriptor(selector, d, true) && (d.code() && d.conforming() ? true : std::max(level(), selector & 3u) <= d.level());
                if (found && !d.memory()) {
                    const unsigned type = (d.high >> 8) & 15;
                    found = type == 1 || type == 2 || type == 3 || type == 9 || type == 11 || (op == 0x02 && (type == 4 || type == 5 || type == 12));
                }
                set_flag(kZf, found);
                if (found) set_reg(to, operand_, op == 0x02 ? d.high & 0xF0FF00 : d.limit());
                return;
            }
            case 0x05: case 0x07: case 0x0B: case 0x34: case 0x35: case 0xFF: throw Raise{kInvalid};
            case 0x06: case 0x08: case 0x09: return;   // CLTS, INVD, WBINVD: nothing here to change
            case 0x20: case 0x22: {
                const u8 m = next8();
                const unsigned which = (m >> 3) & 7;
                if (op == 0x20) return w32(m & 7, which == 0 ? control_ : 0);
                return which == 0 ? set_control(r32(m & 7)) : void();
            }
            case 0x31: {
                const auto ticks = static_cast<u64>(std::chrono::steady_clock::now().time_since_epoch().count());
                w32(kAx, static_cast<u32>(ticks));
                return w32(kDx, static_cast<u32>(ticks >> 32));
            }
            case 0xA0: case 0xA8: return push(seg_[op == 0xA0 ? kFs : kGs].selector, operand_);
            case 0xA1: case 0xA9: {
                load_segment(op == 0xA1 ? kFs : kGs, static_cast<u16>(peek(0, operand_)));
                return drop(operand_);
            }
            case 0xA2: {
                u32 leaf = r32(kAx);
                const u32 sub = r32(kCx);
                if (leaf < 0x80000000u ? leaf > 0xD : leaf > 0x80000008u) leaf = 0xD;
                u32 answer[4] = {};
                for (const pcode_cpu::CpuidRow& row : pcode_cpu::kCpuidRows)
                    if (row.leaf == leaf && (row.sub < 0 || static_cast<u32>(row.sub) == sub)) {
                        answer[0] = row.eax, answer[1] = row.ebx, answer[2] = row.ecx, answer[3] = row.edx;
                        break;
                    }
                w32(kAx, answer[0]);
                w32(kBx, answer[1]);
                w32(kCx, answer[2]);
                return w32(kDx, answer[3]);
            }
            case 0xA4: case 0xA5: case 0xAC: case 0xAD: {   // SHLD, SHRD
                const Operand o = operand();
                const u32 a = load(o, operand_), b = reg(field_, operand_);
                const unsigned count = ((op & 1) != 0 ? reg(kCx, 1) : next(1)) & 31, bits = 8 * operand_;
                if (count == 0) return store(o, operand_, a);
                const bool left = op < 0xA8;
                const auto moved = [&](unsigned n) {
                    if (n == 0) return a;
                    if (operand_ == 4) return left ? (a << n) | (b >> (32 - n)) : (a >> n) | (b << (32 - n));
                    // (16 bits by more than 16: the first operand comes in again behind the second)
                    return cut(left ? ((((u64{a} << 32) | (u64{b} << 16) | a) << n) >> 32) : ((u64{a} << 32 | u64{b} << 16 | a) >> n), 2);
                };
                const u32 before = moved(count - 1), r = moved(count);
                set_flag(kCf, left ? ((before >> (bits - 1)) & 1) != 0 : (before & 1) != 0);
                set_flag(kOf, (((before ^ r) >> (bits - 1)) & 1) != 0);
                set_flag(kAf, false);
                set_result(r, operand_);
                return store(o, operand_, r);
            }
            case 0xAF: {
                const Operand o = operand();
                return signed_product(load(o, operand_), extend(reg(field_, operand_), operand_));
            }
            case 0xB6: case 0xB7: case 0xBE: case 0xBF: {
                const Operand o = operand();
                const unsigned from = (op & 1) != 0 ? 2 : 1;
                const u32 v = load(o, from);
                return set_reg(field_, operand_, op < 0xB8 ? v : static_cast<u32>(extend(v, from)));
            }
            case 0x2C: case 0x2D: {   // CVTTSS2SI, CVTSS2SI, and of a double: a value that does not fit gives 80000000
                if (repeat_ == 0) return described(pc);
                const Operand o = operand();
                const unsigned from = repeat_ == 0xF3 ? 4 : 8;
                u64 bits = 0;
                if (!o.memory) emu_->read(emu_->regRef("XMM" + std::to_string(o.reg)).offset, reinterpret_cast<u8*>(&bits), from, "register");
                else if (!program_read(seg_[o.segment].base + o.offset, from, bits)) throw Raise{-1, error_};
                const double v = from == 4 ? static_cast<double>(std::bit_cast<float>(static_cast<u32>(bits))) : std::bit_cast<double>(bits);
                return w32(field_, to_integer(v, op == 0x2C));
            }
            case 0x5B: case 0xE6: {   // CVTPS2DQ, CVTTPS2DQ; CVTTPD2DQ, CVTPD2DQ (the two are the conversions from an integer, else)
                const bool wide = op == 0xE6;
                const bool word = operand_ != (seg_[kCs].big ? 4u : 2u);   // (a 66 prefix)
                if (!wide && repeat_ == 0xF2) throw Raise{kInvalid};
                const bool truncates = wide ? repeat_ == 0 : repeat_ == 0xF3;
                if (wide ? repeat_ == 0xF3 || (repeat_ == 0 && !word) : repeat_ == 0 && !word) return described(pc);
                const Operand o = operand();
                std::array<u64, 2> bits{};
                if (!o.memory) emu_->read(emu_->regRef("XMM" + std::to_string(o.reg)).offset, reinterpret_cast<u8*>(bits.data()), 16, "register");
                else if (const u32 from = seg_[o.segment].base + o.offset; !program_read(from, 8, bits[0]) || !program_read(from + 8, 8, bits[1])) throw Raise{-1, error_};
                std::array<u32, 4> out{};
                for (unsigned i = 0; i < (wide ? 2u : 4u); ++i)
                    out[i] = to_integer(wide ? std::bit_cast<double>(bits[i]) : static_cast<double>(std::bit_cast<float>(static_cast<u32>(bits[i / 2] >> (32 * (i % 2))))), truncates);
                return emu_->write(emu_->regRef("XMM" + std::to_string(field_)).offset, reinterpret_cast<const u8*>(out.data()), 16, "register");
            }
            case 0xB2: return load_far(kSs);
            case 0xB4: return load_far(kFs);
            case 0xB5: return load_far(kGs);
            case 0xBC: case 0xBD: {   // BSF, BSR: a source of zero leaves the register (TZCNT and LZCNT, with F3, do not)
                const Operand o = operand();
                const u32 v = load(o, operand_);
                const unsigned bits = 8 * operand_;
                const u32 first = v == 0 ? bits : static_cast<u32>(std::countr_zero(v)), last = v == 0 ? bits : bits - 1 - static_cast<u32>(std::countl_zero(v)) + (32 - bits);
                if (repeat_ == 0xF3) {
                    const u32 r = op == 0xBC || v == 0 ? first : bits - 1 - last;
                    set_reg(field_, operand_, r);
                    set_logic(1);
                    set_flag(kPf, false);
                    set_flag(kCf, v == 0);
                    return set_flag(kZf, r == 0);
                }
                set_logic(0);
                set_result(v, operand_);
                if (v != 0) set_reg(field_, operand_, op == 0xBC ? first : last);
                return;
            }
            default: return described(pc);
        }
    }

    // ---- the rest: the processor's description
    void described(u32 pc) {
        // the segment of its memory operand: every instruction left has at most one, at the ModRM byte
        std::size_t at = 0;
        while (code_[at] == 0x66 || code_[at] == 0x67 || code_[at] == 0x26 || code_[at] == 0x2E || code_[at] == 0x36 || code_[at] == 0x3E || code_[at] == 0x64 || code_[at] == 0x65 || code_[at] == 0xF0 ||
               code_[at] == 0xF2 || code_[at] == 0xF3)
            ++at;
        const u8 op = code_[at];
        const bool two = op == 0x0F;
        const u8 second = code_[at + 1];
        operand_segment_ = override_ >= 0 ? override_ : kDs;
        {
            at_ = static_cast<u32>(op == 0xC5 ? at + 3 : op == 0xC4 ? at + 4 : two ? (second == 0x38 || second == 0x3A ? at + 3 : at + 2) : at + 1);
            const Operand o = operand();
            if (o.memory) operand_segment_ = o.segment;
            if (op >= 0xD8 && op <= 0xDF) {
                if (op == 0xD9 && second >= 0xC0 && transcendental(second)) return;
                if (floating(op, second, o)) return;
            }
        }
        reads_ = 0;
        if (op >= 0xD8 && op <= 0xDF) show_float_state();   // (FNSTENV and FNSAVE store it)
        unserved_ = false;
        d_->context.invalid_instruction = false;
        show_code(pc);
        emu_->setPc(pc);
        const sl::Emulator::Status status = emu_->step();
        if (fault_) throw Raise{-1, error_};
        if (status != sl::Emulator::Status::Ok || unserved_ || d_->context.invalid_instruction) throw Raise{kInvalid};
        at_ = static_cast<u32>(emu_->pc()) - pc;
        if (op >= 0xD8 && op <= 0xDF) {
            if (op == 0xDD && second < 0xC0 && field_ == 6) top_ = used_ = 0;   // FNSAVE
            if ((op == 0xD9 || op == 0xDD) && second < 0xC0 && field_ == 4) take_float_state();   // FLDENV, FRSTOR
        }
    }
    // The x87's logarithms, powers and angles, which the description only names, and its remainders, which it rounds; false: `m` is none of them. (the caller moves the top of the stack)
    bool transcendental(u8 m) {
        using x87_math::Extended;
        namespace fp = x87_arithmetic;
        if (m != 0xF0 && m != 0xF1 && m != 0xF2 && m != 0xF3 && m != 0xF5 && m != 0xF8 && m != 0xF9 && m != 0xFB && m != 0xFD && m != 0xFE && m != 0xFF) return false;
        const bool has_two = m == 0xF1 || m == 0xF3 || m == 0xF5 || m == 0xF8 || m == 0xF9 || m == 0xFD, pops = m == 0xF1 || m == 0xF3 || m == 0xF9;
        if (is_empty(0) || (has_two && is_empty(1))) {
            set_float_register_used(pops ? 1 : 0, fp::kNoNumber);
            if (pops) pop_float();
            if (m == 0xF2 || m == 0xFB) push_float(fp::kNoNumber);
            return raise_empty(0, fp::kC2), true;
        }
        std::array<Extended, 8> st;
        for (unsigned i = 0; i < 8; ++i) st[i] = float_register(i);
        const Extended first = st[0], second = st[1];
        const auto pop = [&](const Extended& result) {
            std::copy(st.begin() + 1, st.end(), st.begin());
            st[0] = result;
        };
        const auto push = [&](const Extended& result) {
            std::copy_backward(st.begin(), st.end() - 1, st.end());
            st[0] = result;
        };
        bool in_range = true;
        u32 status = 0;
        switch (m) {
            case 0xF0: st[0] = x87_math::two_to_the_power_less_one(st[0]); break;
            case 0xF1: pop(x87_math::y_log2(st[0], st[1])); break;
            case 0xF3: pop(x87_math::angle(st[1], st[0])); break;
            case 0xF9: pop(x87_math::y_log2_of_one_more(st[0], st[1])); break;
            case 0xFD: st[0] = x87_math::scale(st[0], st[1]); break;
            case 0xF5: case 0xF8: {   // FPREM1, FPREM
                const x87::Remainder r = m == 0xF5 ? x87::nearest_remainder(st[0], st[1]) : x87::truncated_remainder(st[0], st[1]);
                st[0] = r.value;
                status = r.status;
                break;
            }
            default: {   // FPTAN, FSINCOS, FSIN, FCOS
                const x87_math::SineCosine a = x87_math::sine_cosine(st[0]);
                in_range = a.in_range;
                if (in_range) {
                    st[0] = m == 0xF2 ? a.tangent : m == 0xFF ? a.cosine : a.sine;
                    if (m == 0xF2) push({0, 0, 0, 0, 0, 0, 0, 0x80, 0xFF, 0x3F});   // (1)
                    if (m == 0xFB) push(a.cosine);
                }
                if (!in_range) status = fp::kC2;
            }
        }
        for (unsigned i = 0; i < 8; ++i) set_float_register(i, st[i]);
        if (pops) {
            used_ &= ~(1u << top_);
            top_ = (top_ + 1) & 7;
        }
        if (in_range && (m == 0xF2 || m == 0xFB)) {
            top_ = (top_ + 7) & 7;
            used_ |= 1u << top_;
        }
        if (in_range && m != 0xF5 && m != 0xF8) status |= exceptions_of(st[0], first, has_two ? second : first, m == 0xFD);
        raise(status, m == 0xF5 || m == 0xF8 ? u32{fp::kConditions} : m == 0xF2 || m == 0xFB || m >= 0xFE ? u32{fp::kC2} : 0u);
        return true;
    }
    // What a logarithm, a power or an angle raises: its result is never exact but for zeros, infinities and what is no number. (FSCALE only moves the exponent.)
    static u32 exceptions_of(const x87_arithmetic::Extended& result, const x87_arithmetic::Extended& a, const x87_arithmetic::Extended& b, bool is_exact) {
        namespace fp = x87_arithmetic;
        const auto is = [](const fp::Extended& x, u16 what) { return (fp::examine(x) & ~fp::kC1 & fp::kConditions) == what; };
        constexpr u16 kIsNone = fp::kC0, kIsZero = fp::kC3, kIsDenormal = fp::kC3 | fp::kC2;
        if (is(result, kIsNone)) return is(a, kIsNone) || is(b, kIsNone) ? 0 : fp::kInvalid;
        u32 status = is(a, kIsDenormal) || is(b, kIsDenormal) ? fp::kDenormal : 0;
        if (!is_exact && fp::is_number(a) && !is(result, kIsZero)) status |= fp::is_number(result) ? fp::kInexact : fp::is_number(b) ? fp::kByZero : 0;
        return status;
    }
    // ---- the x87 (x87_arithmetic.hpp); what is left to the description: the whole state stored and loaded
    using Extended = x87_arithmetic::Extended;
    Extended float_register(unsigned i) const {
        Extended x{};
        emu_->read(d_->stack[i & 7], x.data(), x.size(), "register");
        return x;
    }
    void set_float_register(unsigned i, const Extended& x) { emu_->write(d_->stack[i & 7], x.data(), x.size(), "register"); }
    bool is_empty(unsigned i) const { return ((used_ >> ((top_ + i) & 7)) & 1) == 0; }
    void set_float_register_used(unsigned i, const Extended& x) {
        set_float_register(i, x);
        used_ |= 1u << ((top_ + i) & 7);
    }
    void push_float(const Extended& x) {
        for (unsigned i = 7; i > 0; --i) set_float_register(i, float_register(i - 1));
        top_ = (top_ + 7) & 7;
        set_float_register_used(0, x);
    }
    void pop_float() {
        const Extended first = float_register(0);
        for (unsigned i = 0; i < 7; ++i) set_float_register(i, float_register(i + 1));
        set_float_register(7, first);
        used_ &= ~(1u << top_);
        top_ = (top_ + 1) & 7;
    }
    void set_status(u32 status) {
        constexpr u32 kAny = 0x3F, kSummary = 0x8080;   // (an exception that is not masked shows in ES and B)
        status &= ~kSummary;
        if ((status & ~static_cast<u32>(emu_->reg(d_->control)) & kAny) != 0) status |= kSummary;
        emu_->setReg(d_->status, status);
        for (const auto& [i, bit] : {std::pair{0, x87_arithmetic::kC0}, std::pair{1, x87_arithmetic::kC1}, std::pair{2, x87_arithmetic::kC2}, std::pair{3, x87_arithmetic::kC3}})
            emu_->setReg(d_->condition[i], (status & bit) != 0 ? 1 : 0);
    }
    // The exceptions stay until the program takes them away; C1 tells of this instruction alone, and the other conditions are `conditions` where it sets them.
    void raise(u32 status, u32 conditions = 0) { set_status((static_cast<u32>(emu_->reg(d_->status)) & ~(x87_arithmetic::kC1 | conditions)) | status); }
    void raise_empty(u32 status = 0, u32 conditions = 0) { raise(x87_arithmetic::kInvalid | x87_arithmetic::kStackFault | status, conditions); }
    void load_float(const Extended& x, u32 status = 0) {
        if (!is_empty(7)) {
            push_float(x87_arithmetic::kNoNumber);
            return raise_empty(x87_arithmetic::kC1);
        }
        push_float(x);
        raise(status);
    }
    void show_float_state() {
        u32 tags = 0;
        for (unsigned i = 0; i < 8; ++i) {
            constexpr u32 kValid = 0, kZero = 1, kSpecial = 2, kEmpty = 3;
            const u16 is = x87_arithmetic::examine(float_register(i)) & ~x87_arithmetic::kC1;
            tags |= (is_empty(i) ? kEmpty : is == x87_arithmetic::kC2 ? kValid : is == x87_arithmetic::kC3 ? kZero : kSpecial) << (2 * ((top_ + i) & 7));
        }
        emu_->setReg(d_->tags, tags);
        emu_->setReg(d_->status, (emu_->reg(d_->status) & ~u64{0x3800}) | (top_ << 11));   // (the description keeps no top of stack: the registers move instead)
    }
    void take_float_state() {
        const u32 status = static_cast<u32>(emu_->reg(d_->status)), tags = static_cast<u32>(emu_->reg(d_->tags));
        top_ = (status >> 11) & 7;
        used_ = 0;
        for (unsigned i = 0; i < 8; ++i)
            if (((tags >> (2 * i)) & 3) != 3) used_ |= 1u << i;
        set_status(status);
    }

    // Memory of 2, 4, 8 or 10 bytes, the last as the processor goes there: eight and two.
    u64 float_read(const Operand& o, unsigned size) {
        u64 value = 0;
        if (!program_read(seg_[o.segment].base + o.offset, size, value)) throw Raise{-1, error_};
        return value;
    }
    Extended float_read_ten(const Operand& o) {
        Extended x{};
        Operand rest = o;
        rest.offset += 8;
        const u64 first = float_read(o, 8), last = float_read(rest, 2);
        std::memcpy(x.data(), &first, 8);
        std::memcpy(x.data() + 8, &last, 2);
        return x;
    }
    void float_write(const Operand& o, unsigned size, u64 value) {
        if (!program_write(seg_[o.segment].base + o.offset, size, value)) throw Raise{-1, error_};
    }
    void float_write_ten(const Operand& o, const Extended& x) {
        u64 first = 0, last = 0;
        std::memcpy(&first, x.data(), 8);
        std::memcpy(&last, x.data() + 8, 2);
        Operand rest = o;
        rest.offset += 8;
        float_write(o, 8, first);
        float_write(rest, 2, last);
    }

    // The instructions D8 to DF with their ModRM byte; false: the description's.
    bool floating(u8 op, u8 m, const Operand& o) {
        if (o.memory) return float_memory(op, field_, o);
        const unsigned field = field_, i = o.reg;
        switch (op) {
            case 0xD8: case 0xDC: case 0xDE:
                if (op == 0xDE && field == 3 && i != 1) return false;
                if (field == 2 || field == 3) {
                    compare_float(float_register(i), is_empty(i), false);
                    if (op == 0xDE || field == 3) pop_float();
                    if (op == 0xDE && field == 3) pop_float();   // FCOMPP
                    return true;
                }
                compute_float(field, {float_register(i), 0}, is_empty(i), op == 0xD8 ? 0 : i);
                if (op == 0xDE) pop_float();
                return true;
            case 0xD9: return float_single(m, i);
            case 0xDA: case 0xDB:
                if (field < 4) return move_float_if(field, op == 0xDA, i), true;
                if (op == 0xDA && m == 0xE9) {   // FUCOMPP
                    compare_float(float_register(1), is_empty(1), true);
                    pop_float();
                    pop_float();
                    return true;
                }
                if (op == 0xDB && (field == 5 || field == 6)) return compare_to_flags(i, field == 5), true;
                if (m == 0xE2) return set_status(static_cast<u32>(emu_->reg(d_->status)) & 0x7F00), true;   // FNCLEX
                if (m == 0xE3) {   // FNINIT
                    constexpr u32 kControl = 0x37F;
                    top_ = used_ = 0;
                    emu_->setReg(d_->control, kControl);
                    set_status(0);
                    return true;
                }
                return m == 0xE0 || m == 0xE1 || m == 0xE4;   // (FENI, FDISI and FSETPM of the 8087 and the 80287 do nothing)
            case 0xDD:
                if (field == 0) return used_ &= ~(1u << ((top_ + i) & 7)), true;   // FFREE
                if (field == 2 || field == 3) return store_register(i, field == 3), true;
                if (field != 4 && field != 5) return false;
                compare_float(float_register(i), is_empty(i), true);
                if (field == 5) pop_float();
                return true;
            default:   // DF
                if (field == 0) {   // FFREEP
                    used_ &= ~(1u << ((top_ + i) & 7));
                    pop_float();
                    return true;
                }
                if (m == 0xE0) return set_reg(0, 2, float_status()), true;   // FNSTSW AX
                if (field != 5 && field != 6) return false;
                compare_to_flags(i, field == 5);
                pop_float();
                return true;
        }
    }
    u32 float_status() const { return (static_cast<u32>(emu_->reg(d_->status)) & ~0x3800u) | (top_ << 11); }
    u16 float_control() const { return static_cast<u16>(emu_->reg(d_->control)); }
    // `to` = ST0 and `other` by the instruction's reg field: + * (two comparisons) ST0-other other-ST0 ST0/other other/ST0
    void compute_float(unsigned field, const x87_arithmetic::Result& other, bool is_other_empty, unsigned to) {
        namespace fp = x87_arithmetic;
        if (is_empty(0) || is_other_empty) {
            set_float_register_used(to, fp::kNoNumber);
            return raise_empty();
        }
        const Extended first = float_register(0);
        const u16 control = float_control();
        const fp::Result made = field == 0   ? fp::add(first, other.value, control)
                                : field == 1 ? fp::multiply(first, other.value, control)
                                : field == 4 ? fp::subtract(first, other.value, control)
                                : field == 5 ? fp::subtract(other.value, first, control)
                                : field == 6 ? fp::divide(first, other.value, control)
                                             : fp::divide(other.value, first, control);
        const fp::Result r = fp::with_operand(made, first, other);
        set_float_register(to, r.value);
        raise(r.status);
    }
    static constexpr u32 kCompared = x87_arithmetic::kC0 | x87_arithmetic::kC2 | x87_arithmetic::kC3;
    void compare_float(const Extended& other, bool is_other_empty, bool is_quiet, u16 operand_status = 0) {
        if (is_empty(0) || is_other_empty) return raise_empty(kCompared, kCompared);
        const u16 is = x87_arithmetic::compare(float_register(0), other, is_quiet);
        raise(is | ((is & kCompared) == kCompared ? 0u : operand_status), kCompared);
    }
    void compare_to_flags(unsigned i, bool is_quiet) {   // FCOMI, FUCOMI
        u32 is = kCompared;
        if (is_empty(0) || is_empty(i)) {
            raise_empty();
        } else {
            is = x87_arithmetic::compare(float_register(0), float_register(i), is_quiet);
            raise(is & ~kCompared);
        }
        constexpr u32 kCarry = 1, kParity = 4, kZero = 0x40, kChanged = 0x8D5;   // (OF, SF and AF are cleared)
        set_flags((flags() & ~kChanged) | ((is & x87_arithmetic::kC0) != 0 ? kCarry : 0) | ((is & x87_arithmetic::kC2) != 0 ? kParity : 0) | ((is & x87_arithmetic::kC3) != 0 ? kZero : 0));
    }
    void move_float_if(unsigned field, bool when, unsigned i) {   // FCMOV: below, equal, below or equal, unordered, and their opposites
        constexpr u32 kTested[4] = {1, 0x40, 0x41, 4};
        if (is_empty(0) || is_empty(i)) {
            set_float_register_used(0, x87_arithmetic::kNoNumber);
            return raise_empty();
        }
        if (((flags() & kTested[field]) != 0) == when) set_float_register(0, float_register(i));
        raise(0);
    }
    void store_register(unsigned i, bool pops) {   // FST, FSTP
        const bool is_nothing = is_empty(0);
        set_float_register_used(i, is_nothing ? x87_arithmetic::kNoNumber : float_register(0));
        is_nothing ? raise_empty() : raise(0);
        if (pops) pop_float();
    }
    bool float_single(u8 m, unsigned i) {   // D9 with a register
        namespace fp = x87_arithmetic;
        const auto replace = [&](const fp::Result& r) {
            set_float_register(0, r.value);
            raise(r.status);
        };
        switch (field_) {
            case 0:
                if (is_empty(i)) {
                    push_float(fp::kNoNumber);
                    raise_empty();
                } else {
                    load_float(float_register(i));
                }
                return true;
            case 1: {   // FXCH
                const bool is_nothing = is_empty(0) || is_empty(i);
                const Extended first = is_empty(0) ? fp::kNoNumber : float_register(0), other = is_empty(i) ? fp::kNoNumber : float_register(i);
                set_float_register_used(0, other);
                set_float_register_used(i, first);
                is_nothing ? raise_empty() : raise(0);
                return true;
            }
            case 2: return m == 0xD0;   // FNOP
            case 3: return store_register(i, true), true;
            case 5:
                if (m == 0xEF) return false;
                return load_float(fp::constant(static_cast<fp::Constant>(m - 0xE8), float_control())), true;
            default: break;
        }
        if (m == 0xF6 || m == 0xF7) {   // FDECSTP, FINCSTP: the stack turns
            const bool is_up = m == 0xF7;
            std::array<Extended, 8> all;
            for (unsigned k = 0; k < 8; ++k) all[k] = float_register(k);
            for (unsigned k = 0; k < 8; ++k) set_float_register(k, all[(k + (is_up ? 1 : 7)) & 7]);
            top_ = (top_ + (is_up ? 1 : 7)) & 7;
            return raise(0), true;
        }
        if (m == 0xE5) {   // FXAM
            const u16 is = fp::examine(float_register(0));
            return raise(is_empty(0) ? (is & fp::kC1) | fp::kC3 | fp::kC0 : is, kCompared), true;
        }
        if (m == 0xE4) return compare_float(Extended{}, false, false), true;   // FTST
        if (m != 0xE0 && m != 0xE1 && m != 0xF4 && m != 0xFA && m != 0xFC) return false;
        if (is_empty(0)) {
            set_float_register_used(0, fp::kNoNumber);
            if (m == 0xF4) push_float(fp::kNoNumber);
            return raise_empty(), true;
        }
        Extended x = float_register(0);
        switch (m) {
            case 0xE0: case 0xE1:   // FCHS, FABS
                x[9] = static_cast<u8>(m == 0xE0 ? x[9] ^ 0x80 : x[9] & 0x7F);
                replace({x, 0});
                break;
            case 0xF4: {   // FXTRACT
                const fp::Parts parts = fp::parts_of(x);
                set_float_register(0, parts.exponent);
                load_float(parts.significand, parts.status);
                break;
            }
            case 0xFA: replace(fp::square_root(x, float_control())); break;
            default: replace(fp::round_to_whole(x, float_control()));
        }
        return true;
    }
    static constexpr u16 kCut = 0xC00;   // the control word's rounding: off
    bool float_memory(u8 op, unsigned field, const Operand& o) {
        namespace fp = x87_arithmetic;
        const u16 control = float_control();
        if (op == 0xD8 || op == 0xDA || op == 0xDC || op == 0xDE) {   // ST0 and a number of the memory
            const u64 bits = float_read(o, op == 0xDC ? 8 : op == 0xDE ? 2 : 4);
            const fp::Result other = op == 0xD8   ? fp::operand_of_single(static_cast<u32>(bits))
                                     : op == 0xDC ? fp::operand_of_double(bits)
                                     : op == 0xDA ? fp::Result{fp::of_whole(static_cast<std::int32_t>(bits)), 0}
                                                  : fp::Result{fp::of_whole(static_cast<std::int16_t>(bits)), 0};
            if (field != 2 && field != 3) return compute_float(field, other, false, 0), true;
            compare_float(other.value, false, false, other.status);
            if (field == 3) pop_float();
            return true;
        }
        const bool is_nothing = is_empty(0);
        const auto store = [&](unsigned size, const auto& made, u64 instead, bool pops) {
            const fp::Stored s = is_nothing ? fp::Stored{instead, fp::kInvalid | fp::kStackFault} : made(float_register(0));
            float_write(o, size, s.bits);
            raise(s.status);
            if (pops) pop_float();
            return true;
        };
        const auto store_whole = [&](unsigned size, bool is_cut, bool pops) {
            return store(size, [&](const Extended& x) { return fp::to_whole(x, size, static_cast<u16>(is_cut ? control | kCut : control)); }, u64{1} << (8 * size - 1), pops);
        };
        constexpr u32 kSingleNone = 0xFFC00000;
        constexpr u64 kDoubleNone = 0xFFF8000000000000;
        const auto load = [&](const fp::Result& operand) {
            const fp::Result r = fp::loaded(operand);
            return load_float(r.value, r.status), true;
        };
        switch (op) {
            case 0xD9:
                if (field == 0) return load(fp::operand_of_single(static_cast<u32>(float_read(o, 4))));
                if (field == 2 || field == 3) return store(4, [&](const Extended& x) { return fp::to_single(x, control); }, kSingleNone, field == 3);
                if (field == 5) {   // FLDCW (one bit is always set, and some never are)
                    emu_->setReg(d_->control, (float_read(o, 2) & 0x1F3F) | 0x40);
                    return set_status(static_cast<u32>(emu_->reg(d_->status))), true;
                }
                return field == 7 ? (float_write(o, 2, control), true) : false;
            case 0xDB:
                if (field == 0) return load({fp::of_whole(static_cast<std::int32_t>(float_read(o, 4))), 0});
                if (field >= 1 && field <= 3) return store_whole(4, field == 1, field != 2);
                if (field == 5) return load_float(float_read_ten(o)), true;
                if (field != 7) return false;
                float_write_ten(o, is_nothing ? fp::kNoNumber : float_register(0));
                is_nothing ? raise_empty() : raise(0);
                return pop_float(), true;
            case 0xDD:
                if (field == 0) return load(fp::operand_of_double(float_read(o, 8)));
                if (field == 1) return store_whole(8, true, true);
                if (field == 2 || field == 3) return store(8, [&](const Extended& x) { return fp::to_double(x, control); }, kDoubleNone, field == 3);
                return field == 7 ? (float_write(o, 2, float_status()), true) : false;
            default:   // DF
                if (field == 0) return load({fp::of_whole(static_cast<std::int16_t>(float_read(o, 2))), 0});
                if (field >= 1 && field <= 3) return store_whole(2, field == 1, field != 2);
                if (field == 4) return load_float(fp::of_decimal(float_read_ten(o))), true;
                if (field == 5) return load({fp::of_whole(static_cast<std::int64_t>(float_read(o, 8))), 0});
                if (field == 7) return store_whole(8, false, true);
                const fp::Result r = is_nothing ? fp::Result{fp::kNoNumber, fp::kInvalid | fp::kStackFault} : fp::to_decimal(float_register(0), control);
                float_write_ten(o, r.value);
                raise(r.status);
                return pop_float(), true;
        }
    }
    bool harmless(const std::string& name) {
        for (const std::string_view known : {"LOCK", "UNLOCK", "XACQUIRE", "XRELEASE", "pause", "mfence", "lfence", "sfence", "clflush", "clflushopt", "clwb", "cldemote"})
            if (name == known) return true;
        if (name.starts_with("prefetch")) return true;
        unserved_ = true;
        return false;
    }
    const bool sixteen_;   // opened as the 16-bit machine: starts in real mode, and is told where to start as CS * 16 + IP
    bool protected_;       // CR0's bit 0: a selector names a descriptor
    unsigned level_ = 0;   // the privilege level
    std::unique_ptr<Description> d_;
    sl::Emulator* emu_ = nullptr;
    std::vector<Region> regions_;
    std::size_t last_region_ = 0;
    bool hosted_ = false;   // some of it is the caller's
    Segment seg_[6];
    Table gdt_, ldt_, idt_, task_;
    u32 control_ = 0x10;   // CR0
    u32 eip_ = 0;
    u32 top_ = 0, used_ = 0;   // the x87's stack
    int code_big_ = -1;

    Hooks hooks_, on_code_, on_block_, on_read_, on_write_, on_interrupt_, on_instruction_, on_unmapped_;
    uc_hook last_hook_ = 0;
    std::unordered_map<u64, u32> blocks_;
    std::unordered_set<u64> code_pages_;
    u64 last_code_page_ = ~u64{0};

    bool stop_ = false, moved_ = false, block_ends_ = false, halted_ = false, far_ = false;
    // the instruction being run
    std::array<u8, 24> code_{};
    u32 at_ = 0;
    unsigned operand_ = 4, address_ = 4;
    int override_ = -1;
    u8 repeat_ = 0;
    bool lock_ = false;
    unsigned field_ = 0;
    u32 popped_ = 0;
    int operand_segment_ = kDs;
    bool fault_ = false, unserved_ = false;
    uc_err error_ = UC_ERR_OK;
    struct Access {
        u32 address;
        unsigned size;
        u64 old;
    };
    std::array<Access, 64> journal_{};
    std::size_t journal_size_ = 0;
    std::array<Access, 16> read_{};
    unsigned reads_ = 0;
};

// The general registers by Unicorn's number: which, how many bytes, and whether the high half of the word.
struct General {
    int id;
    unsigned index, size;
};
constexpr General kGeneral[] = {
    {UC_X86_REG_EAX, 0, 4}, {UC_X86_REG_ECX, 1, 4}, {UC_X86_REG_EDX, 2, 4}, {UC_X86_REG_EBX, 3, 4}, {UC_X86_REG_ESP, 4, 4}, {UC_X86_REG_EBP, 5, 4}, {UC_X86_REG_ESI, 6, 4}, {UC_X86_REG_EDI, 7, 4},
    {UC_X86_REG_AX, 0, 2},  {UC_X86_REG_CX, 1, 2},  {UC_X86_REG_DX, 2, 2},  {UC_X86_REG_BX, 3, 2},  {UC_X86_REG_SP, 4, 2},  {UC_X86_REG_BP, 5, 2},  {UC_X86_REG_SI, 6, 2},  {UC_X86_REG_DI, 7, 2},
    {UC_X86_REG_AL, 0, 1},  {UC_X86_REG_CL, 1, 1},  {UC_X86_REG_DL, 2, 1},  {UC_X86_REG_BL, 3, 1},  {UC_X86_REG_AH, 4, 1},  {UC_X86_REG_CH, 5, 1},  {UC_X86_REG_DH, 6, 1},  {UC_X86_REG_BH, 7, 1},
};
int segment_of(int id) {
    switch (id) {
        case UC_X86_REG_ES: return kEs;
        case UC_X86_REG_CS: return kCs;
        case UC_X86_REG_SS: return kSs;
        case UC_X86_REG_DS: return kDs;
        case UC_X86_REG_FS: return kFs;
        case UC_X86_REG_GS: return kGs;
        default: return -1;
    }
}

uc_err Machine::reg_read(int id, void* out) {
    const auto give = [&](u32 v, unsigned size) {
        std::memcpy(out, &v, size);
        return UC_ERR_OK;
    };
    for (const General& g : kGeneral)
        if (g.id == id) return give(reg(g.index, g.size), g.size);
    if (const int s = segment_of(id); s >= 0) return give(seg_[s].selector, 2);
    if (id >= UC_X86_REG_XMM0 && id <= UC_X86_REG_XMM7) {
        emu_->read(emu_->regRef("XMM" + std::to_string(id - UC_X86_REG_XMM0)).offset, static_cast<u8*>(out), 16, "register");
        return UC_ERR_OK;
    }
    const auto float_register = [&](int i, std::size_t size) {
        emu_->read(emu_->regRef("ST" + std::to_string(i)).offset, static_cast<u8*>(out), size, "register");
        return UC_ERR_OK;
    };
    if (id >= UC_X86_REG_ST0 && id <= UC_X86_REG_ST7) return float_register(id - UC_X86_REG_ST0, 10);
    if (id >= UC_X86_REG_FP0 && id <= UC_X86_REG_FP7) return float_register((id - UC_X86_REG_FP0 - static_cast<int>(top_)) & 7, 10);
    if (id >= UC_X86_REG_MM0 && id <= UC_X86_REG_MM7) return float_register(id - UC_X86_REG_MM0, 8);
    switch (id) {
        case UC_X86_REG_EIP: return give(eip_, 4);
        case UC_X86_REG_IP: return give(eip_, 2);
        case UC_X86_REG_EFLAGS: return give(flags(), 4);
        case UC_X86_REG_FPSW: return give((static_cast<u32>(emu_->reg(d_->status)) & ~0x3800u) | (top_ << 11), 2);
        case UC_X86_REG_FPCW: return give(static_cast<u32>(emu_->reg(d_->control)), 2);
        case UC_X86_REG_FPTAG: {
            u32 tags = 0;
            for (unsigned i = 0; i < 8; ++i) tags |= ((used_ >> i) & 1) != 0 ? 0 : 3u << (2 * i);
            return give(tags, 2);
        }
        case UC_X86_REG_MXCSR: return give(static_cast<u32>(emu_->reg(d_->mxcsr)), 4);
        case UC_X86_REG_FS_BASE: return give(seg_[kFs].base, 4);
        case UC_X86_REG_GS_BASE: return give(seg_[kGs].base, 4);
        case UC_X86_REG_CR0: return give(control_, 4);
        case UC_X86_REG_GDTR: case UC_X86_REG_LDTR: case UC_X86_REG_IDTR: case UC_X86_REG_TR: {
            const Table& t = id == UC_X86_REG_GDTR ? gdt_ : id == UC_X86_REG_LDTR ? ldt_ : id == UC_X86_REG_IDTR ? idt_ : task_;
            uc_x86_mmr m{};
            m.selector = t.selector;
            m.base = t.base;
            m.limit = t.limit;
            m.flags = t.flags;
            std::memcpy(out, &m, sizeof m);
            return UC_ERR_OK;
        }
        default: return UC_ERR_ARG;
    }
}

uc_err Machine::reg_write(int id, const void* value) {
    const auto take = [&](unsigned size) {
        u32 v = 0;
        std::memcpy(&v, value, size);
        return v;
    };
    for (const General& g : kGeneral)
        if (g.id == id) return set_reg(g.index, g.size, take(g.size)), UC_ERR_OK;
    if (const int s = segment_of(id); s >= 0) {
        try {
            load_segment(s, static_cast<u16>(take(2)), false);
        } catch (const Raise&) {
            return UC_ERR_EXCEPTION;
        }
        return UC_ERR_OK;
    }
    if (id >= UC_X86_REG_XMM0 && id <= UC_X86_REG_XMM7) {
        emu_->write(emu_->regRef("XMM" + std::to_string(id - UC_X86_REG_XMM0)).offset, static_cast<const u8*>(value), 16, "register");
        return UC_ERR_OK;
    }
    if (id >= UC_X86_REG_ST0 && id <= UC_X86_REG_ST7) {
        Extended x{};
        std::memcpy(x.data(), value, x.size());
        set_float_register_used(static_cast<unsigned>(id - UC_X86_REG_ST0), x);
        return UC_ERR_OK;
    }
    switch (id) {
        case UC_X86_REG_EIP: set_eip(take(4)); return UC_ERR_OK;
        case UC_X86_REG_IP: set_eip(take(2)); return UC_ERR_OK;
        case UC_X86_REG_EFLAGS: set_flags(take(4)); return UC_ERR_OK;
        case UC_X86_REG_FPSW: {
            const u32 v = take(2);
            emu_->setReg(d_->status, v);
            top_ = (v >> 11) & 7;
            return UC_ERR_OK;
        }
        case UC_X86_REG_FPCW: emu_->setReg(d_->control, take(2)); return UC_ERR_OK;
        case UC_X86_REG_FPTAG: {
            const u32 tags = take(2);
            used_ = 0;
            for (unsigned i = 0; i < 8; ++i)
                if (((tags >> (2 * i)) & 3) != 3) used_ |= 1u << i;
            return UC_ERR_OK;
        }
        case UC_X86_REG_MXCSR: emu_->setReg(d_->mxcsr, take(4)); return UC_ERR_OK;
        case UC_X86_REG_FS_BASE: seg_[kFs].base = take(4); return UC_ERR_OK;
        case UC_X86_REG_GS_BASE: seg_[kGs].base = take(4); return UC_ERR_OK;
        case UC_X86_REG_CR0: set_control(take(4)); return UC_ERR_OK;
        case UC_X86_REG_GDTR: case UC_X86_REG_LDTR: case UC_X86_REG_IDTR: case UC_X86_REG_TR: {
            uc_x86_mmr m{};
            std::memcpy(&m, value, sizeof m);
            (id == UC_X86_REG_GDTR ? gdt_ : id == UC_X86_REG_LDTR ? ldt_ : id == UC_X86_REG_IDTR ? idt_ : task_) = {static_cast<u32>(m.base), m.limit, m.selector, m.flags};
            return UC_ERR_OK;
        }
        default: return UC_ERR_ARG;
    }
}

}  // namespace

std::unique_ptr<Engine> open_machine(int bits) { return std::make_unique<Machine>(bits); }

}  // namespace cb::emulate::own_x86
