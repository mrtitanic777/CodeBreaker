#include "build/codegen16/in_place.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>

#include "build/codegen16/allocate.hpp"

namespace cb::build::codegen16 {
namespace {

class Placer {
public:
    explicit Placer(Lowered& function) : f_(function) {}

    void run() {
        for (std::size_t i = 0; i < f_.code.size(); ++i)
            if (!copied(i)) joined(i);
    }

private:
    static constexpr RegSet kHeld = bit(SI) | bit(DI);

    static bool ends_block(const Ins& ins) {
        return ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return;
    }
    static bool is_commutative(Mop op) { return op == Mop::Add || op == Mop::And || op == Mop::Or || op == Mop::Xor; }
    static bool is_word(const Operand& o) { return o.is_register() && is_virtual(o.reg) && o.part == Operand::Part::Word; }
    static bool mentions(const Ins& ins, Reg r) {
        return std::ranges::any_of(std::array{&ins.a, &ins.b, &ins.c}, [&](const Operand* o) { return o->reg == r || o->base == r || o->index == r || o->segment == r; });
    }
    Virtual& of(Reg r) { return f_.virtuals[r - kFirstVirtual]; }

    // The block the instruction is in: its first and the one after its last.
    std::pair<std::size_t, std::size_t> block_of(std::size_t i) const {
        std::size_t from = i, to = i;
        while (from > 0 && !ends_block(f_.code[from - 1])) --from;
        while (to < f_.code.size() && !ends_block(f_.code[to])) ++to;
        return {from, to};
    }
    // Where a variable's register is met first, when it is held over a call, all in this block, and for the last time at `i`.
    std::optional<std::size_t> held_until(const Operand& o, std::size_t i) {
        if (!is_word(o) || of(o.reg).local < 0 || !(of(o.reg).allowed & kHeld)) return std::nullopt;
        const auto [from, to] = block_of(i);
        std::optional<std::size_t> first;
        for (std::size_t k = 0; k < f_.code.size(); ++k) {
            if (!mentions(f_.code[k], o.reg)) continue;
            if (k < from || k > i) return std::nullopt;
            if (!first) first = k;
        }
        const auto calls = [](const Ins& ins) { return ins.op == Mop::Call || ins.op == Mop::CallThrough; };
        const auto at = [&](std::size_t n) { return f_.code.begin() + static_cast<std::ptrdiff_t>(n); };
        return first && std::any_of(at(*first), at(i), calls) ? first : std::nullopt;
    }
    enum class Use { InPlace, GivenBack, Other };
    // What becomes of a value after `i`.
    Use use_of(const Operand& value, std::size_t i) {
        if (!is_word(value) || of(value.reg).local >= 0) return Use::Other;
        const auto [from, to] = block_of(i);
        bool given_back = false;
        for (std::size_t k = 0; k < f_.code.size(); ++k) {
            const Ins& ins = f_.code[k];
            if (!mentions(ins, value.reg)) continue;
            if (k < from || k > to) return Use::Other;
            if (k <= i) continue;
            for (const Operand* o : {&ins.a, &ins.b, &ins.c})
                if (o->reg == value.reg && o->part != Operand::Part::Word) return Use::Other;
            if (ins.op == Mop::Mov && ins.b == value && ins.a.is_register()) {
                if (ins.a.reg != AX) return Use::Other;
                given_back = true;
            }
        }
        if (given_back) return Use::GivenBack;
        return of(value.reg).allowed & kHeld ? Use::InPlace : Use::Other;
    }
    void rename(Reg from, Reg to, std::size_t after) {
        for (std::size_t k = after; k < f_.code.size(); ++k)
            for (Operand* o : {&f_.code[k].a, &f_.code[k].b, &f_.code[k].c})
                for (Reg* r : {&o->reg, &o->base, &o->index, &o->segment})
                    if (*r == from) *r = to;
        of(to).allowed &= static_cast<RegSet>(of(from).allowed & kHeld);
    }

    // `mov t,v; op t,x`: v itself is changed.
    bool copied(std::size_t i) {
        const Ins copy = f_.code[i];
        if (copy.op != Mop::Mov || copy.size != 2 || !is_word(copy.a) || i + 1 >= f_.code.size()) return false;
        const auto first = held_until(copy.b, i);
        if (!first || use_of(copy.a, i) != Use::InPlace) return false;
        Ins& next = f_.code[i + 1];
        const bool changes = is_arithmetic(next.op) || next.op == Mop::Neg || next.op == Mop::Not || next.op == Mop::Shl || next.op == Mop::Shr || next.op == Mop::Sar;
        if (!changes || next.op == Mop::Cmp || next.a != copy.a || next.size != 2) return false;
        if ((next.op == Mop::Add || next.op == Mop::Sub) && next.b.is_constant()) return false;   // (`lea ax,[si+5]`)
        // (of two variables that are both done with, the one that was met last)
        Reg to = copy.b.reg;
        if (const auto other = held_until(next.b, i + 1); other && is_commutative(next.op) && *other > *first) std::swap(to, next.b.reg);
        f_.code.erase(f_.code.begin() + static_cast<std::ptrdiff_t>(i));
        rename(copy.a.reg, to, i);
        return true;
    }

    // `mov t,x; op t,v`: the same, with the operands the other way round.
    void joined(std::size_t i) {
        const Ins last = f_.code[i];
        if ((!is_commutative(last.op) && last.op != Mop::Sub) || last.size != 2 || !is_word(last.a) || !held_until(last.b, i)) return;
        const Use use = use_of(last.a, i);
        if (use == Use::Other) return;
        // what was read from memory one after the other
        const auto simple = [&](const Ins& ins) { return ins.size == 2 && ins.a == last.a && ins.b.is_memory() && !mentions(ins, last.b.reg) && ins.b.base != last.a.reg && ins.b.index != last.a.reg; };
        std::size_t start = i;
        while (start > 0 && f_.code[start - 1].op == last.op && simple(f_.code[start - 1])) --start;
        const bool loaded = start > 0 && f_.code[start - 1].op == Mop::Mov && simple(f_.code[start - 1]);
        const auto at = [&](std::size_t n) { return f_.code.begin() + static_cast<std::ptrdiff_t>(n); };
        if (use == Use::GivenBack) {
            if (!loaded || start != i || last.op == Mop::Sub) return;
            std::swap(f_.code[i - 1].b, f_.code[i].b);
            return;
        }
        if (last.op == Mop::Sub) {   // x - v: v - x, turned over
            const Liveness live(f_.code, f_.labels, static_cast<Reg>(kFirstVirtual + f_.virtuals.size()));
            if (live.after(i, FLAGS) || !loaded || start != i) return;
            f_.code[i - 1].op = Mop::Sub;
            f_.code[i - 1].a = last.b;
            f_.code[i].op = Mop::Neg;
            f_.code[i].a = last.b;
            f_.code[i].b = {};
        } else if (loaded) {
            std::reverse(at(start - 1), at(i));
            for (std::size_t k = start - 1; k < i; ++k) {
                f_.code[k].op = last.op;
                f_.code[k].a = last.b;
            }
            f_.code.erase(at(i));
            --i;
        } else {
            std::swap(f_.code[i].a, f_.code[i].b);
        }
        rename(last.a.reg, last.b.reg, i + 1);
    }

    Lowered& f_;
};

}  // namespace

void work_in_place(Lowered& function) { Placer(function).run(); }

}  // namespace cb::build::codegen16
