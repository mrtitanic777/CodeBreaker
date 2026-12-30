#include "build/codegen32/tidy.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <utility>

namespace cb::build::codegen32 {

namespace {

constexpr bool has_other_effects(Mop op) {
    switch (op) {
    case Mop::Push: case Mop::Pop: case Mop::Call: case Mop::CallThrough: case Mop::Jump: case Mop::JumpIf: case Mop::Label: case Mop::Return: case Mop::ReturnPart: case Mop::JumpTable: case Mop::MakeFrame: case Mop::DropFrame: case Mop::Raw: case Mop::Float: return true;
    default: return false;
    }
}

// --- webs ---
class Webs {
public:
    explicit Webs(Unit& u) : u_(u) {}
    void run() {
        const std::size_t registers = u_.values.size() + kFirstVirtual;
        blocks_ = blocks_of(u_.code, registers, u_.labels);
        // A number for each place a register is written, and one for what it has at the start.
        std::vector<Reg> of_def;
        std::vector<int> def_at(u_.code.size(), -1);
        for (Reg r = 0; r < registers; ++r) of_def.push_back(r);
        for (std::size_t i = 0; i < u_.code.size(); ++i)
            if (const Reg r = written(u_.code[i]); r != kNoReg) {
                def_at[i] = static_cast<int>(of_def.size());
                of_def.push_back(r);
            }
        joined_.resize(of_def.size());
        std::iota(joined_.begin(), joined_.end(), 0);
        std::vector<std::vector<Reg>> defs_of(registers);
        for (std::size_t d = 0; d < of_def.size(); ++d) defs_of[of_def[d]].push_back(static_cast<Reg>(d));

        std::vector<RegisterSet> in(blocks_.size(), RegisterSet(of_def.size())), out = in;
        for (Reg r = kFirstVirtual; r < registers; ++r) in[0].add(r);
        const auto pass = [&](RegisterSet& now, std::size_t i) {
            if (def_at[i] < 0) return;
            for (const Reg d : defs_of[of_def[static_cast<std::size_t>(def_at[i])]]) now.remove(d);
            now.add(static_cast<Reg>(def_at[i]));
        };
        for (bool again = true; again;) {
            again = false;
            for (std::size_t b = 0; b < blocks_.size(); ++b) {
                for (const int from : blocks_[b].before) in[b].add_all(out[static_cast<std::size_t>(from)]);
                RegisterSet now = in[b];
                for (std::size_t i = blocks_[b].begin; i < blocks_[b].end; ++i) pass(now, i);
                again = out[b].add_all(now) || again;
            }
        }
        // Every reading joins the writings that reach it.
        std::vector<std::vector<std::pair<Reg, int>>> read(u_.code.size());
        for (std::size_t b = 0; b < blocks_.size(); ++b) {
            RegisterSet now = in[b];
            for (std::size_t i = blocks_[b].begin; i < blocks_[b].end; ++i) {
                for (const Reg r : effects_of(u_.code[i]).reads) {
                    if (!is_virtual(r)) continue;
                    int one = -1;
                    for (const Reg d : defs_of[r])
                        if (now.has(d)) one = one < 0 ? find(static_cast<int>(d)) : join(one, static_cast<int>(d));
                    if (one < 0) one = static_cast<int>(r);
                    read[i].emplace_back(r, one);
                }
                if (def_at[i] >= 0 && reads_first(u_.code[i]))
                    for (const auto& [r, d] : read[i])
                        if (r == of_def[static_cast<std::size_t>(def_at[i])]) join(d, def_at[i]);
                pass(now, i);
            }
        }
        std::map<int, Reg> name;
        std::vector<Value> values;
        const auto of = [&](Reg r, int d) {
            const auto [at, is_new] = name.try_emplace(find(d), kNoReg);
            if (is_new) {
                values.push_back(u_.value(r));
                at->second = kFirstVirtual + static_cast<Reg>(values.size()) - 1;
            }
            return at->second;
        };
        for (std::size_t i = 0; i < u_.code.size(); ++i) {
            Ins& ins = u_.code[i];
            const Reg w = written(ins);
            const bool keeps = w != kNoReg && !reads_first(ins);
            const Operand a = ins.a;
            if (keeps) ins.a = {};
            each_register(ins, [&](Reg& r) {
                if (!is_virtual(r)) return;
                for (const auto& [was, d] : read[i])
                    if (was == r) {
                        r = of(was, d);
                        return;
                    }
                r = of(r, def_at[i]);      // (xor r,r)
            });
            if (keeps) {
                ins.a = a;
                ins.a.reg = of(w, def_at[i]);
            }
        }
        u_.values = std::move(values);
    }

private:
    static Reg written(const Ins& i) { return writes_first(i) && i.a.is_register() && is_virtual(i.a.reg) ? i.a.reg : kNoReg; }
    int find(int d) {
        while (joined_[static_cast<std::size_t>(d)] != d) d = joined_[static_cast<std::size_t>(d)] = joined_[static_cast<std::size_t>(joined_[static_cast<std::size_t>(d)])];
        return d;
    }
    int join(int a, int b) {
        a = find(a);
        b = find(b);
        joined_[static_cast<std::size_t>(std::max(a, b))] = std::min(a, b);
        return std::min(a, b);
    }
    Unit& u_;
    std::vector<Block> blocks_;
    std::vector<int> joined_;
};

// --- copies and loads at hand ---
bool uses_register(const Operand& o, Reg r) { return (o.is_register() && o.reg == r) || (o.is_memory() && (o.base == r || o.index == r)); }

bool takes_number(const Ins& i, const Operand& at) {
    if (&at == &i.a) return i.op == Mop::Push;
    if (&at != &i.b) return false;
    return i.op <= Mop::Cmp || i.op == Mop::Mov || i.op == Mop::Test;
}

void use_what_is_at_hand(Unit& u) {
    struct Held {
        Operand memory;
        int size;
        Reg reg;
    };
    std::map<Reg, std::pair<Operand, int>> copies;       // what a register is a copy of
    std::vector<Held> held;
    const auto forget = [&](Reg r) {
        copies.erase(r);
        std::erase_if(copies, [&](const auto& c) { return c.second.first.is_register() && c.second.first.reg == r; });
        std::erase_if(held, [&](const Held& h) { return h.reg == r || uses_register(h.memory, r); });
    };
    for (Ins& i : u.code) {
        if (i.op == Mop::Label) {
            copies.clear();
            held.clear();
            continue;
        }
        const auto replace = [&](Operand& o) {
            if (o.is_register() && is_virtual(o.reg)) {
                const auto c = copies.find(o.reg);
                if (c == copies.end()) return;
                if (c->second.first.is_register() ? true : takes_number(i, o)) {
                    if (c->second.first.is_immediate() && c->second.first.symbol != 0 && i.size != 4) return;
                    Operand with = c->second.first;
                    if (with.is_number() && i.size < 4) with.value = i.size == 1 ? static_cast<std::int8_t>(with.value) : static_cast<std::int16_t>(with.value);
                    o = with;
                }
            } else if (o.is_memory()) {
                for (Reg* r : {&o.base, &o.index})
                    if (*r != kNoReg && is_virtual(*r)) {
                        const auto c = copies.find(*r);
                        if (c != copies.end() && c->second.first.is_register()) *r = c->second.first.reg;
                        else if (c != copies.end() && c->second.first.is_number() && r == &o.base) {
                            o.value = static_cast<std::int32_t>(static_cast<std::uint32_t>(o.value) + static_cast<std::uint32_t>(c->second.first.value));
                            *r = kNoReg;
                        }
                    }
            }
        };
        if (!(writes_first(i) && i.a.is_register())) replace(i.a);
        const bool same = i.a.is_register() && i.b == i.a;
        if (!same) replace(i.b);
        if (i.op == Mop::Mov && i.a.is_register() && i.b.is_memory() && !i.b.is_volatile)
            for (const Held& h : held)
                if (h.size == i.size && h.memory == i.b) {
                    i.b = in(h.reg);
                    break;
                }
        const Effects e = effects_of(i);
        for (const Reg r : e.writes) forget(r);
        if (e.writes_memory) {
            if (i.op == Mop::Call || i.op == Mop::CallThrough || i.op == Mop::Raw)
                std::erase_if(held, [&](const Held& h) { return h.memory.symbol != 0 || h.memory.base != kNoReg || h.memory.index != kNoReg || h.memory.local < 0 || !u.slots[static_cast<std::size_t>(h.memory.local)].parameter || u.slots[static_cast<std::size_t>(h.memory.local)].is_array; });
            else if (i.op != Mop::Push) std::erase_if(held, [&](const Held& h) { return may_overlap(u, h.memory, h.size, i.a, i.size); });
        }
        if (i.op == Mop::Mov) {
            if (i.a.is_register() && is_virtual(i.a.reg)) {
                if ((i.b.is_register() && is_virtual(i.b.reg) && i.b.reg != i.a.reg) || i.b.is_immediate()) copies[i.a.reg] = {i.b, i.size};
                else if (i.b.is_memory() && !i.b.is_volatile && !uses_register(i.b, i.a.reg)) held.push_back({i.b, i.size, i.a.reg});
            } else if (i.a.is_memory() && !i.a.is_volatile && i.b.is_register() && is_virtual(i.b.reg)) held.push_back({i.a, i.size, i.b.reg});
        }
    }
}

// *p++: what is right after the change and wants the old value goes before it.
void changes_after_use(Unit& u) {
    std::vector<int> named(u.values.size() + kFirstVirtual, 0);
    for (Ins& i : u.code) each_register(i, [&](const Reg& r) { ++named[r]; });
    for (std::size_t i = 0; i + 2 < u.code.size(); ++i) {
        Ins &copy = u.code[i], &change = u.code[i + 1], &use = u.code[i + 2];
        if (copy.op != Mop::Mov || copy.size != 4 || !copy.a.is_register() || !copy.b.is_register() || !is_virtual(copy.a.reg) || !is_virtual(copy.b.reg) || named[copy.a.reg] != 2) continue;
        const Reg old = copy.a.reg, now = copy.b.reg;
        if ((change.op != Mop::Add && change.op != Mop::Sub) || !change.a.is_register() || change.a.reg != now || !change.b.is_number()) continue;
        if (use.op == Mop::Cmp || use.op == Mop::Label || ends_block(use.op) || effects_of(use).reads_flags) continue;
        const auto wants_flags = [&](std::size_t at) { return at < u.code.size() && effects_of(u.code[at]).reads_flags; };
        if (wants_flags(i + 3) || wants_flags(i + 4)) continue;      // (the carry of a sum of 8 bytes, or a jump)
        bool has_old = false, has_now = false;
        each_register(use, [&](const Reg& r) {
            has_old = has_old || r == old;
            has_now = has_now || r == now;
        });
        if (!has_old || has_now || (use.a.is_register() && use.a.reg == old)) continue;
        // what it loads for the next instruction is used before the change too, but by a comparison
        const bool loads = use.op == Mop::Mov && use.a.is_register() && is_virtual(use.a.reg) && named[use.a.reg] == 2 && i + 3 < u.code.size();
        bool goes_along = false, has_loaded = false;
        if (loads) {
            Ins& next = u.code[i + 3];
            bool next_has_now = false;
            each_register(next, [&](const Reg& r) {
                has_loaded = has_loaded || r == use.a.reg;
                next_has_now = next_has_now || r == now;
            });
            if (has_loaded && next.op == Mop::Cmp) continue;
            goes_along = has_loaded && !next_has_now && next.op <= Mop::Imul && !effects_of(next).reads_flags;
        }
        each_register(use, [&](Reg& r) {
            if (r == old) r = now;
        });
        copy = use;
        if (goes_along) {
            use = change;
            change = u.code[i + 3];
            u.code[i + 3] = {};
        } else use = {};
    }
    std::erase_if(u.code, [](const Ins& i) { return i.op == Mop::Nothing; });
}

// --- where parameters are loaded ---
class Loads {
public:
    explicit Loads(Unit& u) : u_(u) {}
    void run() {
        const std::size_t registers = u_.values.size() + kFirstVirtual;
        std::map<Reg, Ins> loads;
        bool at_entry = true;
        std::vector<Ins> code;
        for (const Ins& i : u_.code) {
            at_entry = at_entry && i.op != Mop::Label && !ends_block(i.op);
            if (at_entry && i.op == Mop::Mov && i.a.is_register() && is_virtual(i.a.reg) && !loads.contains(i.a.reg) && i.b.is_memory() && i.b.local >= 0 && i.b.base == kNoReg && i.b.index == kNoReg
                && u_.slots[static_cast<std::size_t>(i.b.local)].parameter && u_.value(i.a.reg).local == i.b.local) loads.emplace(i.a.reg, i);
            else code.push_back(i);
        }
        if (loads.empty()) return;
        const std::vector<Block> blocks = blocks_of(code, registers, u_.labels);
        find_dominators(blocks);
        std::vector<std::vector<Ins>> before(code.size() + 1);
        for (std::size_t i = 0; i < code.size(); ++i) {
            // (what is stored first, then its address; the index before the base)
            const Ins& at = code[i];
            // and what is compared goes in its order
            const Operand &one = at.op == Mop::Cmp ? at.a : at.b, &two = at.op == Mop::Cmp ? at.b : at.a;
            for (const Reg v : {one.reg, one.index, one.base, two.reg, two.index, two.base}) {
                const auto l = loads.find(v);
                if (l == loads.end()) continue;
                const Ins load = l->second;
                loads.erase(l);
                before[place(code, blocks, v)].push_back(load);
            }
        }
        u_.code.clear();
        for (std::size_t i = 0; i < code.size(); ++i) {
            u_.code.insert(u_.code.end(), before[i].begin(), before[i].end());
            u_.code.push_back(code[i]);
        }
    }

private:
    void find_dominators(const std::vector<Block>& blocks) {
        const std::size_t n = blocks.size();
        over_.assign(n, std::vector<bool>(n, true));
        over_[0].assign(n, false);
        over_[0][0] = true;
        for (bool again = true; again;) {
            again = false;
            for (std::size_t b = 1; b < n; ++b) {
                std::vector<bool> now(n, !blocks[b].before.empty());
                for (const int from : blocks[b].before)
                    for (std::size_t k = 0; k < n; ++k) now[k] = now[k] && over_[static_cast<std::size_t>(from)][k];
                now[b] = true;
                if (now != over_[b]) {
                    over_[b] = std::move(now);
                    again = true;
                }
            }
        }
        in_loop_.assign(n, false);
        for (std::size_t b = 0; b < n; ++b) {
            std::vector<bool> seen(n, false);
            std::vector<int> todo = blocks[b].after;
            while (!todo.empty()) {
                const auto k = static_cast<std::size_t>(todo.back());
                todo.pop_back();
                if (seen[k]) continue;
                seen[k] = true;
                todo.insert(todo.end(), blocks[k].after.begin(), blocks[k].after.end());
            }
            in_loop_[b] = seen[b];
        }
    }
    static bool reads(Ins i, Reg v) {
        bool found = false;
        each_register(i, [&](const Reg& r) { found = found || r == v; });
        return found;
    }
    // Before which instruction: the first that uses it in the last block all its uses come after, outside loops.
    std::size_t place(const std::vector<Ins>& code, const std::vector<Block>& blocks, Reg v) const {
        std::vector<std::size_t> used;
        for (std::size_t b = 0; b < blocks.size(); ++b)
            for (std::size_t i = blocks[b].begin; i < blocks[b].end; ++i)
                if (reads(code[i], v)) {
                    used.push_back(b);
                    break;
                }
        std::size_t best = 0, depth = 0;
        for (std::size_t b = 0; b < blocks.size(); ++b) {
            if (in_loop_[b] || !std::ranges::all_of(used, [&](std::size_t k) { return over_[k][b]; })) continue;
            const auto d = static_cast<std::size_t>(std::ranges::count(over_[b], true));
            if (d > depth) {
                depth = d;
                best = b;
            }
        }
        // or between a block and the loop it falls into
        for (std::size_t h = 1; h < blocks.size(); ++h) {
            if (!in_loop_[h] || code[blocks[h].begin].op != Mop::Label || !std::ranges::all_of(used, [&](std::size_t k) { return over_[k][h]; })) continue;
            const std::size_t p = h - 1;      // (the only one from outside)
            const bool falls = std::ranges::find(blocks[h].before, static_cast<int>(p)) != blocks[h].before.end() && code[blocks[p].end - 1].op != Mop::Jump
                               && !(code[blocks[p].end - 1].op == Mop::JumpIf && code[blocks[p].end - 1].label == code[blocks[h].begin].label);
            if (!falls || !std::ranges::all_of(blocks[h].before, [&](int k) { return static_cast<std::size_t>(k) == p || over_[static_cast<std::size_t>(k)][h]; }) || in_loop_[p]) continue;
            if (static_cast<std::size_t>(std::ranges::count(over_[h], true)) > depth) return blocks[h].begin;
        }
        if (depth == 0) return 0;      // (the function begins with the loop)
        const Block& b = blocks[best];
        for (std::size_t i = b.begin; i < b.end; ++i)
            if (reads(code[i], v)) return i;
        std::size_t at = b.end;
        while (at > b.begin && (code[at - 1].op == Mop::JumpIf || ends_block(code[at - 1].op))) --at;
        return at;
    }

    Unit& u_;
    std::vector<std::vector<bool>> over_;      // [b][k]: every way to b goes through k
    std::vector<bool> in_loop_;
};

}  // namespace

bool may_overlap(const Unit& u, const Operand& a, int a_size, const Operand& b, int b_size) {
    if (!a.is_memory() || !b.is_memory()) return false;
    const auto apart = [&] {
        const std::int64_t x = a.value, y = b.value;
        return x + a_size <= y || y + b_size <= x;
    };
    const bool same_registers = a.base == b.base && a.index == b.index && a.scale == b.scale;
    if (a.local >= 0 || b.local >= 0) {
        if (a.local >= 0 && b.local >= 0) return a.local == b.local && !(same_registers && apart());
        const Operand &slot = a.local >= 0 ? a : b, &other = a.local >= 0 ? b : a;
        // only through a pointer to it (a slot that is a value's own has none)
        return (other.base != kNoReg || other.index != kNoReg) && u.slots[static_cast<std::size_t>(slot.local)].is_array;
    }
    if (a.symbol != 0 && b.symbol != 0 && a.symbol != b.symbol) return false;
    return !(a.symbol == b.symbol && same_registers && apart());
}

void drop_unread(Unit& u) {
    for (bool again = true; again;) {
        again = false;
        const std::vector<Block> blocks = blocks_of(u.code, u.values.size() + kFirstVirtual, u.labels);
        for (const Block& b : blocks) {
            RegisterSet live = b.live_out;
            for (std::size_t i = b.end; i-- > b.begin;) {
                Ins& ins = u.code[i];
                if (ins.op == Mop::Nothing) continue;
                const Effects e = effects_of(ins);
                bool wanted = has_other_effects(ins.op) || e.writes_memory || e.writes.empty() || ins.b.is_volatile;
                if (u.loads_may_fault) wanted = wanted || may_fault(ins);
                for (const Reg r : e.writes) wanted = wanted || live.has(r) || r == ESP || r == EBP;
                if (ins.op == Mop::Cmp || ins.op == Mop::Test) wanted = true;
                if (!wanted && e.writes_flags)      // a jump may still look at them
                    for (std::size_t k = i + 1; k < b.end && !wanted; ++k) {
                        const Effects next = effects_of(u.code[k]);
                        if (next.reads_flags) wanted = true;
                        if (next.writes_flags) break;
                    }
                if (wanted) step_back(ins, live);
                else {
                    ins = {};
                    again = true;
                }
            }
        }
        std::erase_if(u.code, [](const Ins& i) { return i.op == Mop::Nothing; });
    }
}

void drop_jumps(Unit& u) {
    for (bool again = true; again;) {
        again = false;
        // what no way leads to
        std::vector<Ins> code;
        bool reached = true;
        std::vector<bool> used(static_cast<std::size_t>(u.labels), false);
        for (const Ins& i : u.code)
            each_target(i, [&](int label) { used[static_cast<std::size_t>(label)] = true; });
        for (const int label : u.ways_in) used[static_cast<std::size_t>(label)] = true;
        for (const Ins& i : u.code) {
            if (i.op == Mop::Label) {
                if (!used[static_cast<std::size_t>(i.label)]) {
                    again = true;
                    continue;
                }
                reached = true;
            }
            if (!reached) {
                again = true;
                continue;
            }
            code.push_back(i);
            if (i.op == Mop::Jump || i.op == Mop::Return || i.op == Mop::ReturnPart || i.op == Mop::JumpTable) reached = false;
        }
        // jumps to what comes next, and to other jumps
        std::map<int, int> leads;
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (code[i].op != Mop::Label) continue;
            std::size_t k = i;
            while (k < code.size() && code[k].op == Mop::Label) ++k;
            if (k < code.size() && code[k].op == Mop::Jump && code[k].label != code[i].label) leads[code[i].label] = code[k].label;
        }
        const auto follow = [&](int& label) {
            int hops = 0;
            for (auto to = leads.find(label); to != leads.end() && hops < 8; to = leads.find(label), ++hops) label = to->second;
        };
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (code[i].op == Mop::JumpTable) each_target(code[i], follow);
            if ((code[i].op != Mop::Jump && code[i].op != Mop::JumpIf) || code[i].written) continue;
            // a jump over a jump
            if (code[i].op == Mop::JumpIf && i + 2 < code.size() && code[i + 1].op == Mop::Jump && !code[i + 1].written) {
                std::size_t k = i + 2;
                while (k < code.size() && code[k].op == Mop::Label && code[k].label != code[i].label) ++k;
                if (k < code.size() && code[k].op == Mop::Label) {
                    code[i].condition = opposite(code[i].condition);
                    code[i].label = code[i + 1].label;
                    code[i + 1] = {};
                    again = true;
                }
            }
            each_target(code[i], follow);
            std::size_t k = i + 1;
            while (k < code.size() && code[k].op == Mop::Label && code[k].label != code[i].label) ++k;
            if (k < code.size() && code[k].op == Mop::Label) {
                code[i] = {};
                again = true;
            }
        }
        std::erase_if(code, [](const Ins& i) { return i.op == Mop::Nothing; });
        u.code = std::move(code);
    }
}

void tidy(Unit& u) {
    drop_jumps(u);
    Webs(u).run();
    use_what_is_at_hand(u);
    use_what_is_at_hand(u);
    drop_unread(u);
    changes_after_use(u);
    drop_jumps(u);
    Loads(u).run();
}

}  // namespace cb::build::codegen32
