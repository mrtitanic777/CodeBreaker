#include "build/codegen32/fold.hpp"

#include <algorithm>
#include <array>
#include <optional>

#include "build/codegen32/tidy.hpp"

namespace cb::build::codegen32 {

namespace {

class Folding {
public:
    explicit Folding(Unit& u) : u_(u) {}

    void run() {
        sums();
        loads();
        narrower();
        repeated_comparisons();
        results_of_arithmetic();
        zeros();
        shortest();
        drop_unread(u_);
    }

private:
    struct Place {
        std::size_t load = 0;
        bool found = false;
    };

    // Whether `r` is not wanted after instruction `at` of block `b`.
    bool dead_after(const Block& b, std::size_t at, Reg r) const {
        if (u_.code[at].a.is_register() && u_.code[at].a.reg == r && writes_first(u_.code[at])) return !reads_first(u_.code[at]);
        if (u_.code[at].op == Mop::CallThrough && (r == EAX || r == ECX || r == EDX)) return true;
        for (std::size_t k = at + 1; k < b.end; ++k) {
            const Ins& i = u_.code[k];
            const Effects e = effects_of(i);
            if (std::ranges::find(e.reads, r) != e.reads.end()) return false;
            if (std::ranges::find(e.writes, r) != e.writes.end()) return true;
        }
        return !b.live_out.has(r);
    }
    // CL loaded alone leaves the rest of ECX as it was: Visual C++ does not put a load of ECX into an operand before that.
    bool count_is_loaded_next(const Block& b, std::size_t at, Reg r) const {
        if (r != ECX) return false;
        for (std::size_t k = at + 1; k < b.end; ++k) {
            const Ins& i = u_.code[k];
            if (i.op == Mop::Mov && i.a.is_register() && i.a.reg == ECX && !i.b.is_register()) {
                for (std::size_t j = k + 1; j < b.end; ++j) {
                    const Ins& s = u_.code[j];
                    if ((s.op == Mop::Shl || s.op == Mop::Shr || s.op == Mop::Sar) && s.b.is_register()) return true;
                    const Effects e = effects_of(s);
                    if (std::ranges::find(e.reads, ECX) != e.reads.end() || std::ranges::find(e.writes, ECX) != e.writes.end()) return false;
                }
                return false;
            }
            const Effects e = effects_of(i);
            if (std::ranges::find(e.writes, ECX) != e.writes.end()) return false;
        }
        return false;
    }
    // The load of `r` that instruction `at` is the only one to use, when it may as well be made there.
    // `widens`: of what it loads only the low part is taken.
    std::optional<std::size_t> load_for(const Block& b, std::size_t at, Reg r, int size, bool widens = false) const {
        if (!dead_after(b, at, r) || count_is_loaded_next(b, at, r)) return std::nullopt;
        for (std::size_t k = at; k-- > b.begin;) {
            const Ins& i = u_.code[k];
            const Effects e = effects_of(i);
            if (std::ranges::find(e.writes, r) != e.writes.end()) {
                if (i.op != Mop::Mov || !i.b.is_memory() || (widens ? i.size < size : i.size != size)) return std::nullopt;
                for (std::size_t j = k + 1; j < at; ++j) {
                    const Ins& between = u_.code[j];
                    const Effects f = effects_of(between);
                    for (const Reg w : f.writes)
                        if (w == i.b.base || w == i.b.index) return std::nullopt;
                    if (i.b.is_volatile && (between.a.is_volatile || between.b.is_volatile || between.op == Mop::Call || between.op == Mop::CallThrough)) return std::nullopt;
                    if (!f.writes_memory) continue;
                    if (u_.loads_may_fault && may_fault(i)) return std::nullopt;
                    if (between.op == Mop::Call || between.op == Mop::CallThrough || between.op == Mop::Raw) {
                        if (i.b.local < 0 || i.b.base != kNoReg || i.b.index != kNoReg || u_.slots[static_cast<std::size_t>(i.b.local)].is_array) return std::nullopt;
                    } else if (between.op != Mop::Push && may_overlap(u_, between.a, between.size, i.b, i.size)) return std::nullopt;
                }
                return k;
            }
            if (std::ranges::find(e.reads, r) != e.reads.end()) return std::nullopt;
        }
        return std::nullopt;
    }
    std::vector<Block> blocks() const { return blocks_of(u_.code, u_.values.size() + kFirstVirtual, u_.labels); }

    // [x+y] into x or y is an addition.
    void sums() {
        const std::vector<Block> all = blocks();
        for (const Block& b : all)
            for (std::size_t at = b.begin; at < b.end; ++at) {
                Ins& i = u_.code[at];
                if (i.op != Mop::Lea || i.b.symbol != 0 || i.b.local >= 0) continue;
                const Reg to = i.a.reg;
                if (i.b.index == kNoReg && i.b.base == to) {
                    i.op = Mop::Add;
                    i.b = number(i.b.value);
                    continue;
                }
                if (i.b.base == kNoReg && i.b.value == 0 && i.b.scale == 2 && i.b.index == to) {
                    i.op = Mop::Add;
                    i.b = in(to);
                    continue;
                }
                if (i.b.value != 0 || i.b.scale != 1 || i.b.base == kNoReg || i.b.index == kNoReg) continue;
                const Reg x = i.b.base, y = i.b.index;
                if (x == y) {
                    if (x == to) {
                        i.op = Mop::Add;
                        i.b = in(to);
                    }
                    continue;
                }
                if (x == to || y == to) {
                    i.op = Mop::Add;
                    i.b = in(x == to ? y : x);
                }
            }
    }

    static bool may_be_memory(const Ins& i, const Operand& o) {
        if (&o == &i.b) {
            if (i.a.is_memory()) return false;
            if (i.op <= Mop::Cmp || i.op == Mop::Mov || i.op == Mop::MovZero || i.op == Mop::MovSign) return true;
            return i.op == Mop::Imul && !i.c.is_immediate();
        }
        if (&o != &i.a) return false;
        if (i.op == Mop::Cmp) return !i.b.is_memory();
        return i.op == Mop::Push || i.op == Mop::CallThrough || i.op == Mop::Div || i.op == Mop::Idiv;
    }
    void loads() {
        for (bool again = true; again;) {
            again = false;
            const std::vector<Block> all = blocks();
            for (const Block& b : all)
                for (std::size_t at = b.begin; at < b.end; ++at) {
                    Ins& i = u_.code[at];
                    // (of a comparison of two loads the right one stays in a register)
                    const bool compares = i.op == Mop::Cmp && i.a.is_register() && i.b.is_register() && load_for(b, at, i.a.reg, i.size) && load_for(b, at, i.b.reg, i.size);
                    for (Operand* o : compares ? std::array{&i.a, &i.b} : std::array{&i.b, &i.a}) {
                        if (!o->is_register() || !may_be_memory(i, *o)) continue;
                        const Reg r = o->reg;
                        int times = 0;
                        for (const Reg used : effects_of(i).reads) times += used == r;
                        if (times != 1) continue;
                        const auto k = load_for(b, at, r, i.size, i.op == Mop::MovZero || i.op == Mop::MovSign);
                        if (!k) continue;
                        const Operand m = u_.code[*k].b;
                        const bool direct = m.symbol != 0 && m.base == kNoReg && m.index == kNoReg;
                        if (i.op == Mop::Push && (direct || !u_.favour_size)) continue;
                        *o = m;
                        u_.code[*k] = {};
                        again = true;
                    }
                }
            std::erase_if(u_.code, [](const Ins& i) { return i.op == Mop::Nothing; });
        }
    }

    // Whether a result is 0 is known from working it out.
    void results_of_arithmetic() {
        for (std::size_t at = 1; at + 1 < u_.code.size(); ++at) {
            Ins& i = u_.code[at];
            const Ins &made = u_.code[at - 1], &jump = u_.code[at + 1];
            if (i.op != Mop::Cmp || !i.b.is_number() || i.b.value != 0 || jump.op != Mop::JumpIf || (jump.condition != Condition::Equal && jump.condition != Condition::NotEqual)) continue;
            const bool tells = made.op == Mop::Add || made.op == Mop::Sub || made.op == Mop::And || made.op == Mop::Or || made.op == Mop::Xor;
            // (another jump that looks at this comparison may want more than whether it is 0)
            if (tells && made.a == i.a && made.size == i.size && !flags_wanted_after(u_.code, at + 1)) i = {};
        }
        std::erase_if(u_.code, [](const Ins& i) { return i.op == Mop::Nothing; });
    }

    // Where a register holds 0, what is compared with 0 or set to it takes the register.
    void zeros() {
        const std::vector<Block> all = blocks();
        for (const Block& b : all) {
            std::vector<Reg> hold;
            for (std::size_t at = b.begin; at < b.end; ++at) {
                Ins& i = u_.code[at];
                const bool of_zero = i.b.is_number() && i.b.value == 0;
                if (of_zero && !hold.empty() && (i.op == Mop::Cmp || (i.op == Mop::Mov && i.a.is_memory()))) {
                    const auto r = std::ranges::find_if(hold, [&](Reg h) { return !(i.a.is_register() && i.a.reg == h) && (i.size != 1 || (kWithBytes & bit(h)) != 0); });
                    if (r != hold.end()) i.b = in(*r);
                }
                if (i.op == Mop::Push && i.a.is_number() && i.a.value == 0 && !hold.empty()) i.a = in(hold.front());
                if (i.op == Mop::Call || i.op == Mop::CallThrough) hold.clear();
                for (const Reg w : effects_of(i).writes) std::erase(hold, w);
                if (of_zero && i.op == Mop::Mov && i.a.is_register() && i.size == 4) hold.push_back(i.a.reg);
            }
        }
    }

    // The same comparison again after a jump that looked at it.
    void repeated_comparisons() {
        const std::vector<Block> all = blocks();
        for (const Block& b : all) {
            if (b.before.size() != 1) continue;
            if (const Ins& i = u_.code[b.begin]; i.op == Mop::Label && std::ranges::find(u_.ways_in, i.label) != u_.ways_in.end()) continue;
            const Block& p = all[static_cast<std::size_t>(b.before[0])];
            if (&p == &b || p.end - p.begin < 2 || u_.code[p.end - 1].op != Mop::JumpIf || u_.code[p.end - 2].op != Mop::Cmp) continue;
            const Ins& first = u_.code[p.end - 2];
            for (std::size_t at = b.begin; at < b.end; ++at) {
                Ins& i = u_.code[at];
                if (i.op == Mop::Label) continue;
                if (i == first && !i.a.is_volatile && !i.b.is_volatile) i = {};
                break;
            }
        }
        std::erase_if(u_.code, [](const Ins& i) { return i.op == Mop::Nothing; });
    }

    // A load of which only the low part is stored, or of a count for a shift, is of that part.
    void narrower() {
        const std::vector<Block> all = blocks();
        for (const Block& b : all)
            for (std::size_t at = b.begin; at < b.end; ++at) {
                Ins& load = u_.code[at];
                if (load.op != Mop::Mov || !load.a.is_register() || load.size == 1 || load.b.is_register()) continue;
                const Reg r = load.a.reg;
                std::size_t k = at + 1;
                while (k < b.end) {
                    const Effects e = effects_of(u_.code[k]);
                    if (std::ranges::find(e.reads, r) != e.reads.end() || std::ranges::find(e.writes, r) != e.writes.end()) break;
                    ++k;
                }
                if (k == b.end || !dead_after(b, k, r)) continue;
                const Ins& use = u_.code[k];
                const bool counts = (use.op == Mop::Shl || use.op == Mop::Shr || use.op == Mop::Sar) && use.b.is_register() && use.b.reg == r && !(use.a.is_register() && use.a.reg == r)
                                    && use.a.base != r && use.a.index != r;
                const bool stores = use.op == Mop::Mov && use.b.is_register() && use.b.reg == r && use.a.is_memory() && use.a.base != r && use.a.index != r && load.b.is_memory();
                if (counts) load.size = 1;
                else if (stores && use.size < load.size) load.size = use.size;
                if (load.b.is_number() && load.size == 1) load.b.value = static_cast<std::int8_t>(load.b.value);
            }
    }

    void shortest() {
        const std::vector<Block> all = blocks();
        for (const Block& b : all) {
            for (std::size_t at = b.begin; at < b.end; ++at) {
                Ins& i = u_.code[at];
                if ((i.op == Mop::Add || i.op == Mop::Sub) && i.b.is_number() && !(i.a.is_register() && i.a.reg == ESP) && !carry_wanted(b, at)) {
                    if (i.b.value == 1 || i.b.value == -1) {
                        i.op = (i.op == Mop::Add) == (i.b.value == 1) ? Mop::Inc : Mop::Dec;
                        i.b = {};
                    } else if (i.b.value < 0 && i.b.value != INT32_MIN) {
                        i.op = i.op == Mop::Add ? Mop::Sub : Mop::Add;
                        i.b.value = -i.b.value;
                    }
                }
                // a number that has bits in one byte only
                if ((i.op == Mop::Or || i.op == Mop::Xor) && i.size != 1 && !flags_wanted(b, at) && i.b.is_number() && i.a.is_register() && (kWithBytes & bit(i.a.reg)) != 0) {
                    const auto v = static_cast<std::uint32_t>(i.b.value) & (i.size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
                    if (v <= 0xFF) {
                        i.size = 1;
                        i.b.value = static_cast<std::int8_t>(v);
                    } else if ((v & ~0xFF00u) == 0) {
                        i.size = 1;
                        i.a.high = true;
                        i.b.value = static_cast<std::int8_t>(v >> 8);
                    }
                }
                if (i.op == Mop::And && i.size == 4 && i.b.is_number() && i.b.value < 0 && i.b.value >= -128 && i.a.is_register() && (kWithBytes & bit(i.a.reg)) != 0 && !flags_wanted(b, at)) i.size = 1;
                if (i.op == Mop::Cmp && i.a.is_register() && i.b.is_number() && i.b.value == 0 && (i.size != 1 || (kWithBytes & bit(i.a.reg)) != 0)) {
                    i.op = Mop::Test;
                    i.b = i.a;
                }
                if (i.op == Mop::Mov && i.a.is_register() && i.b.is_number() && i.b.value == 0 && i.size == 4 && !flags_wanted(b, at)) {
                    i.op = Mop::Xor;
                    i.b = i.a;
                }
            }
        }
    }
    // (the other half of a sum of 8 bytes: INC leaves the carry as it was)
    bool carry_wanted(const Block& b, std::size_t at) const {
        for (std::size_t k = at + 1; k < b.end; ++k) {
            if (u_.code[k].op == Mop::Adc || u_.code[k].op == Mop::Sbb) return true;
            if (effects_of(u_.code[k]).writes_flags) return false;
        }
        return false;
    }
    bool flags_wanted(const Block& b, std::size_t at) const {
        for (std::size_t k = at + 1; k < b.end; ++k) {
            const Effects e = effects_of(u_.code[k]);
            if (e.reads_flags) return true;
            if (e.writes_flags) return false;
        }
        return false;     // (a comparison and its jump are never parted by a label)
    }

    Unit& u_;
};

}  // namespace

void fold(Unit& u) { Folding(u).run(); }

}  // namespace cb::build::codegen32
