#include "build/codegen16/allocate.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <span>
#include <utility>

namespace cb::build::codegen16 {

Liveness::Liveness(const std::vector<Ins>& code, int labels, std::size_t registers) : words_((registers + 63) / 64), after_(code.size() * words_, 0) {
    std::vector<std::size_t> at(static_cast<std::size_t>(labels), code.size());
    for (std::size_t i = 0; i < code.size(); ++i)
        if (code[i].op == Mop::Label) at[static_cast<std::size_t>(code[i].label)] = i;
    std::vector<Effects> effects;
    effects.reserve(code.size());
    for (const Ins& ins : code) effects.push_back(effects_of(ins));
    std::vector<std::uint64_t> before(code.size() * words_, 0), now(words_);
    for (bool again = true; again;) {
        again = false;
        for (std::size_t i = code.size(); i-- > 0;) {
            std::fill(now.begin(), now.end(), 0);
            const auto from = [&](std::size_t next) {
                if (next < code.size())
                    for (std::size_t w = 0; w < words_; ++w) now[w] |= before[next * words_ + w];
            };
            const Ins& ins = code[i];
            if (ins.op != Mop::Jump && ins.op != Mop::Return && ins.op != Mop::JumpTable) from(i + 1);
            if (ins.op == Mop::Jump || ins.op == Mop::JumpIf) from(at[static_cast<std::size_t>(ins.label)]);
            for (const int t : ins.targets) from(at[static_cast<std::size_t>(t)]);
            std::copy(now.begin(), now.end(), after_.begin() + static_cast<std::ptrdiff_t>(i * words_));
            for (const Reg r : effects[i].writes) now[r / 64] &= ~(std::uint64_t{1} << (r % 64));
            for (const Reg r : effects[i].reads) now[r / 64] |= std::uint64_t{1} << (r % 64);
            const auto old = before.begin() + static_cast<std::ptrdiff_t>(i * words_);
            if (!std::equal(now.begin(), now.end(), old)) {
                std::copy(now.begin(), now.end(), old);
                again = true;
            }
        }
    }
}

namespace {

// Registers that may not be the same one.
class Conflicts {
public:
    explicit Conflicts(std::size_t n) : words_((n + 63) / 64), bits_(n * words_, 0) {}
    void add(Reg a, Reg b) {
        bits_[a * words_ + b / 64] |= std::uint64_t{1} << (b % 64);
        bits_[b * words_ + a / 64] |= std::uint64_t{1} << (a % 64);
    }
    template <class Each>
    void of(Reg r, Each&& each) const {
        for (std::size_t w = 0; w < words_; ++w)
            for (std::uint64_t set = bits_[r * words_ + w]; set != 0; set &= set - 1) each(static_cast<Reg>(w * 64 + static_cast<std::size_t>(std::countr_zero(set))));
    }

private:
    std::size_t words_;
    std::vector<std::uint64_t> bits_;
};

class Allocator {
public:
    Allocator(Lowered& f, const std::vector<int>& wanted, const Kept& kept) : f_(f), wanted_(wanted), kept_(kept), all_(kFirstVirtual + f.virtuals.size()), conflicts_(all_), given_(all_, kNoReg), length_(all_, 0) {
        for (Reg r = 0; r < kFirstVirtual; ++r) given_[r] = r;
    }

    Allocated run() {
        drop_unread_parameters();
        load_after_calls();
        const Liveness live(f_.code, f_.labels, all_);
        find_conflicts(live);
        std::vector<Reg> of_local;
        for (const int local : wanted_)
            for (std::size_t v = 0; v < f_.virtuals.size(); ++v)
                if (f_.virtuals[v].local == local) of_local.push_back(static_cast<Reg>(kFirstVirtual + v));
        const std::vector<Reg> few{DX, BX, CX, SI, DI}, many{DX, CX, BX, DI, SI}, last{CX, SI, DI, BX, DX}, before{SI, DI, CX, BX, DX};
        keep_beside_others(of_local);
        std::vector<Reg> over_calls;
        std::copy_if(of_local.begin(), of_local.end(), std::back_inserter(over_calls), [&](Reg r) { return only_si_di(r) || points_near_bytes(r); });
        std::stable_sort(over_calls.begin(), over_calls.end(), [&](Reg a, Reg b) { return kept_.place[variable(a)] < kept_.place[variable(b)]; });
        for (const Reg r : over_calls)
            if (!give_kept(r, over_calls)) return failed(r);
        for (const Reg r : of_local) {
            if (given_[r] != kNoReg) continue;
            if (kept_.crowd[variable(r)] == Crowd::Room && give(r, {CX, SI, DI})) continue;
            const Local::Shared shared = kept_.shared[variable(r)];
            if (shared == Local::Shared::Pointer && give(r, {DI, SI, BX})) continue;
            if (shared == Local::Shared::Value && give(r, {AX, BX, CX, DX, SI, DI})) continue;
            const Passed how = passed(r);
            // (how often a loop runs, copied to what counts it down and to nothing else: in BX)
            if (how == Passed::No && is_limit(r, of_local) && give(r, {BX, DX, CX, SI, DI})) continue;
            if (!give(r, how == Passed::Last ? last : how == Passed::Before ? before : wanted_.size() <= 3 ? few : many)) return failed(r);
        }
        const std::vector<Reg> temps{AX, CX, DX, BX, SI, DI};
        for (const bool with_wish : {true, false})   // those with a register of their own in mind first
            for (std::size_t v = 0; v < f_.virtuals.size(); ++v) {
                const Reg r = static_cast<Reg>(kFirstVirtual + v);
                if (given_[r] != kNoReg || (with_wish && std::popcount(f_.virtuals[v].allowed) != 1)) continue;
                if (!give(r, temps)) return failed(r);
            }
        rewrite();
        return {true, {}};
    }

private:
    // A parameter that is given another value before it is read is not loaded, and takes no register from the others.
    void drop_unread_parameters() {
        const Liveness live(f_.code, f_.labels, all_);
        std::size_t at = 0;
        std::erase_if(f_.code, [&](const Ins& ins) {
            const std::size_t here = at++;
            return ins.at_entry && ins.op == Mop::Mov && ins.a.is_register() && !live.after(here, ins.a.reg);
        });
    }

    // One that is first used further on is not held over the calls the function begins with.
    void load_after_calls() {
        std::vector<Ins>& code = f_.code;
        const auto ends = [](const Ins& ins) { return ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return; };
        const std::size_t end = static_cast<std::size_t>(std::find_if(code.begin(), code.end(), ends) - code.begin());
        std::size_t call = end;
        while (call > 0 && code[call - 1].op != Mop::Call && code[call - 1].op != Mop::CallThrough) --call;
        if (call == 0) return;
        if (call < end && code[call].op == Mop::Add && code[call].a.is_register() && code[call].a.reg == SP) ++call;
        for (std::size_t n = call; n-- > 0;) {
            const Ins& load = code[n];
            if (!load.at_entry || !load.a.is_register() || !is_virtual(load.a.reg)) continue;
            const Reg r = load.a.reg;
            const int local = f_.virtuals[r - kFirstVirtual].local;
            if (local < 0 || static_cast<std::size_t>(local) >= kept_.variable.size() || kept_.crowd[variable(r)] != Crowd::Room) continue;
            const bool used = std::any_of(code.begin() + static_cast<std::ptrdiff_t>(n) + 1, code.begin() + static_cast<std::ptrdiff_t>(end), [&](const Ins& ins) {
                const Effects e = effects_of(ins);
                return std::find(e.reads.begin(), e.reads.end(), r) != e.reads.end() || std::find(e.writes.begin(), e.writes.end(), r) != e.writes.end();
            });
            if (used) continue;
            std::rotate(code.begin() + static_cast<std::ptrdiff_t>(n), code.begin() + static_cast<std::ptrdiff_t>(n) + 1, code.begin() + static_cast<std::ptrdiff_t>(call));
        }
    }

    void find_conflicts(const Liveness& live) {
        for (std::size_t i = 0; i < f_.code.size(); ++i) {
            const Ins& ins = f_.code[i];
            const Effects e = effects_of(ins);
            const bool copies = ins.op == Mop::Mov && ins.a.is_register() && ins.b.is_register() && ins.a.part == ins.b.part;
            if (copies) partners_.emplace_back(ins.a.reg, ins.b.reg);
            for (const Reg w : e.writes) {
                for (std::size_t k = 0; k < live.words(); ++k)
                    for (std::uint64_t set = live.row(i)[k]; set != 0; set &= set - 1) {
                        const auto r = static_cast<Reg>(k * 64 + static_cast<std::size_t>(std::countr_zero(set)));
                        if (is_virtual(r)) ++length_[r];
                        if (r != w && !(copies && r == ins.b.reg)) conflicts_.add(w, r);
                    }
                for (const Reg other : e.writes)
                    if (other != w) conflicts_.add(w, other);
            }
        }
    }

    // Whether r is copied to another of the locals, at once or by way of one register, and no two of the others are needed at the same time.
    bool is_limit(Reg r, const std::vector<Reg>& of_local) const {
        const auto other = [&](Reg to) { return to != r && std::find(of_local.begin(), of_local.end(), to) != of_local.end(); };
        const bool copied = std::any_of(partners_.begin(), partners_.end(), [&](const auto& p) {
            return p.second == r && (other(p.first) || std::any_of(partners_.begin(), partners_.end(), [&](const auto& on) { return on.second == p.first && p.first != r && other(on.first); }));
        });
        if (!copied) return false;
        bool alone = true;
        for (const Reg one : of_local)
            conflicts_.of(one, [&](Reg with) { alone = alone && !(other(one) && other(with)); });
        return alone;
    }

    // Whether calls leave it nothing but SI and DI.
    // An address in a parameter that Microsoft C 8 does not leave to BX.
    bool points_near_bytes(Reg r) const {
        const Virtual& v = f_.virtuals[r - kFirstVirtual];
        if (static_cast<std::size_t>(v.local) >= kept_.variable.size() || !kept_.near_bytes[variable(r)]) return false;
        return !(v.allowed & ~(bit(BX) | bit(SI) | bit(DI))) && (v.allowed & (bit(SI) | bit(DI)));
    }
    // Of the values one variable holds one after the other, those that share a block with one that calls leave in SI or DI are there too.
    void keep_beside_others(const std::vector<Reg>& of_local) {
        std::vector<std::vector<std::size_t>> blocks(all_);
        std::size_t block = 0;
        for (const Ins& ins : f_.code) {
            if (ins.op == Mop::Label) ++block;
            const Effects e = effects_of(ins);
            for (const std::vector<Reg>* of : {&e.reads, &e.writes})
                for (const Reg r : *of)
                    if (is_virtual(r) && (blocks[r].empty() || blocks[r].back() != block)) blocks[r].push_back(block);
            if (ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return) ++block;
        }
        std::vector<Reg> held;
        std::copy_if(of_local.begin(), of_local.end(), std::back_inserter(held), [&](Reg r) { return only_si_di(r); });
        for (const Reg r : of_local) {
            Virtual& v = f_.virtuals[r - kFirstVirtual];
            const auto known = static_cast<std::size_t>(v.local) < kept_.variable.size();
            if (!known || kept_.is_parameter[variable(r)] || !(v.allowed & (bit(SI) | bit(DI)))) continue;
            const bool beside = std::ranges::any_of(held, [&](Reg other) {
                return other != r && variable(other) == variable(r) && std::ranges::any_of(blocks[r], [&](std::size_t b) { return std::ranges::binary_search(blocks[other], b); });
            });
            if (beside) v.allowed &= static_cast<RegSet>(bit(SI) | bit(DI));
        }
    }
    bool only_si_di(Reg r) const {
        const Virtual& v = f_.virtuals[r - kFirstVirtual];
        if (static_cast<std::size_t>(v.local) >= kept_.variable.size()) return false;
        RegSet free = v.allowed;
        conflicts_.of(r, [&](Reg other) {
            if (!is_virtual(other)) free &= static_cast<RegSet>(~bit(other));
        });
        return free && !(free & ~(bit(SI) | bit(DI)));
    }
    std::size_t variable(Reg r) const { return static_cast<std::size_t>(kept_.variable[static_cast<std::size_t>(f_.virtuals[r - kFirstVirtual].local)]); }
    // SI, or DI: not the one of another variable that is wanted in the same part of the code. The values of one variable share theirs.
    bool give_kept(Reg r, const std::vector<Reg>& over_calls) {
        std::vector<Reg> order{SI, DI};
        for (const Reg other : over_calls) {
            if (given_[other] == kNoReg || other == r) continue;
            if (variable(other) == variable(r)) std::stable_sort(order.begin(), order.end(), [&](Reg a, Reg b) { return (a == given_[other]) > (b == given_[other]); });
            else if (kept_.together[variable(other)][variable(r)]) std::erase(order, given_[other]);
        }
        return give(r, order);
    }

    // How a register is passed to the functions called: as the argument pushed last, or with others pushed after it.
    enum class Passed { No, Last, Before };
    Passed passed(Reg r) const {
        Passed how = Passed::No;
        for (std::size_t i = 0; i + 1 < f_.code.size(); ++i) {
            const Ins& ins = f_.code[i];
            if (ins.op != Mop::Push || !ins.a.is_register() || ins.a.reg != r) continue;
            const Mop next = f_.code[i + 1].op;
            if (next != Mop::Call && next != Mop::CallThrough) return Passed::Before;
            how = Passed::Last;
        }
        return how;
    }

    bool give(Reg r, const std::vector<Reg>& order) {
        const Virtual& v = f_.virtuals[r - kFirstVirtual];
        RegSet free = v.allowed;
        conflicts_.of(r, [&](Reg other) {
            if (given_[other] != kNoReg) free &= static_cast<RegSet>(~bit(given_[other]));
        });
        if (!free) return false;
        const auto take = [&](Reg wish) {
            if (wish == kNoReg) return false;
            const Reg g = given_[wish];
            if (g == kNoReg || g >= kFirstVirtual || !(free & bit(g))) return false;
            given_[r] = g;
            return true;
        };
        if (v.local < 0) {
            const auto of_local = [&](Reg from) { return is_virtual(from) && f_.virtuals[from - kFirstVirtual].local >= 0; };
            // (an address is worked out where the local is, when that is not needed again; other values leave it alone)
            if (!(v.allowed & ~(bit(BX) | bit(SI) | bit(DI))))
                for (const auto& [to, from] : partners_)
                    if (to == r && of_local(from) && take(from)) return true;
            if (take(v.like)) return true;
            for (const auto& [to, from] : partners_)
                if ((from == r && take(to)) || (to == r && !of_local(from) && take(from))) return true;
        }
        if (std::has_single_bit(v.allowed)) {   // (one register alone: a parameter that stays where it arrived)
            given_[r] = static_cast<Reg>(std::countr_zero(v.allowed));
            return true;
        }
        for (const Reg g : order)
            if (free & bit(g)) {
                given_[r] = g;
                return true;
            }
        return false;
    }

    Allocated failed(Reg r) const {
        Allocated out;

        const RegSet wanted = f_.virtuals[r - kFirstVirtual].allowed;
        const auto may_go = [&](Reg v) { return is_virtual(v) && f_.virtuals[v - kFirstVirtual].local < 0 && !f_.virtuals[v - kFirstVirtual].in_frame; };
        if (may_go(r)) out.for_frame.push_back(r);
        conflicts_.of(r, [&](Reg other) {
            if (may_go(other) && (given_[other] == kNoReg || (wanted & bit(given_[other])))) out.for_frame.push_back(other);
        });
        std::stable_sort(out.for_frame.begin(), out.for_frame.end(), [&](Reg a, Reg b) { return length_[a] > length_[b]; });
        return out;
    }

    void rewrite() {
        for (Ins& ins : f_.code)
            for (Operand* o : {&ins.a, &ins.b, &ins.c})
                for (Reg* r : {&o->reg, &o->base, &o->index, &o->segment})
                    if (is_virtual(*r)) *r = given_[*r];
        std::erase_if(f_.code, [](const Ins& ins) { return ins.op == Mop::Mov && ins.a.is_register() && ins.a == ins.b; });
    }

    Lowered& f_;
    const std::vector<int>& wanted_;
    const Kept& kept_;
    std::size_t all_;
    Conflicts conflicts_;
    std::vector<Reg> given_;
    std::vector<int> length_;   // how many instructions a register is needed across
    std::vector<std::pair<Reg, Reg>> partners_;
};

}  // namespace

Allocated allocate(Lowered& function, const std::vector<int>& wanted, const Kept& kept) { return Allocator(function, wanted, kept).run(); }

}  // namespace cb::build::codegen16
