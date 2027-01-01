#include "build/codegen32/schedule.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "build/codegen32/flow.hpp"
#include "build/codegen32/tidy.hpp"

namespace cb::build::codegen32 {

namespace {

constexpr std::size_t kLongest = 60;        // instructions ordered together
constexpr int kLookedAt = 5;                // instructions looked at beyond the next one, and the most to choose from
constexpr int kNone = -1, kEmpty = -2;      // no instruction; a second place kept empty

// What an instruction needs and changes, the stack pointer too.
struct Footprint {
    RegSet reads = 0, writes = 0;
    const Operand* address = nullptr;       // its memory operand; that of Lea too
    bool memory = false, stores = false, call = false, stack = false;      // stack: Push, Pop
    bool writes_flags = false, reads_flags = false;
};

// In which place of a pair an instruction can be.
enum class Pairs : std::uint8_t { Never = 0, First = 1, Second = 2, Both = 3 };

// What has to be done to an operand when two instructions change places. It is not needed when `still` turns out to stay the first.
struct Change {
    int item = kNone, still = kNone;
    bool first = false;             // of the first operand
    std::int32_t by = 0;            // added to its displacement
    Reg from = kNoReg;              // this register in it becomes `to`: another register, or what Lea put together
    Operand to;
};

struct Item {
    Ins ins;
    bool flags_matter = false;      // it reads the flags, or writes those that are read
    bool last = false;              // nothing goes to its other side
    bool paired = false, second = false;
    int moves = 0;
};

// An instruction that may be the next.
struct Ready {
    int item = kNone;
    std::vector<Change> changes;
    Pairs pairs = Pairs::Never;
    bool prefix = false, waits = false, waits_for_prefix = false;
    int key = 0;
    bool stalls() const { return waits || waits_for_prefix; }
};

struct Cycle {
    int first = kNone, second = kNone;
};

bool is_reg(const Operand& o, Reg r) { return o.is_register() && o.reg == r; }
bool names(const Operand& o, Reg r) { return is_reg(o, r) || (o.is_memory() && (o.base == r || o.index == r)); }
// (where a local's address has a register of its own it is the index)
Reg base_of(const Operand& o, bool framed) { return o.local >= 0 && (o.base == kNoReg || o.scale == 1) ? (framed ? EBP : ESP) : o.base; }
Reg index_of(const Operand& o) { return o.local >= 0 && o.base != kNoReg && o.scale == 1 ? o.base : o.index; }
const Operand* address_in(const Ins& i) { return i.a.is_memory() ? &i.a : i.b.is_memory() ? &i.b : nullptr; }
bool moves_stack(const Ins& i) { return i.op == Mop::Push || i.op == Mop::Pop; }
bool is_call(const Ins& i) { return i.op == Mop::Call || i.op == Mop::CallThrough; }
bool ends_region(const Ins& i) { return i.op == Mop::Label || i.op == Mop::Raw || i.op == Mop::Float || ends_block(i.op); }      // (what bytes do is not told in full)

Footprint footprint_of(const Ins& i, const Unit& u) {
    Footprint f;
    const Effects e = effects_of(i);
    for (const Reg r : e.reads) f.reads |= bit(r);
    for (const Reg r : e.writes) f.writes |= bit(r);
    f.call = is_call(i);
    f.stack = moves_stack(i);
    f.writes_flags = e.writes_flags;
    f.reads_flags = e.reads_flags;
    f.address = address_in(i);
    f.memory = f.address != nullptr && i.op != Mop::Lea;
    f.stores = f.memory && f.address == &i.a && writes_first(i);
    if (f.address != nullptr && f.address->local >= 0) {      // (what is in the frame is there as long as ESP is below it)
        if (u.framed) f.reads |= bit(EBP);
        if (!u.framed || !u.slots[static_cast<std::size_t>(f.address->local)].parameter) f.reads |= bit(ESP);
    }
    if (f.call || f.stack || i.op == Mop::Return || i.op == Mop::MakeFrame || i.op == Mop::DropFrame) {
        f.reads |= bit(ESP);
        f.writes |= bit(ESP);
    }
    if (i.op == Mop::MakeFrame || i.op == Mop::DropFrame) {
        f.reads |= bit(EBP);
        f.writes |= bit(EBP);
    }
    return f;
}

int cycles(const Ins& i) {
    if (i.op == Mop::Imul) return 13;
    if (i.op == Mop::Div || i.op == Mop::Idiv) return 30;
    if (i.op == Mop::Mov || i.op == Mop::Lea) return 1;
    if (i.op == Mop::MovZero || i.op == Mop::MovSign) return 3;
    if (moves_stack(i)) return i.a.is_memory() ? 2 : 1;
    if (i.a.is_memory()) return writes_first(i) ? 3 : 2;
    return i.b.is_memory() ? 2 : 1;
}
bool has_prefix(const Ins& i) { return i.size == 2 || i.op == Mop::MovZero || i.op == Mop::MovSign || (i.op == Mop::Imul && !i.c.is_immediate()); }

Pairs pairs_of(const Ins& i) {
    if (i.b.is_immediate() && i.a.is_memory()) {
        const Operand& m = i.a;
        if (m.value != 0 || m.symbol != 0 || m.local >= 0 || (m.index != kNoReg && (m.base == kNoReg || m.base == EBP))) return Pairs::Never;      // (a number and a displacement)
    }
    switch (i.op) {
    case Mop::Mov: case Mop::Lea: case Mop::Inc: case Mop::Dec: case Mop::Add: case Mop::Sub: case Mop::And: case Mop::Or: case Mop::Xor: case Mop::Cmp: case Mop::ZeroEdx: break;
    case Mop::Push: case Mop::Pop:
        if (i.a.is_memory()) return Pairs::Never;
        break;
    case Mop::Call: case Mop::CallThrough: case Mop::Jump: case Mop::JumpIf: case Mop::JumpTable: return Pairs::Second;
    case Mop::Shl: case Mop::Shr: case Mop::Sar: case Mop::Rol: case Mop::Ror: return i.b.is_immediate() ? Pairs::First : Pairs::Never;
    case Mop::Adc: case Mop::Sbb: return Pairs::First;
    case Mop::Test:
        if (i.a.is_memory() || (i.b.is_immediate() && i.a.reg != EAX)) return Pairs::Never;
        break;
    default: return Pairs::Never;
    }
    return has_prefix(i) ? Pairs::First : Pairs::Both;
}

class Region {
public:
    // `flags_wanted`: what comes behind the region looks at the flags it leaves (two ends that share the instructions behind a comparison).
    Region(Unit& u, std::vector<Item>& items, bool flags_wanted) : u_(u), items_(items), flags_wanted_(flags_wanted) {
        for (std::size_t i = 0; i < items_.size(); ++i) left_.push_back(static_cast<int>(i));
    }

    std::vector<Ins> run() {
        mark_flags();
        while (!left_.empty()) {
            const int next = left_.front();
            if (item(next).last) {
                begin_cycle();
                now().first = next;
                put(next);
                std::erase_if(ready_, [&](const Ready& r) { return r.item == next; });
                continue;
            }
            gather();
            choose();
        }
        std::vector<Ins> code;
        for (const int i : done_) code.push_back(item(i).ins);
        return code;
    }

private:
    enum class Way { Down, Up };
    struct Choice {
        int first = kNone, second = kNone;      // places in ready_
        bool completes = false;                 // it goes beside the instruction chosen last
        bool alone = false;                     // another could have been beside it
    };

    Item& item(int i) { return items_[static_cast<std::size_t>(i)]; }
    const Item& item(int i) const { return items_[static_cast<std::size_t>(i)]; }
    Cycle& now() { return cycle_[0]; }
    const Cycle& now() const { return cycle_[0]; }
    bool open() const { return cycle_[0].second == kNone || cycle_[0].second == kEmpty; }

    void mark_flags() {
        bool live = flags_wanted_;
        for (std::size_t i = items_.size(); i-- > 0;) {
            const Footprint f = footprint_of(items_[i].ins, u_);
            if (live && f.writes_flags) {
                items_[i].flags_matter = true;
                live = false;
            }
            if (f.reads_flags) {
                items_[i].flags_matter = true;
                live = true;
            }
        }
    }

    // --- what depends on what ---

    // The registers that the changes waiting for an instruction will make it read.
    RegSet will_read(int i) const {
        RegSet all = 0;
        for (const Ready& r : ready_)
            if (r.item == i) all |= will_read(r.changes);
        return all;
    }
    static RegSet will_read(const std::vector<Change>& changes) {
        RegSet all = 0;
        for (const Change& c : changes) {
            if (c.to.is_register()) all |= bit(c.to.reg);
            if (c.to.base != kNoReg) all |= bit(c.to.base);
            if (c.to.index != kNoReg) all |= bit(c.to.index);
        }
        return all;
    }
    bool same_memory(const Ins& x, const Footprint& fx, const Ins& y, const Footprint& fy) const {
        if ((fx.call && fy.address != nullptr && y.op != Mop::Lea) || (fy.call && fx.address != nullptr && x.op != Mop::Lea)) return true;
        if (u_.loads_may_fault && ((fx.stores && may_fault(y)) || (fy.stores && may_fault(x)))) return true;
        if (!fx.memory || !fy.memory) return false;
        if (fx.address->is_volatile && fy.address->is_volatile) return true;
        return (fx.stores || fy.stores) && may_overlap(u_, *fx.address, x.size, *fy.address, y.size);
    }
    static bool share_flags(const Item& x, const Footprint& fx, const Item& y, const Footprint& fy) { return (x.flags_matter && fy.writes_flags) || (y.flags_matter && fx.writes_flags); }
    // A pointer may be to a local: what is read through it is not to leave the frame.
    bool leaves_frame(const Ins& x, const Ins& y) const {
        const auto moves = [](const Ins& i) { return !moves_stack(i) && is_reg(i.a, ESP) && writes_first(i); };
        const auto through_pointer = [](const Ins& i) {
            const Operand* m = address_in(i);
            return m != nullptr && i.op != Mop::Lea && m->local < 0 && (m->base != kNoReg || m->index != kNoReg);
        };
        if (!(moves(x) && through_pointer(y)) && !(moves(y) && through_pointer(x))) return false;
        return std::ranges::any_of(u_.slots, [](const Slot& s) { return !s.parameter && s.is_array; });
    }
    // Whether `y`, which comes after `x`, has to.
    bool depends(int x, int y) const {
        const Item &a = item(x), &b = item(y);
        const Footprint f = footprint_of(a.ins, u_), g = footprint_of(b.ins, u_);
        return share_flags(a, f, b, g) || (f.writes & g.writes) != 0 || (g.reads & f.writes) != 0 || (f.reads & g.writes) != 0 || (will_read(y) & f.writes) != 0 || (will_read(x) & g.writes) != 0
               || same_memory(a.ins, f, b.ins, g) || leaves_frame(a.ins, b.ins);
    }
    // Whether the only thing between them is that `y` writes a register that `x` reads: begun together, `x` still has the old value.
    bool only_overwrites(int x, int y) const {
        const Ins &a = item(x).ins, &b = item(y).ins;
        const Footprint f = footprint_of(a, u_), g = footprint_of(b, u_);
        if (a.a.kind == Operand::Kind::None || b.a.kind == Operand::Kind::None) return false;
        if ((g.reads & f.writes) != 0 || (f.reads & g.writes) == 0 || (f.writes & g.writes) != 0) return false;
        if (a.b.kind == Operand::Kind::None || b.b.kind == Operand::Kind::None) return true;
        if (!b.a.is_register()) return false;
        if (!b.b.is_memory()) return true;
        return !(a.a.is_register() && (names(b.b, a.a.reg) || (will_read(y) & bit(a.a.reg)) != 0));
    }
    bool nothing_to_do(int x, int y) const {      // (both of registers only)
        const Ins &a = item(x).ins, &b = item(y).ins;
        const Footprint f = footprint_of(a, u_), g = footprint_of(b, u_);
        if (a.a.kind == Operand::Kind::None || b.a.kind == Operand::Kind::None || ((g.reads | g.writes) & f.writes) != 0) return false;
        return f.address == nullptr && g.address == nullptr;
    }
    // Whether `i` makes an address of a register that `before` writes.
    bool waits_for(int i, int before) const {
        if (before < 0 || is_call(item(before).ins)) return false;
        const Ins& b = item(before).ins;
        const RegSet written = footprint_of(b, u_).writes;
        if (written == 0) return false;
        const Ins& x = item(i).ins;
        if (moves_stack(x) && (written & bit(ESP)) != 0 && !moves_stack(b)) return true;
        const Operand* m = address_in(x);
        if (m == nullptr) return false;
        const Reg base = base_of(*m, u_.framed), index = index_of(*m);
        if (base != kNoReg && (written & bit(base)) != 0) return !moves_stack(b);
        return (index != kNoReg && (written & bit(index)) != 0) || (will_read(i) & written) != 0;
    }
    bool waits_for(int i, const Cycle& c) const { return waits_for(i, c.first) || waits_for(i, c.second); }

    // --- operands changed so that two instructions can change places ---

    // `reader` has a register in its address to which `adder` adds a number: what the displacement changes by when `reader` comes on the other side.
    std::optional<std::int32_t> moved_along(const Ins& reader, const Ins& adder, bool now_after) const {
        const Operand* m = address_in(reader);
        if (m == nullptr) return std::nullopt;
        if (u_.framed && adder.op == Mop::Mov && is_reg(adder.a, EBP)) {      // (before EBP is set a parameter is found from ESP)
            if (now_after || m->local < 0 || !u_.slots[static_cast<std::size_t>(m->local)].parameter || moves_stack(reader) || is_call(reader)) return std::nullopt;
            return 0;
        }
        if (adder.op == Mop::Push || is_reg(adder.a, ESP)) {
            if (is_reg(reader.b, ESP)) return std::nullopt;      // (the address of an argument that is made in its place)
            if (adder.op != Mop::Push && ((adder.op != Mop::Add && adder.op != Mop::Sub) || !adder.b.is_number())) return std::nullopt;
            if (m->local < 0 || moves_stack(reader) || is_call(reader)) return std::nullopt;
            // (what is below the stack's end is no longer the function's own)
            if (adder.op == (now_after ? Mop::Add : Mop::Sub) && !u_.slots[static_cast<std::size_t>(m->local)].parameter) return std::nullopt;
            return 0;       // (the place is worked out later)
        }
        if (!adder.a.is_register() || adder.size != 4 || m->local >= 0) return std::nullopt;
        const Reg r = adder.a.reg;
        std::int64_t by = 0;
        switch (adder.op) {
        case Mop::Inc: by = 1; break;
        case Mop::Dec: by = -1; break;
        case Mop::Add: case Mop::Sub:
            if (!adder.b.is_number()) return std::nullopt;
            by = adder.op == Mop::Add ? adder.b.value : -std::int64_t{adder.b.value};
            break;
        case Mop::Lea:
            if (adder.b.base != r || adder.b.index != kNoReg || adder.b.symbol != 0 || adder.b.local >= 0) return std::nullopt;
            by = adder.b.value;
            break;
        default: return std::nullopt;
        }
        if (is_reg(reader.a, r) || is_reg(reader.b, r)) return std::nullopt;
        if (m->value == 0 && m->symbol == 0) return std::nullopt;      // (it would be longer)
        if (now_after) by = -by;
        by = (m->base == r ? by : 0) + (m->index == r ? by * m->scale : 0);
        if (by == 0) return std::nullopt;
        if (m->value + by > INT32_MAX || m->value + by < INT32_MIN) return std::nullopt;
        return static_cast<std::int32_t>(by);
    }

    // `reader` uses a register that `copy` made from another, or by Lea: which operand can be made of what `copy` was made of instead. `stays`: `copy` is still done
    // before it, so that one operand may be changed and another not.
    std::optional<Change> without_copy(const Ins& reader, const Ins& copy, bool stays) const {
        if ((copy.op != Mop::Mov && copy.op != Mop::Lea) || !copy.a.is_register() || copy.size != 4) return std::nullopt;
        if (copy.op == Mop::Mov && !copy.b.is_register()) return std::nullopt;
        const Reg r = copy.a.reg;
        const bool two = reader.b.kind != Operand::Kind::None;
        bool first = false;
        if (names(reader.a, r)) {
            if (reader.a.is_register() && writes_first(reader)) {
                if (!stays) return std::nullopt;
            } else if (two && names(reader.b, r)) {
                if (!stays) return std::nullopt;
                first = reader.a.is_memory();
            } else first = true;
        }
        if (!first && (!two || !names(reader.b, r))) return std::nullopt;
        const Operand& to = first ? reader.a : reader.b;
        const Change change{kNone, kNone, first, 0, r, copy.b};
        if (copy.op == Mop::Lea) {
            const Operand& from = copy.b;
            if (!to.is_memory() || (two && reader.b.is_immediate()) || (to.value == 0 && to.symbol == 0) || to.local >= 0) return std::nullopt;
            if (from.index != kNoReg || (from.symbol != 0 && to.symbol != 0) || (from.base == kNoReg) == (from.local < 0) || to.index == r) return std::nullopt;
            return change;
        }
        const Reg s = copy.b.reg;
        if (s == ESP && r != EBP) return std::nullopt;      // (ESP may have moved since)
        if (to.is_register()) {
            if (is_shift(reader.op) || reader.op == Mop::Div || reader.op == Mop::Idiv || reader.op == Mop::MovZero || reader.op == Mop::MovSign
                || to.high || (reader.size == 1 && (kWithBytes & bit(s)) == 0)) return std::nullopt;
        }
        return change;
    }
    static void apply(Ins& i, const Change& c) {
        Operand& o = c.first ? i.a : i.b;
        if (c.from == kNoReg) {
            o.value += c.by;
        } else if (c.to.is_register()) {
            for (Reg* r : {&o.reg, &o.base, &o.index})
                if (*r == c.from) *r = c.to.reg;
        } else {
            o.base = c.to.base;
            o.local = c.to.local;
            o.value += c.to.value;
            if (c.to.symbol != 0) o.symbol = c.to.symbol;
        }
    }
    static Operand& address_of(Ins& i) { return i.a.is_memory() ? i.a : i.b; }

    // Whether `moving` may go to the other side of `still`; what has to be changed for that is added to `changes`.
    bool may_pass(int still, int moving, Way way, std::vector<Change>& changes) const {
        const Item &x = item(still), &c = item(moving);
        const Footprint f = footprint_of(x.ins, u_), g = footprint_of(c.ins, u_);
        if (share_flags(x, f, c, g) || (f.writes & g.writes) != 0 || (will_read(changes) & f.writes) != 0 || (will_read(still) & g.writes) != 0 || same_memory(x.ins, f, c.ins, g)) return false;
        // what one of them reads and the other writes: only an operand that can be changed
        const auto changed = [&](int reader, int writer, bool now_after) {
            Ins alone = item(reader).ins;
            const Ins& other = item(writer).ins;
            const RegSet needed = footprint_of(other, u_).writes;
            if (const auto to = moved_along(alone, other, now_after)) {
                address_of(alone) = {};
                if ((footprint_of(alone, u_).reads & needed) != 0) return false;
                changes.push_back({reader, still, item(reader).ins.a.is_memory(), *to, kNoReg, {}});
                return true;
            }
            const bool direct = (way == Way::Up) == (reader == moving) && (way == Way::Up || !now_after);
            if (!direct) return false;
            if (auto change = without_copy(alone, other, false)) {
                apply(alone, *change);
                if ((footprint_of(alone, u_).reads & needed) != 0) return false;
                change->item = reader;
                change->still = still;
                changes.push_back(*change);
                return true;
            }
            return false;
        };
        const RegSet to_moving = g.reads & f.writes, to_still = f.reads & g.writes;
        if (to_moving != 0) return way == Way::Up && to_still == 0 && changed(moving, still, false);
        if (to_still != 0) return changed(still, moving, way == Way::Up);
        return true;
    }

    // --- the instructions to choose from ---

    void gather() {
        const auto is_ready = [&](int i) { return std::ranges::find(ready_, i, &Ready::item) != ready_.end(); };
        if (!is_ready(left_.front())) ready_.push_back({left_.front(), {}});
        const auto most = static_cast<std::size_t>(std::min(kLookedAt, 10));
        for (std::size_t at = 1; at < left_.size() && at <= static_cast<std::size_t>(kLookedAt) + 1 && ready_.size() < most; ++at) {
            const int i = left_[at];
            if (item(i).last) break;
            if (is_ready(i)) continue;
            std::vector<Change> changes;
            bool free = true;
            for (std::size_t k = at; free && k-- > 0;) free = may_pass(left_[k], i, Way::Up, changes);
            if (free) ready_.push_back({i, std::move(changes)});
        }
        rank();
    }

    // The most urgent first: those that never pair, those that can only be the first of a pair, only the second, both.
    void rank() {
        for (Ready& r : ready_) {
            const Ins& i = item(r.item).ins;
            r.pairs = pairs_of(i);
            r.prefix = r.pairs != Pairs::Second && r.pairs != Pairs::Both && has_prefix(i);
            r.key = r.pairs == Pairs::Never ? 0x40 : r.pairs == Pairs::First ? 0x20 : r.pairs == Pairs::Second ? 0x10 : 0;
            if (r.prefix) r.key += 4;
            const auto long_one = [&](int k) { return k >= 0 && cycles(item(k).ins) > 1; };
            r.waits_for_prefix = r.prefix && !long_one(now().first) && !long_one(now().second);
            r.waits = !r.waits_for_prefix && waits_for(r.item, now());
            if (r.stalls()) r.key -= 8;
            if (footprint_of(i, u_).writes != 0) r.key += 1;
        }
        if (ready_.size() == 1) return;
        std::vector<int> lets(ready_.size(), 0);
        const auto place = [&](int i) {
            const auto at = std::ranges::find(ready_, i, &Ready::item);
            return at == ready_.end() ? kNone : static_cast<int>(at - ready_.begin());
        };
        for (std::size_t n = 0; n < ready_.size(); ++n)
            for (const Change& c : ready_[n].changes) {
                const int other = place(c.still);
                if (other == kNone) continue;
                if (c.item == ready_[n].item) {
                    if (moves_stack(item(c.still).ins)) continue;
                    ready_[n].key += 2;
                    ++lets[static_cast<std::size_t>(other)];
                } else if (!moves_stack(item(ready_[n].item).ins)) {
                    ready_[static_cast<std::size_t>(other)].key += 2;
                    ++lets[n];
                }
            }
        for (std::size_t n = 0; n < ready_.size(); ++n)
            if (lets[n] > 1) ready_[n].key -= 2;
        std::ranges::sort(ready_, [](const Ready& a, const Ready& b) { return a.key != b.key ? a.key > b.key : a.item < b.item; });
    }

    // --- the choice ---

    void choose() {
        const Choice c = best();
        const Ready first = ready_[static_cast<std::size_t>(c.first)];
        std::optional<Ready> second;
        if (c.second != kNone) second = ready_[static_cast<std::size_t>(c.second)];
        std::erase_if(ready_, [&](const Ready& r) { return r.item == first.item || (second && r.item == second->item); });

        forget(first.item, second);
        apply(first.changes);
        put(first.item);
        if (c.completes) {
            now().second = first.item;
            item(now().first).paired = true;
            item(first.item).paired = item(first.item).second = true;
        } else {
            begin_cycle();
            now().first = first.item;
            drop_empty(first);
        }
        if (second) {
            std::optional<Ready> none;
            forget(second->item, none);
            apply(second->changes);
            put(second->item);
            now().second = second->item;
            item(first.item).paired = item(second->item).paired = item(second->item).second = true;
        }
        if (!c.completes) {
            if (first.waits_for_prefix) pull_down_before(cycle_[1].first, 1);
            else if (first.waits || (second && second->waits)) avoid_wait();
        }
        const auto writes = [&](int i) { return i >= 0 && footprint_of(item(i).ins, u_).writes != 0; };
        if (c.alone && !u_.favour_size && now().second == kNone && (writes(cycle_[1].first) || writes(cycle_[1].second))) {
            now().second = kEmpty;
            item(now().first).paired = true;
        }
    }

    Choice best() const {
        const auto count = [&](Pairs p) { return static_cast<int>(std::ranges::count(ready_, p, &Ready::pairs)); };
        const int all = static_cast<int>(ready_.size());
        const int first = count(Pairs::Never), second = first + count(Pairs::First), both = second + count(Pairs::Second);
        const auto at = [&](int n) -> const Ready& { return ready_[static_cast<std::size_t>(n)]; };
        const int before = now().first;
        const bool kept_empty = before >= 0 && now().second == kEmpty;
        const auto fits_late = [&](int n) { return !kept_empty || !waits_for(at(n).item, cycle_[1]); };

        if (before >= 0 && open() && moves_stack(item(before).ins))
            for (int n = second; n < all; ++n)
                if ((moves_stack(item(at(n).item).ins) || is_call(item(at(n).item).ins)) && fits_late(n)) return {n, kNone, true, false};
        if (before >= 0 && open() && !is_call(item(before).ins) && pairs_of(item(before).ins) != Pairs::Never)
            for (int n = second; n < all; ++n) {
                const int x = at(n).item;
                if ((only_overwrites(before, x) || nothing_to_do(before, x) || !depends(before, x)) && fits_late(n)) return {n, kNone, true, false};
            }
        if (all == 1) return {0, kNone, false, (at(0).pairs == Pairs::First || at(0).pairs == Pairs::Both) && !at(0).stalls()};

        const auto free = [&](int from, int to) { return from < to && !at(from).stalls(); };
        if (std::ranges::any_of(ready_, &Ready::prefix)) {
            const auto long_one = [&](int i) { return i >= 0 && cycles(item(i).ins) > 1; };
            if (long_one(now().first) || long_one(now().second)) {
                if (free(0, first) && at(0).prefix) return {0, kNone, false, false};
                if (free(first, second) && at(first).prefix) {
                    if (free(second, both) && !waits_for(at(second).item, at(first).item)) return {first, second, false, false};
                    if (!free(both, all)) return {first, kNone, false, true};
                    return {first, both, false, false};
                }
            }
            for (int n = 0; free(n, first); ++n)
                if (cycles(item(at(n).item).ins) > 1) return {n, kNone, false, false};
            for (int n = first; n < second; ++n)
                if (at(n).prefix) {
                    const int other = second < both ? second : both < all ? both : kNone;
                    if (other != kNone) return {n, other, false, false};
                    break;
                }
        }
        for (int n = first; free(n, second); ++n) {
            for (int k = second; free(k, both); ++k)
                if (!waits_for(at(k).item, at(n).item)) return {n, k, false, false};
            for (int k = both; free(k, all); ++k)
                if (!waits_for(at(k).item, at(n).item)) return {n, k, false, false};
        }
        for (int n = both; free(n, all); ++n) {
            for (int k = second; free(k, both); ++k)
                if (!waits_for(at(k).item, at(n).item)) return {n, k, false, false};
            for (int k = both; free(k, all); ++k) {
                if (k == n) continue;
                const int x = at(n).item, y = at(k).item;
                const bool other_way = (depends(x, y) && !only_overwrites(x, y)) || (kept_empty && !depends(y, x) && waits_for(x, cycle_[1]));
                return other_way ? Choice{k, n, false, false} : Choice{n, k, false, false};
            }
        }
        if (free(0, first) || (first > 0 && at(0).prefix)) return {0, kNone, false, false};
        if (free(second, both)) return {second, kNone, false, false};
        if (free(first, second)) return {first, kNone, false, true};
        if (free(both, all)) return {both, kNone, false, true};

        // Each has to wait.
        int x = kNone, y = second < both ? second : kNone;
        if (first < second) {
            x = first;
            if (y == kNone && both < all) y = both;
        } else if (both < all) {
            x = both;
            if (y == kNone && both + 1 < all) y = both + 1;
        }
        if (x != kNone && y != kNone) {
            if (x == both && y != second && depends(at(x).item, at(y).item) && !only_overwrites(at(x).item, at(y).item)) std::swap(x, y);
            return {x, y, false, false};
        }
        return {0, kNone, false, false};
    }

    // --- what is done with it ---

    void begin_cycle() {
        cycle_[2] = cycle_[1];
        cycle_[1] = cycle_[0];
        cycle_[0] = {};
    }
    // A place kept empty is given up when nothing would be won by it.
    void drop_empty(const Ready& chosen) {
        if (cycle_[1].second == kEmpty && (chosen.pairs == Pairs::Never || chosen.pairs == Pairs::First || !waits_for(chosen.item, cycle_[2])
                                           || (depends(cycle_[1].first, chosen.item) && !only_overwrites(cycle_[1].first, chosen.item)))) {
            cycle_[1].second = kNone;
            item(cycle_[1].first).paired = false;
        }
        gave_up_ = false;
        if (cycle_[2].second == kEmpty && cycle_[1].second == kNone) {
            gave_up_ = true;
            cycle_[2].second = kNone;
            if (cycle_[1].first >= 0) item(cycle_[1].first).paired = item(cycle_[1].first).second = true;
        }
    }
    void put(int i) {
        std::erase(left_, i);
        done_.push_back(i);
        ++item(i).moves;
    }
    void forget(int placed, std::optional<Ready>& also) {
        const auto drop = [&](Ready& r) { std::erase_if(r.changes, [&](const Change& c) { return c.still == placed; }); };
        for (Ready& r : ready_) drop(r);
        if (also) drop(*also);
    }
    void apply(const std::vector<Change>& changes) {
        for (const Change& c : changes) apply(item(c.item).ins, c);
    }

    std::size_t place_of(int i) const { return static_cast<std::size_t>(std::ranges::find(done_, i) - done_.begin()); }
    // Whether the instruction at `from` of those done may go after the one at `to`.
    bool may_sink(std::size_t from, std::size_t to, std::vector<Change>& changes, bool with_next = false) const {
        const int i = done_[from];
        if (item(i).last || item(i).moves >= 2) return false;
        for (std::size_t k = from + 1; k <= to; ++k)
            if (!may_pass(done_[k], i, Way::Down, changes) && !(with_next && k == from + 1)) return false;
        return true;
    }
    void sink(std::size_t from, std::size_t to) {
        const auto at = [&](std::size_t n) { return done_.begin() + static_cast<std::ptrdiff_t>(n); };
        ++item(done_[from]).moves;
        std::rotate(at(from), at(from + 1), at(to + 1));
    }

    void avoid_wait() {
        if (change_address()) return;
        const int last = now().second >= 0 ? now().second : now().first;
        const int before = cycle_[1].second >= 0 ? cycle_[1].second : cycle_[1].first;
        if (before < 0) return;
        if (pull_down(place_of(before), last, 0, true)) {
            --item(before).moves;
            if (before == now().second) --item(now().first).moves;
            return;
        }
        pull_down_before(cycle_[1].first, 0);
    }
    // Something from before `limit` goes between the last cycle and this one.
    void pull_down_before(int limit, int cheaper) {
        if (limit < 0) return;
        const std::size_t at = place_of(limit);
        if (at == 0) return;
        const int after = cycle_[1].second >= 0 ? cycle_[1].second : cycle_[1].first;
        pull_down(at - 1, after, cheaper, false);
    }

    // The waiting instruction made without the register it waits for, or the two exchanged.
    bool change_address() {
        if (now().second != kNone) return false;
        const int self = now().first, first = cycle_[1].first, second = cycle_[1].second;
        const auto around = [&](int copy) -> bool {
            const Ins& c = item(copy).ins;
            const auto to = without_copy(item(self).ins, c, true);
            if (!to || (c.op == Mop::Lea && names(c.b, c.a.reg))) return false;
            apply(item(self).ins, *to);
            return true;
        };
        if (second >= 0) {
            if (waits_for(self, first)) return false;
            if (around(second)) return true;
            const Pairs p = pairs_of(item(self).ins);
            if (p == Pairs::Never) return false;
            std::vector<Change> changes;
            if (!may_sink(place_of(second), place_of(self), changes)) return false;
            apply(changes);
            sink(place_of(second), place_of(self));
            --item(second).moves;
            if (p != Pairs::Both || depends(first, self)) set({first, kNone}, {self, second});
            else if (!waits_for(self, cycle_[2])) set({first, self}, {second, kNone});
            else set({first, kEmpty}, {self, second});
            return true;
        }
        if (second != kNone || first < 0 || !around(first)) return false;
        const Pairs p = pairs_of(item(self).ins);
        if (p == Pairs::Both || p == Pairs::Second) {
            set(cycle_[2], {first, self});
            cycle_[2] = {};
            if (gave_up_ && cycle_[1].first >= 0) {
                cycle_[1].second = kEmpty;
                item(cycle_[1].first).paired = true;
            }
        }
        return true;
    }
    void set(Cycle before, Cycle here) {
        cycle_[1] = before;
        cycle_[0] = here;
        for (const Cycle& c : {before, here}) {
            if (c.first >= 0) {
                item(c.first).second = false;
                item(c.first).paired = c.second != kNone;
            }
            if (c.second >= 0) item(c.second).paired = item(c.second).second = true;
        }
    }

    // Looks from `at` back for an instruction, or a pair, of more than `cheaper` cycles that may go after `after`.
    bool pull_down(std::size_t from, int after, int cheaper, bool once) {
        auto at = static_cast<std::ptrdiff_t>(from);
        for (int tried = 0; tried <= kLookedAt && at >= 0;) {
            const int i = done_[static_cast<std::size_t>(at)];
            const std::size_t to = place_of(after);
            if (!item(i).second) {
                if (!item(i).paired && cycles(item(i).ins) > cheaper) {
                    std::vector<Change> changes;
                    if (may_sink(static_cast<std::size_t>(at), to, changes)) {
                        apply(changes);
                        sink(static_cast<std::size_t>(at), to);
                        note(after, i, kNone);
                        return true;
                    }
                    ++tried;
                }
                --at;
            } else {
                std::vector<Change> changes, others;
                const bool goes = may_sink(static_cast<std::size_t>(at), to, changes);
                if (goes) {
                    if (at == 0) return false;
                    const int partner = done_[static_cast<std::size_t>(at) - 1];
                    if (may_sink(static_cast<std::size_t>(at) - 1, to, others, true) && std::max(cycles(item(i).ins), cycles(item(partner).ins)) > cheaper) {
                        std::erase_if(others, [&](const Change& c) { return c.still == i; });
                        apply(changes);
                        apply(others);
                        sink(static_cast<std::size_t>(at), to);
                        sink(static_cast<std::size_t>(at) - 1, to - 1);
                        note(after, partner, i);
                        return true;
                    }
                }
                at -= 2;
                tried += 2;
            }
            if (once) return false;
        }
        return false;
    }
    // What went after `after` is a cycle of its own.
    void note(int after, int first, int second) {
        if (after == now().first || after == now().second) {
            if (first == cycle_[1].first) std::swap(cycle_[0], cycle_[1]);
            else if (first == cycle_[2].first) {
                cycle_[2] = cycle_[1];
                cycle_[1] = cycle_[0];
                cycle_[0] = {first, second};
            }
        } else if (after == cycle_[1].first || after == cycle_[1].second) {
            if (first == cycle_[2].first) std::swap(cycle_[1], cycle_[2]);
            else {
                cycle_[2] = cycle_[1];
                cycle_[1] = {first, second};
            }
        } else if (after == cycle_[2].first || after == cycle_[2].second) cycle_[2] = {first, second};
    }

    Unit& u_;
    std::vector<Item>& items_;
    bool flags_wanted_;
    std::vector<int> left_, done_;
    std::vector<Ready> ready_;
    std::array<Cycle, 3> cycle_;      // the instructions begun last, those before, and those before them
    bool gave_up_ = false;
};

// Whether what the flags say at `at` is still asked for after it.
bool flags_wanted_in_region(const std::vector<Ins>& code, std::size_t at) {
    for (std::size_t i = at + 1; i < code.size(); ++i) {
        const Effects e = effects_of(code[i]);
        if (e.reads_flags) return true;
        if (e.writes_flags || ends_region(code[i])) return false;
    }
    return false;
}

}  // namespace

void schedule(Unit& u) {
    std::vector<Ins> code;
    std::vector<Item> items;
    const auto finish = [&](std::size_t last) {
        if (!items.empty())
            for (Ins& i : Region(u, items, flags_wanted_after(u.code, last)).run()) code.push_back(std::move(i));
        items.clear();
    };
    for (std::size_t i = 0; i < u.code.size(); ++i) {
        if (u.code[i].op == Mop::Label) {
            if (i != 0) finish(i - 1);
            code.push_back(u.code[i]);
            continue;
        }
        Item next;
        next.ins = u.code[i];
        // (what the run-time library is told of the state holds for all that comes after it and for nothing before)
        const Operand& to = next.ins.a;
        const bool is_state = to.is_memory() && to.local >= 0 && u.slots[static_cast<std::size_t>(to.local)].is_fixed;
        next.last = ends_region(next.ins) || is_state || (items.size() >= kLongest && !flags_wanted_in_region(u.code, i));
        items.push_back(next);
        if (next.last) finish(i);
    }
    if (!u.code.empty()) finish(u.code.size() - 1);
    u.code = std::move(code);
}

}  // namespace cb::build::codegen32
