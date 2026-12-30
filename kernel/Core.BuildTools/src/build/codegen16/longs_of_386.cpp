#include "build/codegen16/longs_of_386.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>

#include "build/codegen16/allocate.hpp"
#include "build/codegen16/long_routines.hpp"
#include "build/codegen16/long_shifts.hpp"
#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {
namespace {

// --- two words as one operand ---

bool has(const Registers& registers, Reg r) { return std::ranges::find(registers, r) != registers.end(); }
bool is_word(const Operand& o, Reg r) { return o.is_register() && o.reg == r && o.part == Operand::Part::Word; }
bool is_wide(Reg r) { return r == AX || r == CX || r == DX; }   // (BX, SI and DI are never used with 32 bits)

// Whether `high` is the word that follows `low` in memory.
bool follows(const Operand& high, const Operand& low) {
    if (!low.is_memory()) return false;
    Operand next = low;
    next.value += 2;
    return next == high;
}

std::int32_t both_halves(std::int32_t low, std::int32_t high) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(low & 0xFFFF) | static_cast<std::uint32_t>(high) << 16); }

// The operand of 4 bytes that has these halves: two numbers, or two neighbouring words of memory.
std::optional<Operand> joined(const Operand& low, const Operand& high) {
    if (low.is_constant() && high.is_constant()) return immediate(both_halves(low.value, high.value));
    if (follows(high, low)) return low;
    return std::nullopt;
}

Ins make(Mop op, const Operand& a = {}, const Operand& b = {}, int size = 4) {
    Ins ins;
    ins.op = op;
    ins.size = size;
    ins.a = a;
    ins.b = b;
    return ins;
}

// The operation of the high halves that goes with this one of the low ones.
std::optional<Mop> of_high_half(Mop low) {
    switch (low) {
    case Mop::Add: return Mop::Adc;
    case Mop::Sub: return Mop::Sbb;
    case Mop::And: case Mop::Or: case Mop::Xor: case Mop::Mov: return low;
    default: return std::nullopt;
    }
}

// (1 is added and subtracted by a shorter one)
Ins worked(Mop op, const Operand& a, const Operand& b) {
    if ((op == Mop::Add || op == Mop::Sub) && b.is_constant() && (b.value == 1 || b.value == -1)) return make((op == Mop::Add) == (b.value == 1) ? Mop::Inc : Mop::Dec, a);
    return make(op, a, b);
}

std::optional<LongOperator> routine_of(const Ins& ins) {
    if (ins.op != Mop::Call || ins.symbol < kFirstLongRoutine) return std::nullopt;
    const unsigned at = (ins.symbol - kFirstLongRoutine) % (kLongForms * kLongOperators);
    if (at >= kLongOperators) return std::nullopt;   // (those that take an address)
    return static_cast<LongOperator>(at);
}
std::optional<Mop> shift_of(LongOperator op) {
    switch (op) {
    case LongOperator::Shl: return Mop::Shl;
    case LongOperator::Shr: return Mop::Sar;
    case LongOperator::UnsignedShr: return Mop::Shr;
    default: return std::nullopt;
    }
}

// --- the pass ---

// Two instructions or more on words, and what does the same with 32 bits.
struct Move {
    enum class Kind : std::uint8_t { Loads, Works, Shifts, Stores, Compares, Other };
    Kind kind = Kind::Other;
    std::size_t count = 0;        // the instructions on words
    std::vector<Ins> wide{};
    std::vector<Ins> high{};      // what gives the high half by itself, when the low half does not matter to it
    bool carries = false;         // the high half needs the low one's carry
    int weight = 1;               // of how many steps it is worth
    std::optional<Operand> at{};  // the memory that has the same value now
};

class Joiner {
public:
    Joiner(Body& body, bool favour_size) : code_(body.code), live_(body.code, body.labels, kFirstVirtual), labels_(static_cast<std::size_t>(body.labels), 0), jumps_(static_cast<std::size_t>(body.labels), 0), favour_size_(favour_size) {
        for (std::size_t i = 0; i < code_.size(); ++i) {
            if (code_[i].op == Mop::Label) labels_[static_cast<std::size_t>(code_[i].label)] = i;
            else if (code_[i].label >= 0) ++jumps_[static_cast<std::size_t>(code_[i].label)];
            for (const int to : code_[i].targets) ++jumps_[static_cast<std::size_t>(to)];
        }
    }

    std::vector<Ins> run() {
        for (std::size_t i = 0; i < code_.size();) {
            if (const std::size_t n = pair_at(i); n != 0) i += n;
            else if (const auto step = alone(i)) {
                append(step->wide);
                i += step->count;
            } else out_.push_back(code_[i++]);
        }
        return std::move(out_);
    }

private:
    struct Item {
        std::vector<Ins> words;    // as it is when nothing comes of the pair
        std::optional<Move> step;  // (none: it only stands between)
    };

    const Ins* at(std::size_t i) const { return i < code_.size() ? &code_[i] : nullptr; }
    void append(const std::vector<Ins>& more) { out_.insert(out_.end(), more.begin(), more.end()); }
    bool lives(std::size_t last, Reg r) const { return live_.after(last, r); }
    bool lives_at_label(int label, Reg r) const { return live_.after(labels_[static_cast<std::size_t>(label)], r); }
    // Whether a register is wanted after these instructions, wherever their jumps lead.
    bool wanted_after(std::size_t first, std::size_t count, Reg r) const {
        for (std::size_t i = first; i < first + count; ++i)
            if (code_[i].op == Mop::JumpIf && lives_at_label(code_[i].label, r)) return true;
        return lives(first + count - 1, r);
    }

    // --- what needs no pair of registers ---

    std::optional<Move> alone(std::size_t i) const {
        const Ins *x = at(i), *y = at(i + 1);
        if (!y) return std::nullopt;
        if (auto compared = compare(i, kNoReg, kNoReg)) {
            if (wanted_after(i, compared->count, FLAGS)) return std::nullopt;   // (what a jump leads to may ask for the words' own flags)
            return compared;
        }
        if (x->op == Mop::Mov && x->size == 2 && x->a.is_register() && kBytes & bit(x->a.reg) && x->b.is_memory() && y->op == Mop::Or && y->a == x->a && follows(x->b, y->b)) {
            const Ins* jump = at(i + 2);   // (both halves in one register, only to see whether they are 0)
            if (jump && jump->op == Mop::JumpIf && (jump->condition == Condition::Equal || jump->condition == Condition::NotEqual) && !wanted_after(i, 3, x->a.reg) && !wanted_after(i, 3, FLAGS))
                return Move{.kind = Move::Kind::Compares, .count = 3, .wide = {make(Mop::Cmp, y->b, immediate(0)), *jump}};
        }
        if (x->size != 2 || y->size != 2) return std::nullopt;
        if (x->op == Mop::Push && y->op == Mop::Push) {
            const auto both = joined(y->a, x->a);
            if (!both) return std::nullopt;
            const auto needs_word = [](const Operand& o) { return static_cast<std::int16_t>(o.value) < -128 || static_cast<std::int16_t>(o.value) > 127; };
            if (both->is_immediate() && favour_size_ && !(needs_word(x->a) && needs_word(y->a))) return std::nullopt;
            return Move{.count = 2, .wide = {make(Mop::Push, *both)}};
        }
        if (x->op == Mop::Movs && y->op == Mop::Movs) return Move{.count = 2, .wide = {make(Mop::Movs)}};
        if (!favour_size_ && x->op == Mop::Mov && is_word(x->a, CX) && x->b.is_constant() && y->op == Mop::RepMovs) {
            Move step{.count = 2, .wide = {make(Mop::Mov, in(CX), immediate((x->b.value & 0xFFFF) / 2)), make(Mop::RepMovs)}};
            if (x->b.value & 1) step.wide.push_back(make(Mop::Movs, {}, {}, 2));
            return step;
        }
        const auto high = of_high_half(x->op);
        if (high && y->op == *high && follows(y->a, x->a) && x->b.is_constant() && y->b.is_constant() && !lives(i + 1, FLAGS))
            return Move{.count = 2, .wide = {worked(x->op, x->a, *joined(x->b, y->b))}};
        return std::nullopt;
    }

    // --- a pair of registers ---

    // The code from here on that has a value of 4 bytes in two registers, joined or not: how many instructions of it are done. 0: no such value.
    std::size_t pair_at(std::size_t i) {
        if (const std::size_t n = nothing_at(i); n != 0) return n;
        Reg low = kNoReg, high = kNoReg;
        auto start = load(i, low, high);
        if (!start) return 0;
        items_.clear();
        beside_.clear();
        const std::size_t first = i;
        const auto take = [&](Move step) {
            const auto from = code_.begin() + static_cast<std::ptrdiff_t>(i);
            i += step.count;
            items_.push_back({{from, from + static_cast<std::ptrdiff_t>(step.count)}, std::move(step)});
        };
        take(std::move(*start));
        written_ = 0;
        while (i < code_.size()) {
            auto next = step(i, low, high);
            if (next) {
                const bool wanted = next->kind == Move::Kind::Shifts ? lives(i + next->count - 1, high) : wanted_after(i, next->count, high);
                if (wanted_after(i, next->count, FLAGS)) break;
                const Move::Kind kind = next->kind;
                if (kind == Move::Kind::Compares && wanted) {
                    write_wide(high);
                    append(next->wide);
                    return i + next->count - first;
                }
                // (a word made longer is not joined only to be pushed, nor when it is stored and wanted again)
                const bool only_longer = items_.size() == 1 && items_.front().step && items_.front().step->wide.front().op == Mop::Movsx;
                if (kind == Move::Kind::Shifts && !wanted) return leave(first);   // (shifted for its low half: Microsoft C joins nothing of it)
                if (only_longer && ((kind == Move::Kind::Other && favour_size_) || (kind == Move::Kind::Stores && wanted))) break;
                take(std::move(*next));
                if (!wanted) {
                    write_wide(kNoReg);
                    return i - first;
                }
                if (kind != Move::Kind::Stores) continue;
                if (std::ranges::any_of(items_, [](const Item& item) { return item.step && item.step->carries; })) continue;
                write_both();
                written_ = i;
                continue;
            }
            // the next routine that multiplies or divides puts its own value in the same registers: the pair goes on
            if (code_[i].op == Mop::Call && !code_[i].divides_late && written_ == 0 && low == AX && high == DX && !lives(i - 1, high)) {
                Reg l = AX, h = DX;
                if (auto again = load(i, l, h); again && l == AX && h == DX) {
                    take(std::move(*again));
                    continue;
                }
            }
            if (stands_between(code_[i], low, high) || changes_memory(i, low, high)) {
                if (auto other = alone(i); other && other->kind != Move::Kind::Compares) {
                    i += other->count;
                    items_.push_back({std::move(other->wide), std::nullopt});
                } else items_.push_back({{code_[i++]}, std::nullopt});
                continue;
            }
            break;
        }
        int weight = 0;
        for (const Item& item : items_)
            if (item.step) weight += item.step->weight;
        if (weight < 2) return leave(first);
        write_wide(high);
        return i - first;
    }
    // Words again. Only what the pair begins with is done then, or what was written with 32 bits since: another pair may begin inside.
    std::size_t leave(std::size_t first) {
        if (!items_.empty() && written_ == 0) {
            append(items_.front().words);
            return items_.front().words.size();
        }
        items_.clear();
        return written_ - first;
    }

    // Everything so far with 32 bits. `high`: the register that is given the high half again, after the last step.
    void write_wide(Reg high) {
        // (with no step since it was written, nothing here gives the high half again: it stays as it was kept beside it)
        if (high != kNoReg && std::ranges::none_of(items_, [](const Item& item) { return item.step.has_value(); })) beside_.clear();
        // (the high half that was kept beside it is not wanted)
        for (; !beside_.empty(); beside_.pop_back()) out_.erase(out_.begin() + static_cast<std::ptrdiff_t>(beside_.back()));
        std::size_t last = items_.size();
        for (std::size_t k = 0; k < items_.size(); ++k)
            if (items_[k].step) last = k;
        for (std::size_t k = 0; k < items_.size(); ++k) {
            const auto& step = items_[k].step;
            append(step ? step->wide : items_[k].words);
            if (k != last || high == kNoReg) continue;
            if (step->at) {
                Operand upper = *step->at;
                upper.value += 2;
                out_.push_back(make(Mop::Mov, in(high), upper, 2));
            } else {
                out_.push_back(make(Mop::Mov, in(high), in(wide_)));
                out_.push_back(make(Mop::Shr, in(high), immediate(16)));
            }
        }
        items_.clear();
    }
    // The low register has all 32 bits, and the high one its word.
    void write_both() {
        for (const Item& item : items_) {
            append(item.step ? item.step->wide : item.words);
            if (!item.step) continue;
            for (const Ins& ins : item.step->high) {
                beside_.push_back(out_.size());
                out_.push_back(ins);
            }
        }
        items_.clear();
    }

    // The two instructions that give a pair its value.
    std::optional<Move> load(std::size_t i, Reg& low, Reg& high) {
        const Ins *x = at(i), *y = at(i + 1);
        const auto opened = [&](Reg l, Reg h, Move step) {
            low = wide_ = l;
            high = h;
            step.kind = Move::Kind::Loads;
            step.weight = step.weight == 1 ? 0 : step.weight - 1;
            return step;
        };
        if (const auto routine = routine_of(*x); routine && !shift_of(*routine)) {
            Ins wide = *x;
            wide.size = 4;
            return opened(AX, DX, {.count = 1, .wide = {wide}, .carries = true, .weight = favour_size_ ? 2 : 3});
        }
        if (y && x->op == Mop::Xor && x->size == 2 && is_word(x->a, AX) && x->a == x->b && y->op == Mop::Mov && y->size == 2 && is_word(y->a, DX) && y->b.is_constant() && !lives(i + 1, FLAGS))
            return opened(AX, DX, {.count = 2, .wide = {make(Mop::Mov, in(AX), immediate(both_halves(0, y->b.value)))}, .high = {*y}});
        if (!y || x->op != Mop::Mov || x->size != 2 || !x->a.is_register() || !is_wide(x->a.reg)) return std::nullopt;
        if (y->op == Mop::Cwd && x->a.reg == AX && !lives(i + 1, FLAGS)) {
            if (x->b.is_constant()) {
                const std::int32_t value = static_cast<std::int16_t>(x->b.value);
                return opened(AX, DX, {.count = 2, .wide = {make(Mop::Mov, in(AX), immediate(value))}, .high = {make(Mop::Mov, in(DX), immediate(value >> 16 & 0xFFFF), 2)}, .carries = true});
            }
            if (x->b.is_memory()) return opened(AX, DX, {.count = 2, .wide = {make(Mop::Movsx, in(AX), x->b)}, .carries = true});
            return std::nullopt;
        }
        if (y->op != Mop::Mov || y->size != 2 || !y->a.is_register() || !is_wide(y->a.reg) || y->a.reg == x->a.reg) return std::nullopt;
        for (const auto& [l, h] : {std::pair{x, y}, std::pair{y, x}}) {
            const auto both = joined(l->b, h->b);
            if (!both) continue;
            return opened(l->a.reg, h->a.reg, {.count = 2, .wide = {make(Mop::Mov, in(l->a.reg), *both)}, .high = {*h}, .at = both->is_memory() ? both : std::nullopt});
        }
        return std::nullopt;
    }

    // What is done with the pair here.
    std::optional<Move> step(std::size_t i, Reg low, Reg high) const {
        const Ins *x = at(i), *y = at(i + 1);
        if (const auto routine = routine_of(*x)) {   // (the count is in CL)
            const auto op = shift_of(*routine);
            if (!op || low != AX || high != DX) return std::nullopt;
            return Move{.kind = Move::Kind::Shifts, .count = 1, .wide = {make(*op, in(AX), in(CX, Operand::Part::Low))}, .carries = true, .weight = favour_size_ ? 1 : 2};
        }
        if (!y) return std::nullopt;
        if (low == AX && high == DX && !favour_size_)
            if (auto shifted = shift(i)) return shifted;
        if (x->op == Mop::Mov && x->a.is_register() && x->a.reg == CX && x->b.is_constant() && low == AX && high == DX)
            if (const auto routine = routine_of(*y))
                if (const auto op = shift_of(*routine))
                    return Move{.kind = Move::Kind::Shifts, .count = 2, .wide = {make(*op, in(AX), immediate(x->b.value & 0xFF))}, .carries = true, .weight = favour_size_ ? 1 : 2};
        if (auto compared = compare(i, low, high)) return compared;
        if (x->op == Mop::Or && x->size == 2 && is_word(x->a, high) && is_word(x->b, low) && y->op == Mop::JumpIf && (y->condition == Condition::Equal || y->condition == Condition::NotEqual)) {
            if (wanted_after(i, 2, high)) return std::nullopt;
            return Move{.kind = Move::Kind::Compares, .count = 2, .wide = {make(Mop::Or, in(low), in(low)), *y}};
        }
        if (x->size != 2 || y->size != 2) return std::nullopt;
        if (x->op == Mop::Push && y->op == Mop::Push && is_word(x->a, high) && is_word(y->a, low)) return Move{.count = 2, .wide = {make(Mop::Push, in(low))}};
        if ((x->op == Mop::Sar || x->op == Mop::Shr) && y->op == Mop::Rcr && is_word(x->a, high) && is_word(y->a, low) && x->b.is_constant() && x->b.value == 1 && y->b.is_constant() && y->b.value == 1)
            return Move{.kind = Move::Kind::Shifts, .count = 2, .wide = {make(x->op, in(low), immediate(1))}, .carries = true};
        if (x->op == Mop::Mov && y->op == Mop::Mov && is_word(x->b, high) && is_word(y->b, low) && follows(x->a, y->a)) std::swap(x, y);   // (stored from the high half down)
        const auto upper = of_high_half(x->op);
        if (!upper || y->op != *upper) return std::nullopt;
        const bool carries = x->op == Mop::Add || x->op == Mop::Sub;
        if (is_word(x->a, low) && is_word(y->a, high) && x->op != Mop::Mov) {
            if (is_word(x->b, low) && is_word(y->b, high) && x->op == Mop::Add) return Move{.kind = Move::Kind::Works, .count = 2, .wide = {make(Mop::Add, in(low), in(low))}, .carries = true};
            const auto both = joined(x->b, y->b);
            if (!both) return std::nullopt;
            return Move{.kind = Move::Kind::Works, .count = 2, .wide = {worked(x->op, in(low), *both)}, .high = {*y}, .carries = carries};
        }
        if (is_word(x->b, low) && is_word(y->b, high) && follows(y->a, x->a)) {
            const bool stores = x->op == Mop::Mov;
            return Move{.kind = Move::Kind::Stores, .count = 2, .wide = {make(x->op, x->a, in(low))}, .carries = carries, .at = stores ? std::optional(x->a) : std::nullopt};
        }
        return std::nullopt;
    }

    // Whether this may stand between two steps: Microsoft C passes over what gives other registers a value, and what works on the low half alone.
    static bool stands_between(const Ins& ins, Reg low, Reg high) {
        const Effects e = effects_of(ins);
        if (has(e.reads, high) || has(e.writes, high)) return false;
        const bool changes_low = has(e.writes, low);
        switch (ins.op) {
        case Mop::Mov: case Mop::Lea: case Mop::Les: return !changes_low;
        case Mop::Push: case Mop::Not: case Mop::Neg: case Mop::Inc: case Mop::Dec: return true;
        case Mop::Add: case Mop::Sub: case Mop::And: case Mop::Or: case Mop::Xor: return ins.size == 1 || (is_word(ins.a, low) && ins.b.is_immediate());
        default: return false;
        }
    }

    // A long in memory changed by a number: the two instructions touch neither register.
    bool changes_memory(std::size_t i, Reg low, Reg high) const {
        if (!code_[i].a.is_memory()) return false;
        const auto one = alone(i);
        if (!one || one->kind != Move::Kind::Other) return false;
        const Effects e = effects_of(one->wide.front());
        return !has(e.reads, low) && !has(e.reads, high);
    }

    // The instructions that shift DX:AX, as they are written out for speed.
    std::optional<Move> shift(std::size_t i) const {
        const auto stands = [&](const std::vector<Ins>& shifted) {
            if (i + shifted.size() > code_.size()) return false;
            return std::equal(shifted.begin(), shifted.end(), code_.begin() + static_cast<std::ptrdiff_t>(i), same_instruction);
        };
        struct Way {
            Mop op;
            bool left, with_sign;
        };
        for (const Way& way : {Way{Mop::Shl, true, true}, Way{Mop::Sar, false, true}, Way{Mop::Shr, false, false}}) {
            for (int n = 15; n >= 2; --n)
                if (const auto shifted = shifted_by(n, way.left, way.with_sign); stands(shifted))
                    return Move{.kind = Move::Kind::Shifts, .count = shifted.size(), .wide = {make(way.op, in(AX), immediate(n))}, .carries = true, .weight = n >= 3 ? 2 : 1};
            const Ins *none = at(i + 1), *start = at(i + 2);
            if (!start || none->op != Mop::JumpIf || start->op != Mop::Label || jumps_[static_cast<std::size_t>(none->label)] != 1 || jumps_[static_cast<std::size_t>(start->label)] != 1) continue;
            const auto shifted = shifted_by_cl(way.left, way.with_sign, start->label, none->label);
            if (stands(shifted) && !lives(i + shifted.size() - 1, CX))
                return Move{.kind = Move::Kind::Shifts, .count = shifted.size(), .wide = {make(way.op, in(AX), in(CX, Operand::Part::Low))}, .carries = true, .weight = 2};
        }
        return std::nullopt;
    }

    // --- 0 in one register, for both halves ---

    std::size_t nothing_at(std::size_t i) {
        const Ins& x = code_[i];
        if (x.size != 2 || !x.a.is_register() || !is_wide(x.a.reg) || !is_word(x.a, x.a.reg) || lives(i, FLAGS)) return 0;
        const bool nothing = (x.op == Mop::Sub || x.op == Mop::Xor) && x.a == x.b;
        if (!nothing && (x.op != Mop::Mov || !x.b.is_constant())) return 0;
        const Reg r = x.a.reg;
        const Operand number = nothing ? immediate(0) : *joined(x.b, x.b);
        const auto stored = [&](std::size_t k) -> std::optional<Operand> {
            const Ins *p = at(k), *q = at(k + 1);
            if (!q || p->op != Mop::Mov || q->op != Mop::Mov || p->size != 2 || q->size != 2 || !is_word(p->b, r) || !is_word(q->b, r)) return std::nullopt;
            if (follows(p->a, q->a)) return q->a;   // (from the high half down only)
            return std::nullopt;
        };
        if (const auto to = stored(i + 1); to && !lives(i + 2, r)) {
            out_.push_back(make(Mop::Mov, *to, number));
            return 3;
        }
        std::vector<Ins> all{nothing ? make(x.op, in(r), in(r)) : make(Mop::Mov, in(r), number)};
        std::size_t k = i + 1, done = 0, kept = 0;
        int stores = 0;
        bool is_read = false;   // by something else
        while (k < code_.size()) {
            if (const auto to = stored(k)) {
                all.push_back(make(Mop::Mov, *to, in(r)));
                k += 2;
                done = k - i;
                kept = all.size();
                ++stores;
                continue;
            }
            if (nothing && stores > 0 && same_instruction(code_[k], x) && !lives(k, FLAGS)) {   // (it is 0 already)
                ++k;
                continue;
            }
            const Effects e = effects_of(code_[k]);
            const Mop op = code_[k].op;
            if ((op != Mop::Mov && op != Mop::Les && op != Mop::Lea && op != Mop::Push) || has(e.writes, r)) break;
            if (op == Mop::Mov && code_[k].a.is_register()) break;
            is_read = is_read || (stores == 0 && has(e.reads, r));
            all.push_back(code_[k++]);
        }
        if (done == 0) return 0;
        all.resize(kept);
        if (stores == 1 && !is_read && !lives(i + done - 1, r)) {   // (the number itself is shorter than a register for one use)
            all.back().b = number;
            all.erase(all.begin());
        }
        append(all);
        return done;
    }

    // --- comparisons ---

    // One of the two comparisons of words: of which values, and how its outcome is asked.
    struct Halves {
        Operand a, b;
    };
    static std::optional<Halves> compared(const Ins& ins) {
        if (ins.size != 2 || !ins.of_halves) return std::nullopt;   // (two words that have nothing to do with each other are compared by themselves)
        if (ins.op == Mop::Cmp) return Halves{ins.a, ins.b};
        if ((ins.op == Mop::Or || ins.op == Mop::Test) && ins.a.is_register() && ins.a == ins.b) return Halves{ins.a, immediate(0)};
        return std::nullopt;
    }
    // Whether the jump is taken when the first value is below (-1), the same as (0) or above (1) the second one. `with_sign` is what the jump says of it, if anything.
    static std::optional<bool> taken(Condition c, int order, std::optional<bool>& with_sign) {
        const auto sign = [&](bool s) {
            if (with_sign && *with_sign != s) return false;
            with_sign = s;
            return true;
        };
        switch (c) {
        case Condition::Equal: return order == 0;
        case Condition::NotEqual: return order != 0;
        case Condition::Below: return sign(false) ? std::optional(order < 0) : std::nullopt;
        case Condition::AboveEqual: return sign(false) ? std::optional(order >= 0) : std::nullopt;
        case Condition::BelowEqual: return sign(false) ? std::optional(order <= 0) : std::nullopt;
        case Condition::Above: return sign(false) ? std::optional(order > 0) : std::nullopt;
        case Condition::Less: return sign(true) ? std::optional(order < 0) : std::nullopt;
        case Condition::GreaterEqual: return sign(true) ? std::optional(order >= 0) : std::nullopt;
        case Condition::LessEqual: return sign(true) ? std::optional(order <= 0) : std::nullopt;
        case Condition::Greater: return sign(true) ? std::optional(order > 0) : std::nullopt;
        default: return std::nullopt;
        }
    }
    // The two comparisons of a long's halves with their jumps, as one: when every outcome leads where one jump of the whole would. `low` and `high` hold
    // one of the values, or are none and it is one of memory with a number.
    std::optional<Move> compare(std::size_t i, Reg low, Reg high) const {
        struct Word {
            Halves values;
            std::vector<const Ins*> jumps;
        };
        std::array<Word, 2> words;
        std::size_t k = i;
        for (Word& w : words) {
            const Ins* ins = at(k);
            const auto values = ins ? compared(*ins) : std::nullopt;
            if (!values) return std::nullopt;
            w.values = *values;
            for (++k; k < code_.size() && code_[k].op == Mop::JumpIf; ++k) w.jumps.push_back(&code_[k]);
            if (w.jumps.empty()) return std::nullopt;
        }
        const std::size_t end = k;
        // which of them is of the high halves
        std::optional<Operand> a, b;
        bool high_first = false;
        for (const bool turned : {false, true}) {
            const Halves &l = words[turned ? 1 : 0].values, &h = words[turned ? 0 : 1].values;
            const auto whole = [&](const Operand& x, const Operand& y) -> std::optional<Operand> {
                if (low != kNoReg && is_word(x, low) && is_word(y, high)) return in(low);
                return joined(x, y);
            };
            a = whole(l.a, h.a);
            b = whole(l.b, h.b);
            if (!a || !b) continue;
            high_first = turned;
            break;
        }
        if (!a || !b || a->is_immediate() || (a->is_memory() && b->is_memory())) return std::nullopt;
        if ((low != kNoReg) != (a->is_register() || b->is_register())) return std::nullopt;
        // where the outcomes of the two lead: -1 is past them all
        std::optional<bool> sign_of_high, sign_of_low;
        const auto destination = [&](int label) {
            for (std::size_t n = end; n < code_.size() && code_[n].op == Mop::Label; ++n)
                if (code_[n].label == label) return -1;
            return label;
        };
        const auto leads = [&](int order_high, int order_low) -> std::optional<int> {
            for (std::size_t w = 0; w < 2; ++w)
                for (const Ins* jump : words[w].jumps) {
                    const bool of_high = (w == 0) == high_first;
                    const auto is_taken = taken(jump->condition, of_high ? order_high : order_low, of_high ? sign_of_high : sign_of_low);
                    if (!is_taken) return std::nullopt;
                    if (*is_taken) return destination(jump->label);
                }
            return -1;
        };
        std::array<std::array<int, 3>, 3> to{};
        int target = -1;
        for (const int h : {-1, 0, 1})
            for (const int l : {-1, 0, 1}) {
                const auto there = leads(h, l);
                if (!there) return std::nullopt;
                to[static_cast<std::size_t>(h + 1)][static_cast<std::size_t>(l + 1)] = *there;
                if (*there == -1) continue;
                if (target != -1 && target != *there) return std::nullopt;
                target = *there;
            }
        if (target == -1 || sign_of_low.value_or(false)) return std::nullopt;   // (the low halves have no sign)
        // the one jump that leads there with every outcome there is
        const auto is_half = [&](int shift, std::uint32_t value) { return b->is_constant() && (static_cast<std::uint32_t>(b->value) >> shift & 0xFFFF) == value; };
        for (const Condition c : {Condition::Equal, Condition::NotEqual, Condition::Less, Condition::GreaterEqual, Condition::LessEqual, Condition::Greater, Condition::Below, Condition::AboveEqual, Condition::BelowEqual, Condition::Above}) {
            std::optional<bool> sign = sign_of_high;
            bool fits = true;
            for (const int h : {-1, 0, 1})
                for (const int l : {-1, 0, 1}) {
                    const auto is_taken = taken(c, h != 0 ? h : l, sign);
                    const bool has_sign = sign.value_or(true);   // (nothing without one is below 0 or above the last)
                    const bool never = (l < 0 && is_half(0, 0)) || (l > 0 && is_half(0, 0xFFFF)) || (h < 0 && !has_sign && is_half(16, 0)) || (h > 0 && !has_sign && is_half(16, 0xFFFF));
                    fits = fits && is_taken && (never || *is_taken == (to[static_cast<std::size_t>(h + 1)][static_cast<std::size_t>(l + 1)] == target));
                }
            if (!fits) continue;
            Ins jump = make(Mop::JumpIf, {}, {}, 0);
            jump.condition = c;
            jump.label = target;
            return Move{.kind = Move::Kind::Compares, .count = end - i, .wide = {make(Mop::Cmp, *a, *b), jump}};
        }
        return std::nullopt;
    }

    const std::vector<Ins>& code_;
    const Liveness live_;
    std::vector<std::size_t> labels_;   // where each is
    std::vector<int> jumps_;            // how many jumps lead to each
    bool favour_size_;
    std::vector<Ins> out_;
    std::vector<Item> items_;
    std::vector<std::size_t> beside_;   // where the open pair's high half was worked out in out_
    std::size_t written_ = 0;           // the end of what of the pair is in out_ already
    Reg wide_ = AX;   // the open pair's low register
};

// --- multiplied and divided where it stands ---

// What was pushed for a routine, the last push first: the registers or the memory of each of its two values, if it is one of 4 bytes or a number.
struct Argument {
    std::vector<std::size_t> pushes;
    std::optional<Operand> value;
};

std::optional<std::array<Argument, 2>> arguments_of(const std::vector<Ins>& code) {
    std::array<Argument, 2> out;
    std::size_t n = 0;
    const auto only_first = [&]() -> std::optional<std::array<Argument, 2>> {
        if (n == 0) return std::nullopt;
        out[1] = {};
        return out;
    };
    int passed = 0;   // bytes that were taken off the stack again
    for (std::size_t i = code.size(); i-- > 0 && n < 2;) {
        const Ins& ins = code[i];
        switch (ins.op) {
        case Mop::Label: case Mop::Jump: case Mop::JumpIf: case Mop::JumpTable: case Mop::Return: return only_first();
        case Mop::Pop: passed += ins.size; continue;
        case Mop::Call: case Mop::CallThrough: passed += ins.pops; continue;
        case Mop::Push: break;
        default:
            if (has(effects_of(ins).writes, SP)) {
                if (ins.op != Mop::Add || !ins.b.is_constant()) return only_first();
                passed += ins.b.value;
            }
            continue;
        }
        if (passed > 0) {
            passed -= ins.size;
            if (passed < 0) return only_first();
            continue;
        }
        Argument& argument = out[n];
        argument.pushes.push_back(i);
        if (ins.size == 4) {
            if (argument.pushes.size() > 1) return only_first();
            argument.value = ins.a;
            ++n;
        } else if (argument.pushes.size() == 2) {
            const Operand& low = code[argument.pushes.front()].a;
            if (low.is_constant() && ins.a.is_constant()) argument.value = immediate(both_halves(low.value, ins.a.value));
            ++n;
        }
    }
    return n == 2 ? std::optional(std::move(out)) : only_first();
}

// Whether what is in this memory may be another value after the instructions from `first` on.
bool may_change(const Operand& memory, const std::vector<Ins>& code, std::size_t first) {
    for (std::size_t i = first; i < code.size(); ++i) {
        const Effects e = effects_of(code[i]);
        if (e.writes_memory && code[i].op != Mop::Push) return true;
        for (const Reg r : {memory.base, memory.index, memory.segment})
            if (r != kNoReg && has(e.writes, r)) return true;
    }
    return false;
}

// The instructions in place of a call of the routine whose arguments `code` ends with pushing.
void work_in_line(std::vector<Ins>& code, const Ins& call) {
    const LongOperator op = *routine_of(call);
    std::vector<std::size_t> dropped;
    Operand other = in(CX);
    std::vector<Ins> more;
    const auto arguments = arguments_of(code);
    const bool known = arguments && (*arguments)[0].value && (*arguments)[0].pushes.front() + 1 == code.size();
    if (!known) more = {make(Mop::Pop, in(AX)), make(Mop::Pop, in(CX))};
    else {
        const auto& [first, second] = *arguments;
        dropped = first.pushes;
        if (!is_word(*first.value, AX)) more.push_back(make(Mop::Mov, in(AX), *first.value));
        const auto& value = second.value;
        // (Microsoft C leaves a number where it is when something else was taken off the stack meanwhile)
        const bool popped = !second.pushes.empty() && std::any_of(code.begin() + static_cast<std::ptrdiff_t>(second.pushes.front()), code.end(), [](const Ins& ins) { return ins.op == Mop::Pop; });
        if (call.divides_late) more.push_back(make(Mop::Pop, in(CX)));
        else if (value && value->is_constant() && !popped) {
            dropped.insert(dropped.end(), second.pushes.begin(), second.pushes.end());
            more.push_back(make(Mop::Mov, in(CX), *value));
        } else if (value && value->is_memory() && value->segment == kNoReg && !may_change(*value, code, second.pushes.front() + 1)) {
            dropped.insert(dropped.end(), second.pushes.begin(), second.pushes.end());
            other = *value;
        } else more.push_back(make(Mop::Pop, in(CX)));
    }
    std::ranges::sort(dropped, std::ranges::greater{});
    for (const std::size_t i : dropped) code.erase(code.begin() + static_cast<std::ptrdiff_t>(i));
    code.insert(code.end(), more.begin(), more.end());
    // `push [h]; mov eax,[g]; pop ecx`: `mov ecx,[h]; mov eax,[g]`
    if (call.divides_late && known && more.size() == 2 && code.size() >= 3) {
        Ins& pushed = code[code.size() - 3];
        if (pushed.op == Mop::Push && pushed.size == 4) {
            pushed = make(Mop::Mov, in(CX), pushed.a);
            code.pop_back();
        }
    }
    if (op == LongOperator::Mul) {
        code.push_back(make(call.without_sign ? Mop::Mul : Mop::Imul, other));
        return;
    }
    const bool with_sign = op == LongOperator::Div || op == LongOperator::Rem;
    code.push_back(with_sign ? make(Mop::Cdq) : make(Mop::Xor, in(DX), in(DX)));
    code.push_back(make(with_sign ? Mop::Idiv : Mop::Div, other));
    if (op == LongOperator::Rem || op == LongOperator::UnsignedRem) code.push_back(make(Mop::Mov, in(AX), in(DX)));
}

// The quotients of longs in `e` of which only the low word is used.
void narrowed_quotients(Node* e, std::vector<Node*>& found) {
    if (!e || e->op == Op::Call || e->op == Op::Assign) return;
    if (e->op == Op::Cast && size_of(e->type) == 2 && (e->a->op == Op::Div || e->a->op == Op::Mod) && size_of(e->a->type) == 4) {
        found.push_back(e->a);
        return;
    }
    for (Node* const k : {e->a, e->b, e->c}) narrowed_quotients(k, found);
}

void late_divisor_in(Node* e) {
    std::vector<Node*> found;
    narrowed_quotients(e, found);
    if (found.size() == 1) found.front()->divides_late = true;
}

void late_divisors_of_stores(Node* e) {
    if (!e) return;
    for (Node* const k : {e->a, e->b, e->c}) late_divisors_of_stores(k);
    for (Node* const k : e->arguments) late_divisors_of_stores(k);
    if (e->op == Op::Compare) {
        late_divisor_in(e);
        return;
    }
    if ((e->op == Op::Assign || e->op == Op::Update) && size_of(e->type) == 2 && e->a->op != Op::LocalAddress) late_divisor_in(e->b);
}

// Whether `*p *= n` through a far pointer is done to one place: ES and a register keep where it is.
bool keeps_its_place(const Function& f, const Node& e) {
    const Node* address = e.a;
    if (address->op == Op::Add && address->b->op == Op::Constant) address = address->a;
    if (address->op != Op::Load || address->type != Type::Far || address->a->op != Op::LocalAddress) return false;   // (a global pointer is loaded twice)
    const auto uses_segment = [](const auto& self, const Node& n) -> bool {
        if (n.type == Type::Far || n.op == Op::Call || n.op == Op::Assign || n.op == Op::Update) return true;
        return std::ranges::any_of(std::array<const Node*, 3>{n.a, n.b, n.c}, [&](const Node* k) { return k && self(self, *k); });
    };
    if (uses_segment(uses_segment, *e.b)) return false;
    const bool by_steps = !f.favour_size && e.b->op == Op::Constant && (e.binary == Op::Shl || e.binary == Op::Shr || (e.binary == Op::Mul && e.b->value <= 15));
    return !by_steps;
}

Node* stored(Function& f, Node* e) {
    for (Node** k : {&e->a, &e->b, &e->c})
        if (*k) *k = stored(f, *k);
    for (Node*& k : e->arguments) k = stored(f, k);
    const bool shifts = e->binary == Op::Shl || e->binary == Op::Shr;
    if (e->op != Op::Update || size_of(e->type) != 4 || e->type == Type::Far || e->old_value || e->is_volatile || has_effect(*e->a)) return e;
    if (!shifts && e->binary != Op::Mul && e->binary != Op::Div && e->binary != Op::Mod) return e;
    if (shifts && e->b->op == Op::Constant && e->b->value >= 16) return e;   // (one half is made of the other)
    if (keeps_its_place(f, *e)) return e;
    Node* load = f.make(Op::Load, e->type);
    load->a = e->a;
    Node* made = f.make(e->binary, e->type);
    made->a = load;
    made->b = e->b;
    const auto is_name = [](const Node& address) { return address.op == Op::LocalAddress || address.op == Op::GlobalAddress; };
    if (e->binary == Op::Mul && !is_name(*e->a) && e->b->op == Op::Load && is_name(*e->b->a)) std::swap(made->a, made->b);   // (what a pointer leads to is loaded last)
    Node* store = f.make(Op::Assign, e->type);
    store->a = e->a;
    store->b = made;
    return store;
}

}  // namespace

void store_what_changes(Function& function) {
    for (codegen16::Step& s : function.body)
        if (s.value) s.value = stored(function, s.value);
}

void find_late_divisors(Function& function) {
    for (const codegen16::Step& s : function.body) {
        late_divisors_of_stores(s.value);
        if (s.kind == codegen16::Step::Kind::Branch) late_divisor_in(s.value);
    }
}

// What is divided by is late only when nothing overwrites DX with another routine's value: from the last call back.
void put_divisors_in_order(std::vector<Ins>& code) {
    bool next_is_early = false;
    for (std::size_t i = code.size(); i-- > 0;) {
        Ins& ins = code[i];
        const auto is_dx = [](const Operand& o) { return o.reg == DX; };
        if (ins.op == Mop::Call && routine_of(ins) && !shift_of(*routine_of(ins))) {
            if (next_is_early) ins.divides_late = false;
            next_is_early = !ins.divides_late;
        } else if (ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return || ins.op == Mop::Call || ins.op == Mop::CallThrough ||
                   ins.op == Mop::Cwd || is_dx(ins.a) || is_dx(ins.b))
            next_is_early = false;
    }
}

void join_words(Body& body, bool favour_size) {
    put_divisors_in_order(body.code);
    std::vector<Ins> out;
    for (const Ins& ins : Joiner(body, favour_size).run()) {
        const bool is_rest = !out.empty() && out.back().op == Mop::Mov && out.back().size == 4 && is_word(out.back().a, AX) && is_word(out.back().b, DX);
        if (ins.op == Mop::Call && ins.size == 4) work_in_line(out, ins);
        else if (is_rest && ins.op == Mop::Mov && ins.size == 4 && is_word(ins.a, DX) && is_word(ins.b, AX)) continue;   // (EDX has it)
        else out.push_back(ins);
    }
    body.code = std::move(out);
}

}  // namespace cb::build::codegen16
