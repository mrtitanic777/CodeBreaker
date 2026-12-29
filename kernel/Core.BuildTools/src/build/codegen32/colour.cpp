#include "build/codegen32/colour.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <set>

#include "build/codegen32/flow.hpp"
#include "build/codegen32/lower.hpp"

namespace cb::build::codegen32 {

namespace {

constexpr std::array<Reg, 7> kOrder{EAX, ECX, EDX, ESI, EDI, EBX, EBP};
constexpr int kColours = 6;

class Colouring {
public:
    explicit Colouring(Unit& u) : u_(u) {}

    void run() {
        for (int round = 0; round < 40; ++round) {
            // First with every copy joined; if that leaves one without a register, without those of the processor's own.
            for (const bool fixed_too : {true, false}) {
                build();
                join_copies(fixed_too);
                if (choose()) {
                    write();
                    return;
                }
            }
            put_to_memory(victim());
        }
        throw NotYet("too few registers");
    }

private:
    std::size_t count() const { return u_.values.size() + kFirstVirtual; }

    void build() {
        const std::size_t n = count();
        near_.assign(n, {});
        joined_.resize(n);
        uses_.assign(n, 0);
        needs_byte_.assign(n, false);
        names_.assign(n, -2);
        for (Reg r = 0; r < n; ++r) joined_[r] = r;
        const std::vector<Block> blocks = blocks_of(u_.code, n, u_.labels);
        for (const Block& b : blocks) {
            RegisterSet live = b.live_out;
            for (std::size_t i = b.end; i-- > b.begin;) {
                const Ins& ins = u_.code[i];
                const Effects e = effects_of(ins);
                const Reg from = ins.op == Mop::Mov && ins.a.is_register() && ins.b.is_register() ? ins.b.reg : kNoReg;
                for (const Reg w : e.writes) {
                    live.each([&](Reg r) { if (r != from) meet(w, r); });
                    for (const Reg other : e.writes) meet(w, other);
                }
                step_back(ins, live);
                for (const Reg r : e.reads) ++uses_[r];
                if (ins.size == 1)
                    for (const Operand* o : {&ins.a, &ins.b})
                        if (o->is_register() && !(o == &ins.a && (ins.op == Mop::MovZero || ins.op == Mop::MovSign)) && !(ins.op == Mop::Mov && ins.a.is_register() && ins.b.is_register())
                            && !(o == &ins.b && (ins.op == Mop::Shl || ins.op == Mop::Shr || ins.op == Mop::Sar))) needs_byte_[o->reg] = true;
            }
        }
        // (what is there from the start is written by nothing)
        blocks.front().live_in.each([&](Reg a) { blocks.front().live_in.each([&](Reg b) { meet(a, b); }); });
    }
    void meet(Reg a, Reg b) {
        if (a == b || a == ESP || b == ESP) return;
        near_[a].insert(b);
        near_[b].insert(a);
    }
    Reg find(Reg r) const {
        while (joined_[r] != r) r = joined_[r];
        return r;
    }
    void join_copies(bool fixed_too) {
        for (bool fixed : {true, false})
            while (join_some(fixed, fixed_too)) {}
    }
    // Copies to and from the processor's own registers (`fixed`), or between values; whether there was one.
    bool join_some(bool fixed, bool fixed_too) {
        bool joined = false;
        if (!fixed || fixed_too) {
            for (const Ins& i : u_.code) {
                if (i.op != Mop::Mov || !i.a.is_register() || !i.b.is_register()) continue;
                Reg a = find(i.a.reg), b = find(i.b.reg);
                if (a == b || a == ESP || b == ESP || near_[a].contains(b)) continue;
                if (!is_virtual(b)) std::swap(a, b);
                if (is_virtual(a) == fixed || !is_virtual(b)) continue;
                if (fixed && needs_byte_[b] && (kWithBytes & bit(a)) == 0) continue;
                joined = true;      // b becomes a
                joined_[b] = a;
                needs_byte_[a] = needs_byte_[a] || needs_byte_[b];
                for (const Reg r : near_[b]) {
                    near_[r].erase(b);
                    near_[r].insert(a);
                    near_[a].insert(r);
                }
                near_[b].clear();
                if (!fixed) {
                    Value &x = u_.value(a), &y = u_.value(b);
                    const bool x_stays = x.name >= 0 && uses_[a] > 1, y_stays = y.name >= 0 && uses_[b] > 1;
                    names_[a] = x_stays ? x.name : y_stays ? y.name : -1;
                }
                uses_[a] += uses_[b];
            }
        }
        return joined;
    }
    int name_of(Reg r) const { return names_[r] != -2 ? names_[r] : u_.value(r).name; }

    bool choose() {
        const std::size_t n = count();
        std::vector<Reg> left;
        for (Reg r = kFirstVirtual; r < n; ++r)
            if (joined_[r] == r && uses_or_near(r)) left.push_back(r);
        // Where they stand: variables by the numbers of their names, then what was worked out, as it was made.
        const auto place = [&](Reg r) { return name_of(r) >= 0 ? std::pair{name_of(r) & 31, r} : std::pair{32, r}; };
        std::ranges::sort(left, [&](Reg a, Reg b) { return place(a) < place(b); });
        std::vector<Reg> taken;
        std::vector<bool> gone(n, false);
        const auto degree = [&](Reg r) { return static_cast<int>(std::ranges::count_if(near_[r], [&](Reg k) { return !gone[k]; })); };
        while (!left.empty()) {
            // The one with most neighbours among those that will find a register; the last of equals.
            auto best = left.end();
            int most = -1;
            for (auto i = left.begin(); i != left.end(); ++i)
                if (const int d = degree(*i); d < kColours && d >= most) {
                    most = d;
                    best = i;
                }
            if (best == left.end()) best = std::ranges::min_element(left, {}, [&](Reg r) { return u_.value(r).no_spill ? 1e9 : static_cast<double>(uses_[r]) / degree(r); });
            gone[*best] = true;
            taken.push_back(*best);
            left.erase(best);
        }
        chosen_.assign(n, kNoReg);
        for (Reg r = 0; r < kFirstVirtual; ++r) chosen_[r] = r;
        failed_ = kNoReg;
        for (std::size_t i = taken.size(); i-- > 0;) {
            const Reg r = taken[i];
            RegSet open = static_cast<RegSet>(needs_byte_[r] ? kWithBytes : 0xFF & ~bit(ESP));
            for (const Reg k : near_[r])
                if (chosen_[k] != kNoReg) open &= static_cast<RegSet>(~bit(chosen_[k]));
            const auto free = std::ranges::find_if(kOrder, [&](Reg k) { return (open & bit(k)) != 0; });
            if (free == kOrder.end()) {
                if (failed_ == kNoReg) failed_ = r;
            } else chosen_[r] = *free;
        }
        return failed_ == kNoReg;
    }
    bool uses_or_near(Reg r) const { return uses_[r] > 0 || !near_[r].empty() || std::ranges::any_of(u_.code, [&](const Ins& i) { return i.a.is_register() && find(i.a.reg) == r; }); }

    void write() {
        for (Ins& i : u_.code) {
            each_register(i, [&](Reg& r) { r = chosen_[find(r)]; });
            // (a byte is moved between registers with all that is above it)
            if (i.op == Mop::Mov && i.a.is_register() && i.b.is_register()) i.size = 4;
        }
        std::erase_if(u_.code, [](const Ins& i) { return i.op == Mop::Mov && i.a.is_register() && i.a == i.b; });
    }

    // The value to keep in memory: the one that found no register, or a neighbour that costs less.
    Reg victim() {
        std::vector<Reg> all;
        for (Reg r = kFirstVirtual; r < count(); ++r) {
            const Reg f = find(r);
            if (f == failed_ || near_[failed_].contains(f)) all.push_back(r);
        }
        std::erase_if(all, [&](Reg r) { return u_.value(r).no_spill || uses_[r] == 0; });
        if (all.empty()) throw NotYet("too few registers");
        return *std::ranges::min_element(all, {}, [&](Reg r) { return static_cast<double>(uses_[r]) / static_cast<double>(near_[find(r)].size() + 1); });
    }
    void put_to_memory(Reg v) {
        // What comes from a parameter's place, or is a number, is loaded again where it is used.
        int writes = 0;
        std::optional<Ins> again;
        for (const Ins& i : u_.code)
            if (i.a.is_register() && i.a.reg == v && writes_first(i)) {
                ++writes;
                if (i.op == Mop::Mov && (i.b.is_immediate() || (i.b.is_memory() && i.b.local >= 0 && u_.slots[static_cast<std::size_t>(i.b.local)].parameter && !u_.slots[static_cast<std::size_t>(i.b.local)].is_array))) again = i;
            }
        if (writes != 1) again.reset();
        Operand home;
        home.kind = Operand::Kind::Memory;
        if (!again) {
            home.local = static_cast<int>(u_.slots.size());
            u_.slots.push_back({});
        }
        std::vector<Ins> code;
        for (Ins i : u_.code) {
            if (again && i.op == Mop::Mov && i.a.is_register() && i.a.reg == v && writes_first(i)) continue;
            bool found = false;
            each_register(i, [&](const Reg& r) { found = found || r == v; });
            if (!found) {
                code.push_back(i);
                continue;
            }
            const Effects e = effects_of(i);
            const bool reads = std::ranges::find(e.reads, v) != e.reads.end(), wrote = std::ranges::find(e.writes, v) != e.writes.end();
            const Reg t = u_.make({-1, -1, true});
            each_register(i, [&](Reg& r) { if (r == v) r = t; });
            if (reads) {
                Ins load = again ? *again : Ins{};
                load.op = Mop::Mov;
                load.a = in(t);
                if (!again) load.b = home;
                load.pushed = i.pushed;
                code.push_back(load);
            }
            code.push_back(i);
            if (wrote) {
                Ins store;
                store.op = Mop::Mov;
                store.a = home;
                store.b = in(t);
                store.pushed = i.pushed;
                code.push_back(store);
            }
        }
        u_.code = std::move(code);
    }

    Unit& u_;
    std::vector<std::set<Reg>> near_;
    std::vector<Reg> joined_, chosen_;
    std::vector<int> uses_, names_;
    std::vector<bool> needs_byte_;
    Reg failed_ = kNoReg;
};

}  // namespace

void colour(Unit& u) { Colouring(u).run(); }

}  // namespace cb::build::codegen32
