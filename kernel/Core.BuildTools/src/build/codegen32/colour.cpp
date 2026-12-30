#include "build/codegen32/colour.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "build/codegen32/flow.hpp"
#include "build/codegen32/lower.hpp"

namespace cb::build::codegen32 {

namespace {

constexpr std::array<Reg, 7> kOrder{EAX, ECX, EDX, ESI, EDI, EBX, EBP};
constexpr int kColours = 6, kColoursBesideFrame = 5;
constexpr int kMostRounds = 200;
constexpr int kOneByOne = 12;       // so many times one value is put in memory and all is tried again; a long function puts more there at once then

class Colouring {
public:
    explicit Colouring(Unit& u) : u_(u) {}

    void run() {
        for (int round = 0; round < kMostRounds; ++round) {
            // First with every copy joined; if that leaves one without a register, without those of the processor's own.
            for (const bool fixed_too : {true, false}) {
                build();
                join_copies(fixed_too);
                if (choose()) {
                    write();
                    return;
                }
            }
            std::vector<Reg> out{victim()};
            for (const Reg r : std::exchange(all_failed_, {})) {
                if (round < kOneByOne || out.size() > static_cast<std::size_t>(round)) break;
                failed_ = r;
                if (const Reg v = victim(); std::ranges::find(out, v) == out.end()) out.push_back(v);
            }
            for (const Reg v : out) put_to_memory(v);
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
        costs_.assign(n, 0);
        const std::vector<int> weights = weights_of_places();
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
                for (const Reg r : e.reads) {
                    ++uses_[r];
                    costs_[r] += weights[i];
                }
                if (ins.size == 1)
                    for (const Operand* o : {&ins.a, &ins.b})
                        if (o->is_register() && !(o == &ins.a && (ins.op == Mop::MovZero || ins.op == Mop::MovSign)) && !(ins.op == Mop::Mov && ins.a.is_register() && ins.b.is_register())
                            && !(o == &ins.b && is_shift(ins.op))) needs_byte_[o->reg] = true;
            }
        }
        // (what is there from the start is written by nothing)
        blocks.front().live_in.each([&](Reg a) { blocks.front().live_in.each([&](Reg b) { meet(a, b); }); });
    }
    // How much a load at each instruction costs: for speed eight times as much in a loop.
    std::vector<int> weights_of_places() const {
        std::vector<int> weights(u_.code.size(), 1);
        if (u_.favour_size) return weights;
        std::map<int, std::pair<std::size_t, std::size_t>> loops;       // by their labels
        for (std::size_t i = 0; i < u_.code.size(); ++i) {
            const Ins& ins = u_.code[i];
            if (ins.op == Mop::Label) loops[ins.label] = {i, i};
            if (ins.op != Mop::Jump && ins.op != Mop::JumpIf) continue;
            if (const auto loop = loops.find(ins.label); loop != loops.end()) loop->second.second = i;
        }
        for (const auto& [label, loop] : loops)
            if (loop.second > loop.first)
                for (std::size_t i = loop.first; i <= loop.second; ++i) weights[i] = std::min(weights[i] * 8, 1 << 15);
        return weights;
    }
    bool has_frame() const { return u_.keeps_frame || u_.asks_frame; }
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
                costs_[a] += costs_[b];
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
        std::vector<int> degrees(n);      // of the neighbours that are not taken yet
        for (Reg r = 0; r < n; ++r) degrees[r] = static_cast<int>(near_[r].size());
        const auto degree = [&](Reg r) { return degrees[r]; };
        while (!left.empty()) {
            // The one with most neighbours among those that will find a register; the last of equals.
            auto best = left.end();
            int most = -1;
            for (auto i = left.begin(); i != left.end(); ++i)
                if (const int d = degree(*i); d < (has_frame() ? kColoursBesideFrame : kColours) && d >= most) {
                    most = d;
                    best = i;
                }
            if (best == left.end()) best = std::ranges::min_element(left, {}, [&](Reg r) { return u_.value(r).no_spill ? 1e18 : static_cast<double>(costs_[r]) / degree(r); });
            for (const Reg k : near_[*best]) --degrees[k];
            taken.push_back(*best);
            left.erase(best);
        }
        chosen_.assign(n, kNoReg);
        for (Reg r = 0; r < kFirstVirtual; ++r) chosen_[r] = r;
        failed_ = kNoReg;
        all_failed_.clear();
        for (std::size_t i = taken.size(); i-- > 0;) {
            const Reg r = taken[i];
            RegSet open = static_cast<RegSet>(needs_byte_[r] ? kWithBytes : 0xFF & ~bit(ESP));
            if (has_frame()) open &= static_cast<RegSet>(~bit(EBP));
            for (const Reg k : near_[r])
                if (chosen_[k] != kNoReg) open &= static_cast<RegSet>(~bit(chosen_[k]));
            const auto free = std::ranges::find_if(kOrder, [&](Reg k) { return (open & bit(k)) != 0; });
            if (free == kOrder.end()) {
                if (failed_ == kNoReg) failed_ = r;
                else all_failed_.push_back(r);
            } else chosen_[r] = *free;
        }
        return failed_ == kNoReg;
    }
    bool uses_or_near(Reg r) const { return uses_[r] > 0 || !near_[r].empty() || std::ranges::any_of(u_.code, [&](const Ins& i) { return i.a.is_register() && find(i.a.reg) == r; }); }

    void write() {
        for (Reg r = kFirstVirtual; r < count(); ++r)
            if (const int v = u_.value(r).variable; v >= 0 && chosen_[find(r)] != kNoReg) u_.kept.push_back({.variable = v, .reg = chosen_[find(r)]});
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
        // One that is used by the instruction after the one that makes it holds no register for longer than its loads and stores would.
        const std::vector<bool> brief = brief_ones();
        if (!std::ranges::all_of(all, [&](Reg r) { return brief[r]; })) std::erase_if(all, [&](Reg r) { return brief[r]; });
        return *std::ranges::min_element(all, {}, [&](Reg r) { return static_cast<double>(costs_[r]) / static_cast<double>(near_[find(r)].size() + 1); });
    }
    std::vector<bool> brief_ones() {
        std::vector<std::size_t> first(count(), u_.code.size()), last(count(), 0);
        for (std::size_t at = 0; at < u_.code.size(); ++at)
            each_register(u_.code[at], [&](Reg& r) {
                first[r] = std::min(first[r], at);
                last[r] = at;
            });
        std::vector<bool> brief(count());
        for (Reg r = kFirstVirtual; r < count(); ++r) brief[r] = last[r] <= first[r] + 1;
        return brief;
    }
    void put_to_memory(Reg v) {
        // What comes from a parameter's place, or is a number, is loaded again where it is used.
        int writes = 0;
        std::optional<Ins> again;
        for (const Ins& i : u_.code)
            if (i.a.is_register() && i.a.reg == v && writes_first(i)) {
                ++writes;
                if (i.op == Mop::Mov && (i.b.is_immediate() || (i.b.is_memory() && i.b.local >= 0 && u_.slots[static_cast<std::size_t>(i.b.local)].parameter && u_.value(v).local == i.b.local))) again = i;
            }
        if (writes != 1) again.reset();
        Operand home;
        home.kind = Operand::Kind::Memory;
        if (!again) {
            home.local = static_cast<int>(u_.slots.size());
            u_.slots.push_back({.is_spill = true});
        }
        if (const int variable = u_.value(v).variable; variable >= 0) u_.kept.push_back({.variable = variable, .slot = home.local});
        std::vector<Ins> code;
        Reg at_hand = kNoReg;       // it has the value, from the instruction before
        for (Ins i : u_.code) {
            if (again && i.op == Mop::Mov && i.a.is_register() && i.a.reg == v && writes_first(i)) continue;
            bool found = false;
            each_register(i, [&](const Reg& r) { found = found || r == v; });
            if (!found) {
                at_hand = kNoReg;
                code.push_back(i);
                continue;
            }
            const Effects e = effects_of(i);
            const bool reads = std::ranges::find(e.reads, v) != e.reads.end(), wrote = std::ranges::find(e.writes, v) != e.writes.end();
            const bool has_it = reads && at_hand != kNoReg;
            const Reg t = has_it ? at_hand : u_.make({-1, -1, true});
            at_hand = again ? kNoReg : t;
            each_register(i, [&](Reg& r) { if (r == v) r = t; });
            if (reads && !has_it) {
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
    std::vector<std::int64_t> costs_;       // of its loads, were it in memory
    std::vector<bool> needs_byte_;
    Reg failed_ = kNoReg;
    std::vector<Reg> all_failed_;       // the others
};

}  // namespace

void colour(Unit& u) { Colouring(u).run(); }

void reload_less(Unit& u) {
    const auto spill = [&](const Operand& o) { return o.is_memory() && o.local >= 0 && u.slots[static_cast<std::size_t>(o.local)].is_spill ? o.local : -1; };
    if (std::ranges::none_of(u.slots, &Slot::is_spill)) return;
    const std::vector<Block> blocks = blocks_of(u.code, u.values.size() + kFirstVirtual, u.labels);
    // What a register still has is not loaded again.
    for (const Block& b : blocks) {
        std::array<int, kFirstVirtual> has;
        has.fill(-1);
        for (std::size_t at = b.begin; at < b.end; ++at) {
            Ins& i = u.code[at];
            const int stored = spill(i.a);
            if (i.op == Mop::Mov && stored >= 0) {
                std::ranges::replace(has, stored, -1);
                if (i.b.is_register()) has[i.b.reg] = stored;
                continue;
            }
            const int loaded = i.op == Mop::Mov && i.a.is_register() ? spill(i.b) : -1;
            if (loaded >= 0) {
                if (has[i.a.reg] == loaded) {
                    i = {};
                    continue;
                }
                if (const auto other = std::ranges::find(has, loaded); other != has.end()) i.b = in(static_cast<Reg>(other - has.begin()));
            }
            for (const Reg r : effects_of(i).writes) has[r] = -1;
            if (loaded >= 0) has[i.a.reg] = loaded;
        }
    }
    // Nor is stored what nothing loads: neither the rest of the block nor, when it says nothing, a block that begins with a load.
    std::vector<bool> loaded_first(u.slots.size(), false);
    const auto loads = [&](const Ins& i, int slot) { return spill(i.b) == slot || spill(i.c) == slot || (spill(i.a) == slot && i.op != Mop::Mov); };
    for (const Block& b : blocks) {
        std::vector<bool> known(u.slots.size(), false);
        for (std::size_t at = b.begin; at < b.end; ++at)
            for (const Operand* o : {&u.code[at].a, &u.code[at].b, &u.code[at].c})
                if (const int slot = spill(*o); slot >= 0 && !known[static_cast<std::size_t>(slot)]) {
                    known[static_cast<std::size_t>(slot)] = true;
                    if (loads(u.code[at], slot)) loaded_first[static_cast<std::size_t>(slot)] = true;
                }
    }
    for (const Block& b : blocks) {
        std::vector<bool> wanted = loaded_first;
        for (std::size_t at = b.end; at-- > b.begin;) {
            Ins& i = u.code[at];
            if (const int stored = spill(i.a); i.op == Mop::Mov && stored >= 0) {
                if (!wanted[static_cast<std::size_t>(stored)]) i = {};
                else wanted[static_cast<std::size_t>(stored)] = false;
                continue;
            }
            for (const Operand* o : {&i.a, &i.b, &i.c})
                if (const int slot = spill(*o); slot >= 0) wanted[static_cast<std::size_t>(slot)] = true;
        }
    }
    std::erase_if(u.code, [](const Ins& i) { return i.op == Mop::Nothing; });
}

}  // namespace cb::build::codegen32
