#include "build/codegen16/shared_numbers.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "build/codegen16/allocate.hpp"

namespace cb::build::codegen16 {

namespace {

bool among(const std::vector<Reg>& some, Reg r) { return std::ranges::find(some, r) != some.end(); }
// Where another instruction may come to, or where registers are used that are not told of one by one.
bool ends_block(const Ins& ins) {
    return ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return || ins.op == Mop::Call ||
           ins.op == Mop::CallThrough || ins.op == Mop::Movs || ins.op == Mop::RepMovs || ins.op == Mop::Stos || ins.op == Mop::RepStos || ins.op == Mop::RepneScas ||
           ins.op == Mop::InPlace;
}
bool fits_a_byte(const Operand& n) { return n.is_constant() && n.value == static_cast<std::int8_t>(n.value); }

// The number in an instruction that could have a register instead; null for others.
Operand* number_of(Ins& ins) {
    if (ins.op == Mop::Push && ins.size >= 2 && ins.a.is_immediate()) return &ins.a;
    const bool takes = ins.op == Mop::Mov || (ins.op == Mop::Cmp && ins.size >= 2);
    return takes && ins.a.is_memory() && ins.b.is_immediate() ? &ins.b : nullptr;
}
// How many bytes shorter the instruction is with the register.
int saved_by(const Ins& ins, const Operand& number) { return ins.op != Mop::Mov && fits_a_byte(number) ? 1 : ins.size; }
// The bits a number has as a word.
Operand as_word(Operand n) {
    if (n.is_constant()) n.value = static_cast<std::int16_t>(n.value);
    return n;
}

// Whether the upper half of a 32-bit register is still needed after each instruction. (Liveness knows a register only as a whole: one whose lower half is
// written next holds nothing for it, and yet its upper half may be read.)
class UpperHalves {
public:
    UpperHalves(const std::vector<Ins>& code, int labels, Reg r) : after_(code.size(), false) {
        std::vector<bool> at_label(static_cast<std::size_t>(labels), false);
        const auto at = [&](int label) { return at_label[static_cast<std::size_t>(label)]; };
        for (bool again = true; again;) {
            again = false;
            bool needed = false;
            for (std::size_t i = code.size(); i-- > 0;) {
                const Ins& ins = code[i];
                if (ins.op == Mop::Jump) needed = at(ins.label);
                else if (ins.op == Mop::JumpIf) needed = needed || at(ins.label);
                else if (ins.op == Mop::JumpTable) needed = std::ranges::any_of(ins.targets, at);
                else if (ins.op == Mop::Return) needed = false;
                after_[i] = needed;
                if (ins.op == Mop::Label) {
                    if (needed && !at(ins.label)) at_label[static_cast<std::size_t>(ins.label)] = again = true;
                } else if (ins.size == 4) {
                    const Effects e = effects_of(ins);
                    if (among(e.reads, r)) needed = true;
                    else if (among(e.writes, r)) needed = false;
                }
            }
        }
    }
    bool after(std::size_t i) const { return after_[i]; }

private:
    std::vector<bool> after_;
};

struct Shared {
    Reg reg = kNoReg;
    int size = 2, saved = 0;   // (saved: with what it takes to load the register)
    std::vector<std::size_t> at;
};

class Sharer {
public:
    Sharer(Body& body, int processor) : code_(body.code), labels_(body.labels), processor_(processor) {}

    void run() {
        std::optional<Liveness> known;   // (worked out anew when the code has changed: a function may have hundreds of numbers)
        std::array<std::optional<UpperHalves>, 4> upper;
        for (std::size_t i = 0; i < code_.size(); ++i) {
            const Operand* const n = code_[i].size >= 2 ? number_of(code_[i]) : nullptr;
            if (!n) continue;
            const Operand number = *n;
            if (!known) known.emplace(code_, labels_, kFirstVirtual);
            const Liveness& live = *known;
            const bool flags_free = !live.after(i, FLAGS) || among(effects_of(code_[i]).writes, FLAGS);
            const bool clears = number.is_constant() && number.value == 0 && flags_free;
            Shared best;
            for (const Reg r : {AX, DX, CX, BX}) {
                if (live.after(i, r)) continue;
                for (const int size : {2, 4}) {
                    if (size < code_[i].size) continue;
                    if (size == 4 && (processor_ < 3 || !number.is_constant())) continue;
                    Shared s = from(i, r, size, number);
                    s.saved -= size == 4 ? (clears ? 3 : 6) : clears ? 2 : 3;
                    if (s.saved <= best.saved) continue;
                    if (size == 4) {
                        std::optional<UpperHalves>& half = upper[r];
                        if (!half) half.emplace(code_, labels_, r);
                        if (half->after(i)) continue;
                    }
                    best = std::move(s);
                }
            }
            if (best.saved <= 0) continue;
            for (const std::size_t k : best.at) *number_of(code_[k]) = in(best.reg, code_[k].size == 1 ? Operand::Part::Low : Operand::Part::Word);
            Ins load;
            load.op = clears ? Mop::Xor : Mop::Mov;
            load.size = best.size;
            load.a = in(best.reg);
            load.b = clears ? in(best.reg) : best.size == 2 ? as_word(number) : number;
            code_.insert(code_.begin() + static_cast<std::ptrdiff_t>(i), std::move(load));
            ++i;
            known.reset();
            upper = {};
        }
    }

private:
    // What could have the number from `r`, from the instruction at `first` on.
    Shared from(std::size_t first, Reg r, int size, const Operand& number) {
        Shared s{r, size, 0, {}};
        for (std::size_t k = first; k < code_.size() && !ends_block(code_[k]); ++k) {
            const Effects e = effects_of(code_[k]);
            if (among(e.reads, r) || among(e.writes, r)) break;
            const Operand* const n = number_of(code_[k]);
            if (!n || code_[k].size > size || !same(*n, number, code_[k].size)) continue;
            s.saved += saved_by(code_[k], *n);
            s.at.push_back(k);
        }
        return s;
    }
    static bool same(const Operand& x, const Operand& y, int size) {
        if (size == 1) return x.is_constant() && y.is_constant() && ((x.value ^ y.value) & 0xFF) == 0;
        return size == 2 ? as_word(x) == as_word(y) : x == y;
    }

    std::vector<Ins>& code_;
    int labels_, processor_;
};

}  // namespace

void share_numbers(Body& body, int processor) { Sharer(body, processor).run(); }

}  // namespace cb::build::codegen16
