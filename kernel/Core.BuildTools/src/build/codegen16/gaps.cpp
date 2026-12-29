#include "build/codegen16/gaps.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

#include "build/codegen16/allocate.hpp"

namespace cb::build::codegen16 {
namespace {

const Operand* memory_of(const Ins& ins) { return ins.a.is_memory() ? &ins.a : ins.b.is_memory() ? &ins.b : nullptr; }

bool sets_flags(const Ins& ins) { return ins.op != Mop::Mov && ins.op != Mop::Not; }

// The instructions that are moved at all.
bool is_plain(const Ins& ins) {
    if (ins.a.is_volatile || ins.b.is_volatile) return false;
    if (ins.a.is_register() && ins.a.reg == SP) return false;   // (what a call was given is taken off where the call is)
    if (ins.op == Mop::Mov && ins.a.is_register() && ins.a.reg == CX && ins.size == 1 && ins.b.is_constant()) return false;   // (how far a shift goes comes later)
    switch (ins.op) {
    case Mop::Mov: case Mop::Add: case Mop::Or: case Mop::And: case Mop::Sub: case Mop::Xor:
    case Mop::Inc: case Mop::Dec: case Mop::Neg: case Mop::Not: case Mop::Shl: case Mop::Shr: return true;
    default: return false;
    }
}

// Whether the register `written`, or its other half, is any part of what the operand is or is reached through.
bool uses(const Operand& o, const Operand& written) {
    if (!written.is_register()) return false;
    if (o.is_register()) return o.reg == written.reg;
    return o.is_memory() && (o.base == written.reg || o.index == written.reg || o.segment == written.reg || (written.reg == DS && o.segment == kNoReg) || (written.reg == SS && o.base == BP));
}

// Two instructions that stand together do the same in the other order.
bool may_change_places(const Ins& x, const Ins& y) {
    if (!is_plain(x) || !is_plain(y)) return false;
    if (x.a.is_register() && x.a.reg == DS) return false;
    if (uses(y.a, x.a) || uses(y.b, x.a) || uses(x.a, y.a) || uses(x.b, y.a)) return false;
    return !(memory_of(x) && memory_of(y)) || (x.a.is_register() && y.a.is_register());
}

// `user` reaches memory through the register that `giver` sets.
bool waits(const Ins& giver, const Ins& user) {
    switch (user.op) {
    case Mop::Mov: case Mop::Add: case Mop::Or: case Mop::And: case Mop::Sub: case Mop::Xor: case Mop::Inc: case Mop::Dec: break;
    default: return false;
    }
    if (!giver.a.is_register() || giver.op == Mop::Cmp || giver.op == Mop::Test || giver.op == Mop::Push) return false;
    const Operand* m = memory_of(user);
    if (!m) return false;
    // (two registers and no number beside them: it does not look for those)
    const bool pair = m->base != kNoReg && m->index != kNoReg && m->value == 0 && m->symbol == 0 && m->local < 0;
    return !pair && (m->base == giver.a.reg || m->index == giver.a.reg);
}

class Gaps {
public:
    Gaps(std::vector<Ins>& code, int labels) : code_(code), labels_(labels) {}

    void run() {
        constexpr int kRounds = 8;
        for (int round = 0; round < kRounds; ++round) {
            bool changed = false;
            for (std::size_t user = 1; user < code_.size(); ++user) changed = fill(user) || changed;
            if (!changed) return;
        }
    }

private:
    bool fill(std::size_t user) {
        const std::size_t giver = user - 1;
        if (!waits(code_[giver], code_[user])) return false;
        if (giver > 0 && may_change_places(code_[giver], code_[giver - 1]) && flags_allow(giver - 1)) {
            std::swap(code_[giver - 1], code_[giver]);
            return true;
        }
        if (user + 1 >= code_.size()) return false;
        const Ins& next = code_[user + 1];
        if (!may_change_places(code_[user], next) || uses(next.a, code_[giver].a) || uses(next.b, code_[giver].a) || !flags_allow(user)) return false;
        if (user + 2 < code_.size() && code_[user + 2].op == Mop::Cwd) {   // (a number of 4 bytes: they no longer stand together)
            const bool nothing = next.op == Mop::Xor && next.a == next.b, number = next.op == Mop::Mov && next.b.is_constant();
            if (next.a.reg == AX && !nothing && !number) return false;
            if (next.a.reg == AX && Liveness(code_, labels_, kFirstVirtual).after(user + 2, FLAGS)) return false;   // (`cwd` leaves the flags as they are)
            if (next.a.reg == AX) {
                const Operand dx{.kind = Operand::Kind::Register, .reg = DX};
                Ins& high = code_[user + 2];
                const bool negative = number && next.b.value < 0;
                high = {};
                high.op = negative ? Mop::Mov : Mop::Xor;
                high.size = 2;
                high.a = dx;
                high.b = negative ? Operand{.kind = Operand::Kind::Immediate, .value = -1} : dx;
            }
        }
        std::swap(code_[user], code_[user + 1]);
        return true;
    }

    // The flags after the two instructions from `first` on are not wanted, or only one of the two sets them.
    bool flags_allow(std::size_t first) const {
        if (!sets_flags(code_[first]) || !sets_flags(code_[first + 1])) return true;
        return !Liveness(code_, labels_, kFirstVirtual).after(first + 1, FLAGS);
    }

    std::vector<Ins>& code_;
    int labels_;
};

// AX is made 0 just before that is needed.
void clear_late(std::vector<Ins>& code) {
    const auto at = [&](std::size_t n) { return code.begin() + static_cast<std::ptrdiff_t>(n); };
    const auto touches_ax = [](const Ins& ins) {
        const Effects e = effects_of(ins);
        return std::ranges::find(e.reads, AX) != e.reads.end() || std::ranges::find(e.writes, AX) != e.writes.end();
    };
    const auto is_pair = [](const Operand& m) { return m.base != kNoReg && m.index != kNoReg && m.value == 0 && m.symbol == 0 && m.local < 0; };
    const auto is_zero = [](const Ins& ins) { return ins.op == Mop::Xor && ins.size == 2 && ins.a.is_register() && ins.a == ins.b; };
    for (std::size_t i = 0; i + 2 < code.size(); ++i) {
        if (!is_zero(code[i]) || code[i].a.reg != AX) continue;
        std::size_t use = i + 1;
        while (use < code.size() && (code[use].op == Mop::Mov || code[use].op == Mop::Les) && !touches_ax(code[use])) ++use;
        if (use == code.size() || code[use].op != Mop::Mov || !touches_ax(code[use])) continue;
        if (const Operand* m = memory_of(code[use]); m && m->segment == ES && !is_pair(*m))
            while (use > i + 1 && code[use - 1].a.is_register() && (code[use - 1].op == Mop::Les || code[use - 1].a.reg == ES || code[use - 1].a.reg == m->base)) --use;
        std::rotate(at(i), at(i + 1), at(use));
    }
}

}  // namespace

void fill_gaps(std::vector<Ins>& code, int labels) {
    clear_late(code);
    Gaps(code, labels).run();
}

}  // namespace cb::build::codegen16
