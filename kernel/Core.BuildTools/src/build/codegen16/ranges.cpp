#include "build/codegen16/ranges.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <numeric>
#include <utility>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

constexpr RegSet kOpen = bit(CX) | bit(DX) | bit(SI) | bit(DI);   // the registers of the first choice; BX comes later

// A straight piece of the function.
struct Block {
    std::size_t from = 0, to = 0;   // its steps
    std::vector<std::size_t> after, before;
    int loop = -1;                  // the innermost loop around it
    RegSet needs = 0;               // the registers its own code works in, and those given to ranges that cover it
};
struct Loop {
    std::size_t first = 0, last = 0;   // blocks
    int around = -1;
};

// Neighbouring blocks in which a variable is wanted.
struct Range {
    std::size_t variable = 0, first = 0, last = 0;
    int uses = 0;
    bool makes_address = false, is_written = false, is_there = true;   // (is_there: not one that another took in)
    int beside = 0;           // how many it overlaps
    std::int64_t price = 0;
    Reg given = kNoReg;       // (none: it stays in memory)
    bool chosen = false;      // it is to get a register
    std::size_t family = 0;
    RegSet needs = 0;
};

class Ranges {
public:
    Ranges(const Function& f, const std::vector<bool>& may) : f_(f), may_(may), count_(f.locals.size()) {}

    std::optional<RangeRegisters> run() {
        if (!find_blocks()) return {};
        find_wanted();
        for (std::size_t b = 0; b < blocks_.size(); ++b) {
            now_ = b;
            at_hand_ = {};
            for (std::size_t s = blocks_[b].from; s < blocks_[b].to; ++s)
                if (const Step& step = f_.body[s]; step.value && !is_loops_copy(step)) {
                    find_needs(*step.value);
                    find_uses(*step.value, false);
                    // (what a variable was just changed to is at hand for the next step)
                    const Node& e = *step.value;
                    at_hand_ = {};
                    if (e.op == Op::Update && e.a->op == Op::LocalAddress) at_hand_ = variable(e.a->local);
                }
        }
        std::erase_if(ranges_, [](const Range& r) { return !r.is_there; });
        find_families();
        find_prices();
        choose();
        give();
        if (!pays()) return {};
        move_to_bx();
        std::optional<std::vector<RegSet>> homes = of_locals();
        if (!homes) return {};
        std::vector<Reg> order;
        for (const std::size_t i : order_)
            if (ranges_[i].given != kNoReg && std::ranges::find(order, ranges_[i].given) == order.end()) order.push_back(ranges_[i].given);
        RegSet at_start = 0;
        for (const Range& r : ranges_)
            if (r.first == 0 && r.given != kNoReg && wanted_[0][r.variable]) at_start |= bit(r.given);
        return RangeRegisters{*std::move(homes), std::move(order), at_start};
    }

private:
    std::size_t variable(int local) const {
        const Local& l = f_.locals[static_cast<std::size_t>(local)];
        return static_cast<std::size_t>(l.home >= 0 ? l.home : local);
    }
    // (`copy = parameter`, put before a loop by copy_for_loops: for Microsoft C it is one variable)
    bool is_loops_copy(const Step& s) const {
        const Node* e = s.value;
        return e && e->op == Op::Assign && e->a->op == Op::LocalAddress && e->b->op == Op::Load && e->b->a->op == Op::LocalAddress && e->a->local != e->b->a->local &&
               variable(e->a->local) == variable(e->b->a->local);
    }
    bool is_candidate(int local) const {
        const auto l = static_cast<std::size_t>(local);
        return may_[l] && (f_.locals[l].size == 2 || f_.locals[l].type == Type::Far) && !f_.locals[l].is_record;
    }

    bool find_blocks() {
        const std::vector<Step>& body = f_.body;
        std::vector<std::size_t> at(static_cast<std::size_t>(f_.labels), 0);
        for (std::size_t s = 0; s < body.size();) {
            Block b;
            b.from = s;
            while (s < body.size() && body[s].kind == Step::Kind::Label) at[static_cast<std::size_t>(body[s++].label)] = blocks_.size();
            while (s < body.size() && body[s].kind == Step::Kind::Evaluate) ++s;
            if (s < body.size() && body[s].kind != Step::Kind::Label) ++s;
            b.to = s;
            blocks_.push_back(b);
        }
        if (blocks_.empty()) return false;
        for (std::size_t b = 0; b < blocks_.size(); ++b) {
            const Step& last = body[blocks_[b].to - 1];
            const auto leads = [&](std::size_t to) {
                if (to >= blocks_.size() || std::ranges::find(blocks_[b].after, to) != blocks_[b].after.end()) return;
                blocks_[b].after.push_back(to);
                blocks_[to].before.push_back(b);
            };
            if (last.kind != Step::Kind::Jump && last.kind != Step::Kind::Return && last.kind != Step::Kind::Switch) leads(b + 1);
            if (last.label >= 0 && last.kind != Step::Kind::Label) leads(at[static_cast<std::size_t>(last.label)]);
            for (const Case& c : last.cases) leads(at[static_cast<std::size_t>(c.label)]);
        }
        for (std::size_t b = 0; b < blocks_.size(); ++b) {   // the loops, an outer one before those in it
            std::size_t last = b;
            bool comes_back = false;
            for (const std::size_t from : blocks_[b].before)
                if (from >= b) last = std::max(last, from), comes_back = true;
            if (!comes_back) continue;
            const int around = blocks_[b].loop;
            if (around >= 0 && last > loops_[static_cast<std::size_t>(around)].last) return false;   // (they cross)
            for (std::size_t in = b; in <= last; ++in) blocks_[in].loop = static_cast<int>(loops_.size());
            loops_.push_back({b, last, around});
        }
        return !loops_.empty();
    }
    std::int64_t often(int loop) const {
        std::int64_t n = 1;
        for (; loop >= 0; loop = loops_[static_cast<std::size_t>(loop)].around) n *= 4;
        return n;
    }
    std::int64_t often(std::size_t block) const { return often(blocks_[block].loop); }
    // How often the way between two blocks is gone: by the loops around both.
    std::int64_t often(std::size_t from, std::size_t to) const {
        for (int loop = blocks_[from].loop; loop >= 0; loop = loops_[static_cast<std::size_t>(loop)].around)
            if (const Loop& l = loops_[static_cast<std::size_t>(loop)]; l.first <= to && to <= l.last) return often(loop);
        return 1;
    }

    // Which variables each block wants from the ones before it.
    void find_wanted() {
        const std::size_t n = blocks_.size();
        std::vector<std::vector<bool>> own(n, std::vector<bool>(count_, false)), given = own;
        const auto look = [&](const auto& self, const Node& e, std::size_t b) -> void {
            for (const Node* k : {e.a, e.b, e.c})
                if (k) self(self, *k, b);
            for (const Node* k : e.arguments) self(self, *k, b);
            if (!e.a || e.a->op != Op::LocalAddress || (e.op != Op::Load && e.op != Op::Assign && e.op != Op::Update)) return;
            const std::size_t v = variable(e.a->local);
            if (e.op != Op::Assign && !given[b][v]) own[b][v] = true;
            if (e.op == Op::Assign) given[b][v] = true;
        };
        for (std::size_t b = 0; b < n; ++b)
            for (std::size_t s = blocks_[b].from; s < blocks_[b].to; ++s)
                if (f_.body[s].value && !is_loops_copy(f_.body[s])) look(look, *f_.body[s].value, b);
        wanted_ = own;
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t b = n; b-- > 0;)
                for (const std::size_t to : blocks_[b].after)
                    for (std::size_t v = 0; v < count_; ++v)
                        if (wanted_[to][v] && !given[b][v] && !wanted_[b][v]) wanted_[b][v] = changed = true;
        }
    }

    // The registers that the code of a tree works in besides those of the variables.
    void find_needs(const Node& e) {
        RegSet& needs = blocks_[now_].needs;
        if (size_of(e.type) == 4) needs |= bit(AX) | bit(DX);
        const bool by_number = e.b && e.b->op == Op::Constant;
        const auto work = [&](Op op, bool in_place) {
            switch (op) {
            case Op::Mul: needs |= bit(AX) | bit(DX) | bit(CX); break;
            case Op::Div: case Op::Mod: needs |= bit(AX) | bit(DX) | bit(CX); break;
            case Op::Shl: case Op::Shr:
                if (in_place) needs |= bit(CX) | bit(DX) | bit(BX);
                else if (!by_number) needs |= bit(AX) | bit(CX);
                else if (e.b->value != 1 || op != Op::Shl) needs |= bit(AX);
                break;
            default: break;
            }
        };
        if (e.op == Op::Update) work(e.binary, true);
        else work(e.op, false);
        if (e.op == Op::Cast && e.a->type == Type::I8 && size_of(e.type) > 1) needs |= bit(AX);
        if (e.op == Op::Choose) needs |= bit(AX);
        if (e.op == Op::Not) needs |= bit(AX) | bit(BX);
        if (e.op == Op::Call) needs |= kBytes;
        if (e.op == Op::Fill) needs |= bit(AX) | bit(CX) | bit(BX) | bit(DI) | (e.a->type == Type::Far ? bit(DX) : 0);
        if (e.op == Op::Move) needs |= bit(AX) | bit(CX) | bit(SI) | bit(DI) | (e.a->type == Type::Far ? kBytes : 0);
        if (e.op == Op::Scan) needs |= kBytes | bit(DI);
        if ((e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update) && size_of(e.type) == 1) needs |= needs & bit(AX) ? bit(BX) : bit(AX);
        for (const Node* k : {e.a, e.b, e.c})
            if (k) find_needs(*k);
        for (const Node* k : e.arguments) find_needs(*k);
    }

    void find_uses(const Node& e, bool address) {
        const bool through = e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update;
        if (e.a) find_uses(*e.a, address || through);
        if (e.b) find_uses(*e.b, through ? false : address);
        if (e.c) find_uses(*e.c, address);
        for (const Node* k : e.arguments) find_uses(*k, false);
        if (through && e.a->op == Op::LocalAddress && is_candidate(e.a->local))
            use(variable(e.a->local), e.op == Op::Load && at_hand_ == variable(e.a->local) ? 0 : (e.op == Op::Update ? 3 : 2) + (address && e.op != Op::Load ? 1 : 0), address, e.op != Op::Load);
    }
    Range* range_at(std::size_t v, std::size_t block) {
        for (Range& r : ranges_)
            if (r.is_there && r.variable == v && r.first <= block && block <= r.last) return &r;
        return nullptr;
    }
    const Range* range_at(std::size_t v, std::size_t block) const { return const_cast<Ranges*>(this)->range_at(v, block); }
    void use(std::size_t v, int uses, bool address, bool written) {
        std::vector<std::size_t> further;
        if (Range* r = range_at(v, now_)) {
            r->uses += uses;
            r->makes_address = r->makes_address || address;
            r->is_written = r->is_written || written;
            return;
        }
        begin(v, now_, further);
        Range& r = ranges_.back();
        r.uses += uses;
        r.makes_address = r.makes_address || address;
        r.is_written = r.is_written || written;
        while (!further.empty()) {
            const std::size_t block = further.back();
            further.pop_back();
            if (!range_at(v, block)) begin(v, block, further);
        }
    }
    // A new range from a block on; `further`: the blocks it leads to that want the variable as well.
    void begin(std::size_t v, std::size_t block, std::vector<std::size_t>& further) {
        Range r;
        r.variable = v;
        r.first = r.last = block;
        for (;;) {
            const Block& b = blocks_[r.last];
            for (const std::size_t to : b.after)
                if (wanted_[to][v]) further.push_back(to);
            const std::size_t next = r.last + 1;
            if (next == blocks_.size() || !wanted_[next][v] || blocks_[next].loop != b.loop) break;
            if (std::ranges::none_of(blocks_[next].before, [&](std::size_t from) { return r.first <= from && from <= r.last; })) break;
            r.last = next;
        }
        for (Range& other : ranges_) {
            if (!other.is_there || other.variable != v || other.last < r.first || r.last < other.first) continue;
            other.is_there = false;
            r.first = std::min(r.first, other.first);
            r.last = std::max(r.last, other.last);
            r.uses += other.uses;
            r.makes_address = r.makes_address || other.makes_address;
            r.is_written = r.is_written || other.is_written;
        }
        ranges_.push_back(r);
    }

    void find_families() {
        for (std::size_t i = 0; i < ranges_.size(); ++i) ranges_[i].family = i;
        for (const Range& from : ranges_)
            for (std::size_t b = from.first; b <= from.last; ++b)
                for (const std::size_t to : blocks_[b].after) {
                    const Range* other = wanted_[to][from.variable] ? range_at(from.variable, to) : nullptr;
                    if (!other || other->family == from.family) continue;
                    const std::size_t old = other->family, now = from.family;
                    for (Range& r : ranges_)
                        if (r.family == old) r.family = now;
                }
    }
    static bool overlap(const Range& a, const Range& b) { return a.first <= b.last && b.first <= a.last; }
    void find_prices() {
        for (const Range& r : ranges_)
            for (Range& o : ranges_) {
                if (o.family != r.family) continue;
                o.makes_address = o.makes_address || r.makes_address;
                o.is_written = o.is_written || r.is_written;
            }
        for (Range& r : ranges_) {
            r.beside = static_cast<int>(std::ranges::count_if(ranges_, [&](const Range& o) { return &o != &r && overlap(o, r) && o.uses > 0; }));
            for (std::size_t b = r.first; b <= r.last; ++b) r.needs |= blocks_[b].needs;
            if (r.uses > 0) r.price = r.uses * 16 * often(r.last) / (r.beside + 1) + kUsed;
        }
        for (Range& r : ranges_) {
            if (r.uses > 0) continue;
            std::int64_t all = 0, n = 0;
            for (const Range& o : ranges_)
                if (&o != &r && o.family == r.family && o.uses > 0) all += o.price - kUsed, ++n;
            r.price = often(r.last) * 16 / (2 * r.beside + 2) + (n ? all / n / 2 : 0);
        }
    }
    // Which get a register at all.
    void choose() {
        std::vector<int> open(blocks_.size());
        for (std::size_t b = 0; b < blocks_.size(); ++b) open[b] = std::popcount(static_cast<RegSet>(kOpen & ~blocks_[b].needs));
        const auto least = [&](const Range& r) {
            int n = 4;
            for (std::size_t b = r.first; b <= r.last; ++b) n = std::min(n, open[b]);
            return n;
        };
        const auto take = [&](std::size_t i) {
            ranges_[i].chosen = true;
            for (std::size_t b = ranges_[i].first; b <= ranges_[i].last; ++b) --open[b];
            order_.push_back(i);
        };
        std::vector<std::size_t> left;
        for (std::size_t i = 0; i < ranges_.size(); ++i) left.push_back(i);
        std::vector<std::size_t> free_ones;
        for (std::size_t n = left.size(); n-- > 0;)
            if (const Range& r = ranges_[left[n]]; r.beside < std::popcount(static_cast<RegSet>(kOpen & ~r.needs)) && least(r) > 0) {
                free_ones.push_back(left[n]);
                for (std::size_t b = r.first; b <= r.last; ++b) --open[b];
                ranges_[left[n]].chosen = true;
                left.erase(left.begin() + static_cast<std::ptrdiff_t>(n));
            }
        order_ = free_ones;
        std::ranges::stable_sort(left, [&](std::size_t a, std::size_t b) { return ranges_[a].price > ranges_[b].price; });
        while (!left.empty()) {
            const std::int64_t dearest = ranges_[left.front()].price;
            const std::int64_t near = dearest <= kUsed ? dearest * 8 / 10 : (dearest - kUsed) * 8 / 10 + kUsed;
            std::size_t best = 0;
            for (std::size_t n = 1; n < left.size() && ranges_[left[n]].price >= near; ++n)
                if (ranges_[left[n]].uses > ranges_[left[best]].uses) best = n;
            const std::size_t i = left[best];
            left.erase(left.begin() + static_cast<std::ptrdiff_t>(best));
            if (least(ranges_[i]) > 0) take(i);
        }
        std::ranges::stable_sort(order_, [&](std::size_t a, std::size_t b) { return ranges_[a].price > ranges_[b].price; });
    }

    // The first register that is open; none: kNoReg.
    static Reg first_open(RegSet closed, bool makes_address) {
        if (makes_address)
            for (const Reg r : {SI, DI})
                if (!(closed & bit(r))) return r;
        for (const Reg r : {DX, CX, SI, DI})
            if (!(closed & bit(r))) return r;
        return kNoReg;
    }
    void give() {
        for (const std::size_t i : order_) {
            Range& r = ranges_[i];
            const auto closed_for = [&](const Range& o) {
                RegSet closed = 0;
                for (std::size_t b = o.first; b <= o.last; ++b) closed |= blocks_[b].needs;
                return closed;
            };
            RegSet closed = closed_for(r);
            if (first_open(closed, false) == kNoReg) {
                r.chosen = false;
                continue;
            }
            for (const Range& o : ranges_)   // the one its family has, when it can
                if (r.given == kNoReg && o.family == r.family && o.given != kNoReg && !(closed & bit(o.given))) r.given = o.given;
            const auto also = [&](RegSet more) {
                if (first_open(closed | more, r.makes_address) != kNoReg) closed |= more;
            };
            if (r.given == kNoReg) {
                std::vector<const Range*> family;
                for (const Range& o : ranges_)
                    if (&o != &r && o.family == r.family && o.chosen) family.push_back(&o);
                std::ranges::stable_sort(family, [](const Range* a, const Range* b) { return a->price > b->price; });
                for (const Range* o : family) also(closed_for(*o));
                for (const Range& o : ranges_) {   // what the others around it could do with
                    if (&o == &r || !overlap(o, r) || o.given != kNoReg) continue;
                    for (const Range& of : ranges_)
                        if (of.family == o.family && of.given != kNoReg && !(closed_for(o) & bit(of.given))) also(bit(of.given));
                    also(static_cast<RegSet>(kOpen & ~closed_for(o)));
                }
                r.given = first_open(closed, r.makes_address);
            }
            for (std::size_t b = r.first; b <= r.last; ++b) blocks_[b].needs |= bit(r.given);
        }
    }
    void put_back(Range& r) {
        for (std::size_t b = r.first; b <= r.last; ++b) blocks_[b].needs &= static_cast<RegSet>(~bit(r.given));
        r.given = kNoReg;
    }
    // What costs more in loads and stores than it saves goes back to memory. False: it does not come to rest.
    bool pays() {
        for (std::size_t family = 0; family < ranges_.size(); ++family)
            for (int credit = 8, rounds = 0;; ++rounds) {
                if (rounds > 100) return false;
                bool changed = false;
                std::int64_t costs = 0, saves = 0;
                for (Range& r : ranges_) {
                    if (r.family != family || r.given == kNoReg) continue;
                    std::int64_t cost = 0, back = 0;
                    const auto way = [&](std::size_t from, std::size_t to, const Range* other, bool stores) {
                        const std::int64_t times = often(from, to);
                        if (other && other->given == r.given) {
                            if (other != &r && (stores || r.is_written)) back += times * credit;
                        } else if (!stores || r.is_written) cost += times * (other && other->given != kNoReg ? 2 : 8);
                    };
                    for (std::size_t b = r.first; b <= r.last; ++b) {
                        if (wanted_[b][r.variable]) {
                            for (const std::size_t from : blocks_[b].before) way(from, b, range_at(r.variable, from), false);
                            if (b == 0) cost += 8;
                        }
                        for (const std::size_t to : blocks_[b].after)
                            if (wanted_[to][r.variable]) way(b, to, range_at(r.variable, to), true);
                    }
                    const std::int64_t saved = often(r.first) * r.uses;
                    costs += cost;
                    saves += saved * 4;
                    if ((saved == 0 && back == cost) || saved * 12 < (cost - back) * 4) {
                        put_back(r);
                        changed = true;
                    }
                }
                if (changed) continue;
                if (saves * 3 >= costs * 4 || credit <= -8) break;
                credit -= 4;
            }
        return true;
    }
    void move_to_bx() {
        for (const std::size_t i : order_) {
            const Range& r = ranges_[i];
            if (r.given != CX && r.given != SI && r.given != DI) continue;
            RegSet closed = 0;
            for (const Range& o : ranges_)
                if (o.family == r.family && o.given != kNoReg)
                    for (std::size_t b = o.first; b <= o.last; ++b) closed |= static_cast<RegSet>(blocks_[b].needs & ~bit(o.given));
            Reg to = kNoReg;
            if (!(closed & bit(BX)) && (closed & (bit(SI) | bit(DI))) != (bit(SI) | bit(DI))) to = BX;
            else if (r.makes_address) to = r.given == CX ? first_open(closed, true) : kNoReg;
            else if (!(closed & bit(DX))) to = DX;
            else if (!(closed & bit(CX))) to = CX;
            if (to == kNoReg || to == r.given) continue;
            const std::size_t family = r.family;
            for (Range& o : ranges_) {
                if (o.family != family || o.given == kNoReg) continue;
                put_back(o);
                o.given = to;
            }
            for (const Range& o : ranges_)
                if (o.family == family && o.given != kNoReg)
                    for (std::size_t b = o.first; b <= o.last; ++b) blocks_[b].needs |= bit(to);
        }
    }

    // One register for each local: a local with several, or with one for a part of its uses only, is not known yet.
    std::optional<std::vector<RegSet>> of_locals() const {
        std::vector<RegSet> homes(count_, 0);
        std::vector<bool> in_memory(count_, false);
        const auto look = [&](const auto& self, const Node& e, std::size_t b) -> void {
            for (const Node* k : {e.a, e.b, e.c})
                if (k) self(self, *k, b);
            for (const Node* k : e.arguments) self(self, *k, b);
            if (!e.a || e.a->op != Op::LocalAddress || (e.op != Op::Load && e.op != Op::Assign && e.op != Op::Update) || !is_candidate(e.a->local)) return;
            const auto l = static_cast<std::size_t>(e.a->local);
            const Range* r = range_at(variable(e.a->local), b);
            if (r && r->given != kNoReg) homes[l] |= bit(r->given);
            else in_memory[l] = true;
        };
        for (std::size_t b = 0; b < blocks_.size(); ++b)
            for (std::size_t s = blocks_[b].from; s < blocks_[b].to; ++s)
                if (f_.body[s].value && !is_loops_copy(f_.body[s])) look(look, *f_.body[s].value, b);
        for (std::size_t l = 0; l < count_; ++l)
            if (std::popcount(homes[l]) > 1 || (homes[l] && in_memory[l])) return {};
        return homes;
    }

    static constexpr std::int64_t kUsed = 0x8000;

    const Function& f_;
    const std::vector<bool>& may_;
    std::size_t count_, now_ = 0;
    std::optional<std::size_t> at_hand_;
    std::vector<Block> blocks_;
    std::vector<Loop> loops_;
    std::vector<std::vector<bool>> wanted_;   // of each block, the variables it wants from before
    std::vector<Range> ranges_;
    std::vector<std::size_t> order_;          // the ranges with a register, the dearest first
};

}  // namespace

std::optional<RangeRegisters> registers_by_ranges(const Function& function, const std::vector<bool>& may) { return Ranges(function, may).run(); }

}  // namespace cb::build::codegen16
