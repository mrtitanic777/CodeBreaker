#include "build/codegen16/tidy.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <optional>
#include <span>
#include <utility>

#include "build/codegen16/allocate.hpp"
#include "build/codegen16/gaps.hpp"
#include "build/codegen16/helper_frame.hpp"

namespace cb::build::codegen16 {

namespace {

Ins make(Mop op, int size = 2, Operand a = {}, Operand b = {}) {
    Ins ins;
    ins.op = op;
    ins.size = size;
    ins.a = a;
    ins.b = b;
    return ins;
}
bool touches(const Ins& ins, Reg r) {
    const Effects e = effects_of(ins);
    return std::find(e.reads.begin(), e.reads.end(), r) != e.reads.end() || std::find(e.writes.begin(), e.writes.end(), r) != e.writes.end();
}

// --- values at hand ---

// What each register and each place in memory holds, as numbers: the same number, the same value.
class Values {
public:
    Values(const Body& body, const LocalFacts& locals) : locals_(locals), ways_(static_cast<std::size_t>(body.labels)) {
        forget_all();
        // a label that is jumped back to: what holds there is not known yet when the code is read from the top
        std::vector<bool> passed(ways_.size(), false);
        const auto jumped_to = [&](int label) {
            if (passed[static_cast<std::size_t>(label)]) ways_[static_cast<std::size_t>(label)].from_below = true;
        };
        for (const Ins& ins : body.code) {
            if (ins.op == Mop::Label) passed[static_cast<std::size_t>(ins.label)] = true;
            if (ins.op == Mop::Jump || ins.op == Mop::JumpIf) jumped_to(ins.label);
            for (const int label : ins.targets) jumped_to(label);
        }
    }

    // What holds at the labels that code only jumps back to, once all of it was passed. The code may then be passed again, knowing that.
    void begin_again(const Body& body) {
        std::vector<Ways> known(ways_.size());
        for (std::size_t i = 1; i < body.code.size(); ++i) {
            const Ins &ins = body.code[i], &before = body.code[i - 1];
            if (ins.op != Mop::Label || (before.op != Mop::Jump && before.op != Mop::Return)) continue;
            const auto label = static_cast<std::size_t>(ins.label);
            if (ways_[label].from_below && ways_[label].met) {
                known[label] = std::move(ways_[label]);
                known[label].is_known = true;
            }
        }
        for (std::size_t l = 0; l < ways_.size(); ++l) known[l].from_below = ways_[l].from_below || known[l].is_known;
        ways_ = std::move(known);
        forget_all();
        reached_ = true;
    }

    // One instruction, in its better form; false when it is not needed.
    bool pass(Ins& ins) {
        if (ins.op == Mop::Label) {
            compared_.reset();   // (not on every way here)
            arrive(ins.label);
            return true;
        }

        if (ins.op == Mop::Jump || ins.op == Mop::JumpIf) leave_for(ins.label);
        for (const int label : ins.targets) leave_for(label);
        if (ins.op == Mop::JumpIf) {   // (AX is what it was compared with when the jump for the other case is not made)
            if (ins.condition == Condition::NotEqual && compared_) registers_[AX] = number_of(immediate(*compared_));
            return true;
        }
        if (ins.op == Mop::Jump || ins.op == Mop::Return || ins.op == Mop::JumpTable) {
            reached_ = false;
            return true;
        }
        if (ins.size == 2 && !better(ins)) return false;
        // a byte of what AX holds too, wanted in AL
        if (ins.op == Mop::Mov && ins.size == 1 && ins.a == in(AX, Operand::Part::Low) && ins.b.is_register() && ins.b.reg != AX && registers_[ins.b.reg] == registers_[AX]) {
            if (ins.b.part == Operand::Part::Low) return false;
            ins.b.reg = AX;
        }
        follow(ins);
        const bool is_test = (ins.op == Mop::Or || ins.op == Mop::Test) && ins.a == ins.b;
        compared_.reset();
        if (ins.size == 2 && ins.a == in(AX) && is_test) compared_ = 0;
        if (ins.size == 2 && ins.a == in(AX) && ins.op == Mop::Cmp && ins.b.is_constant()) compared_ = static_cast<std::int16_t>(ins.b.value);
        just_copied_ = ins.op == Mop::Mov && ins.size == 2 && ins.a.is_register() && ins.b == in(AX);
        return true;
    }

private:
    static constexpr int kOneOfSeveral = -2;
    struct Place {
        int segment = 0, base = 0, index = 0;   // the values of these registers (0: none)
        std::int32_t at = 0;
        SymbolId symbol = 0;
        int local = -1;   // the one whose place it is (LocalFacts::place)
        int size = 2;
        int named = -1;   // the local it was read or written as
    };
    struct Held {
        Place place;
        int value;
    };
    using Registers = std::array<int, FLAGS + 1>;
    // What holds on every way to a label that was met so far.
    struct Ways {
        bool from_below = false, met = false, is_known = false;
        Registers registers{};
        std::vector<Held> places;
    };

    void forget_all() {
        places_.clear();
        for (int& v : registers_) v = next_++;
    }
    // Where a label is, AX is known by one name only: the first variable in memory it was stored to, else the register it was copied to.
    bool has_more_names() const { return first_store_ && first_store_->value == registers_[AX] && registers_[AX] != settled_; }
    void keep_one_name() {
        const int v = registers_[AX];
        for (const Reg r : {SI, DI})
            if (registers_[r] == v) registers_[r] = next_++;
        std::erase_if(places_, [&](const Held& h) { return h.value == v && !same(h.place, first_store_->place); });
    }
    static bool same_values(const Place& a, const Place& b) { return same(a, b) && a.size == b.size; }
    void leave_for(int label) {
        if (!takes_ways(label)) return;
        if (!has_more_names()) {
            add_way(label);
            return;
        }
        const Registers registers = registers_;
        const std::vector<Held> places = places_;
        keep_one_name();
        add_way(label);
        registers_ = registers;
        places_ = places;
    }
    bool takes_ways(int label) const { return reached_ && !ways_[static_cast<std::size_t>(label)].is_known; }
    void add_way(int label) {
        Ways& to = ways_[static_cast<std::size_t>(label)];
        if (!to.met) {
            to.met = true;
            to.registers = registers_;
            to.places = places_;
            return;
        }
        // (what is one value on the one way and another on the other is a new one; all that held the first two hold it)
        std::vector<std::array<int, 3>> joined;
        const auto join = [&](int a, int b) {
            if (a == b) return a;
            // (a number is none: Microsoft C loads the variable once more then)
            const auto is_number = [&](int v) { return std::ranges::any_of(constants_, [&](const auto& c) { return c.second == v; }); };
            if (is_number(a) || is_number(b)) return next_++;
            for (const auto& [x, y, both] : joined)
                if (x == a && y == b) return both;
            joined.push_back({a, b, next_});
            return next_++;
        };
        for (std::size_t r = 0; r < registers_.size(); ++r) to.registers[r] = join(to.registers[r], registers_[r]);
        std::erase_if(to.places, [&](Held& h) {
            const auto here = std::find_if(places_.begin(), places_.end(), [&](const Held& p) { return same_values(p.place, h.place); });
            if (here == places_.end()) return true;
            h.value = join(h.value, here->value);
            if (here->place.named != h.place.named) h.place.named = kOneOfSeveral;
            return false;
        });
    }
    void arrive(int label) {
        leave_for(label);   // (what comes from above is one more way)
        const Ways& to = ways_[static_cast<std::size_t>(label)];
        if (to.met && (to.is_known || !to.from_below)) {
            registers_ = to.registers;
            places_ = to.places;
        } else {
            forget_all();
        }
        settled_ = registers_[AX];
        reached_ = true;
    }

    int value_of(Reg r) const { return r == kNoReg ? 0 : registers_[r]; }
    Place place_of(const Operand& m, int size) const {
        return {value_of(m.segment), m.local >= 0 ? 0 : value_of(m.base), value_of(m.index), m.value, m.symbol, m.local >= 0 ? locals_.place[static_cast<std::size_t>(m.local)] : m.local, size, m.local};
    }
    static bool same(const Place& a, const Place& b) {
        return a.segment == b.segment && a.base == b.base && a.index == b.index && a.at == b.at && a.symbol == b.symbol && a.local == b.local;
    }
    bool is_private(const Place& p) const { return p.local >= 0 && locals_.is_private[static_cast<std::size_t>(p.local)]; }
    bool may_overlap(const Place& a, const Place& b) const {
        if (a.local != b.local) {
            if (a.local >= 0 && b.local >= 0) return false;
            if (is_private(a) || is_private(b)) return false;
            // a name of the module is no local
            const Place& other = a.local >= 0 ? b : a;
            return other.symbol == 0;
        }
        if (a.symbol != b.symbol && a.symbol != 0 && b.symbol != 0) return false;
        if (a.segment == b.segment && a.base == b.base && a.index == b.index && a.symbol == b.symbol) return a.at < b.at + b.size && b.at < a.at + a.size;
        return true;
    }
    static bool is_selector(const Operand& o) { return o.is_immediate() && o.of_segment; }
    std::optional<int> held(const Operand& o) const {
        if (o.is_register() && o.part == Operand::Part::Word) return value_of(o.reg);
        if (o.is_constant()) {
            for (const auto& [number, value] : constants_)
                if (number == static_cast<std::int16_t>(o.value)) return value;
        }
        if (is_selector(o)) {
            for (const auto& [selector, value] : selectors_)
                if (selector == o) return value;
        }
        if (o.is_memory() && !o.is_volatile) {
            const Place p = place_of(o, 2);
            for (const Held& h : places_)
                if (same(h.place, p)) return h.value;
        }
        return std::nullopt;
    }
    // What is known to be at `m` was read or written as the same local.
    bool was_named(const Operand& m) const {
        const Place p = place_of(m, 2);
        const auto h = std::ranges::find_if(places_, [&](const Held& known) { return same(known.place, p); });
        return h != places_.end() && h->place.named == p.named;
    }
    int number_of(const Operand& o) {
        if (const auto v = held(o)) return *v;
        const int v = next_++;
        if (o.is_constant()) constants_.emplace_back(static_cast<std::int16_t>(o.value), v);
        else if (is_selector(o)) selectors_.emplace_back(o, v);
        else if (o.is_memory() && !o.is_volatile) places_.push_back({place_of(o, 2), v});
        return v;
    }
    // Whether the value is what `or si,ax` left, and AX still has the same number.
    bool is_tested_copy(int value) const { return std::ranges::find(tested_copies_, std::pair{value, registers_[AX]}) != tested_copies_.end(); }
    std::optional<Reg> register_with(int value) const {
        for (const Reg r : {AX, DX, CX, BX, SI, DI})
            if (registers_[r] == value) return r;
        return std::nullopt;
    }
    void written(const Operand& m, int size) {
        const Place p = place_of(m, size);
        std::erase_if(places_, [&](const Held& h) { return may_overlap(h.place, p); });
    }

    bool better(Ins& ins) {
        const auto at_hand = [&](Operand& o) {
            if (!o.is_memory() || o.is_volatile) return;
            if (const auto v = held(o))
                if (const auto r = register_with(*v)) o = in(*r);
        };
        // (a variable's register that AX was copied to: AX)
        const auto beside_ax = [&](Operand& o) {
            if (o.is_register() && o.part == Operand::Part::Word && (o.reg == SI || o.reg == DI) && registers_[AX] == registers_[o.reg]) o = in(AX);
        };
        switch (ins.op) {
        case Mop::Mov: {
            if (ins.a.is_register()) {
                if (ins.b.is_memory() && ins.b.is_volatile) return true;
                if (ins.b.is_immediate() && !ins.b.is_constant() && !is_selector(ins.b)) return true;
                const auto v = held(ins.b);
                if (!v) return true;
                if (registers_[ins.a.reg] == *v) return false;
                if (ins.b.is_register() && (ins.b.reg == SI || ins.b.reg == DI) && (registers_[AX] == *v || (ins.a.reg != AX && is_tested_copy(*v)))) ins.b = in(AX);
                if (ins.b.is_memory()) {
                    at_hand(ins.b);
                    if (ins.b.is_memory() && !is_segment(ins.a.reg)) {   // a number that was stored
                        for (const auto& [number, value] : constants_)
                            if (value == *v) ins.b = immediate(number);
                    }
                }
                return true;
            }
            if (!ins.a.is_memory() || ins.a.is_volatile) return true;
            const auto there = held(ins.a), stored = held(ins.b);
            // (another value of the same variable needs a store of its own: what gives the first one may go when nothing reads that)
            if (there && stored && *there == *stored && was_named(ins.a)) return false;
            if (ins.b.is_register() && !is_segment(ins.b.reg) && ins.a.base == kNoReg && ins.a.index == kNoReg && registers_[AX] == registers_[ins.b.reg])
                ins.b = in(AX);
            return true;
        }
        case Mop::Xor:
            if (ins.a.is_register() && ins.a == ins.b)
                if (const auto v = held(immediate(0)); v && registers_[ins.a.reg] == *v) return false;
            at_hand(ins.b);
            return true;
        case Mop::Les: {
            if (ins.b.is_volatile) return true;
            Operand high = ins.b;
            high.value += 2;
            const auto low_value = held(ins.b), high_value = held(high);
            if (!high_value || registers_[ES] != *high_value) return true;
            if (low_value && registers_[ins.a.reg] == *low_value) return false;
            ins.op = Mop::Mov;
            at_hand(ins.b);
            return true;
        }
        case Mop::Cmp:
            at_hand(ins.a);
            if (!ins.a.is_memory() || !ins.b.is_memory()) at_hand(ins.b);
            if (ins.a.is_memory()) beside_ax(ins.b);
            if (ins.a.is_register() && ins.b.is_register())
                if (const auto nothing = held(immediate(0)); nothing && registers_[ins.b.reg] == *nothing) ins.b = immediate(0);
            if (ins.a.is_register() && ins.b.is_constant() && ins.b.value == 0) {
                ins.op = Mop::Or;
                ins.b = ins.a;
                beside_ax(ins.b);
            }
            return true;
        case Mop::Or:
            if (ins.a == ins.b) beside_ax(ins.b);
            else at_hand(ins.b);
            return true;
        case Mop::Test:
        case Mop::Push:
            at_hand(ins.a);
            if (ins.op == Mop::Push) beside_ax(ins.a);
            return true;
        case Mop::Imul: case Mop::Mul: case Mop::Idiv: case Mop::Div:
            at_hand(ins.a);
            return true;
        default:
            if (is_arithmetic(ins.op) || ins.op == Mop::ImulBy) at_hand(ins.b);
            return true;
        }
    }

    void follow(const Ins& ins) {
        const auto fresh_registers = [&] {
            for (const Reg r : effects_of(ins).writes)
                if (r < registers_.size()) registers_[r] = next_++;
        };
        if (ins.op == Mop::Call || ins.op == Mop::CallThrough) {
            fresh_registers();
            std::erase_if(places_, [&](const Held& h) { return !is_private(h.place); });
            return;
        }
        if (ins.op == Mop::InPlace && !effects_of(ins).writes_memory) {
            fresh_registers();
            return;
        }
        if (ins.op == Mop::Movs || ins.op == Mop::RepMovs || ins.op == Mop::Stos || ins.op == Mop::RepStos || ins.op == Mop::InPlace || ins.op == Mop::X87) {   // where it writes is not known
            fresh_registers();
            std::erase_if(places_, [&](const Held& h) { return !is_private(h.place); });
            return;
        }
        if (ins.op == Mop::Mov && ins.size == 2) {
            if (ins.a.is_register()) {
                registers_[ins.a.reg] = ins.b.is_immediate() && !ins.b.is_constant() && !is_selector(ins.b) ? next_++ : number_of(ins.b);
                return;
            }
            const int v = ins.b.is_immediate() && !ins.b.is_constant() && !is_selector(ins.b) ? next_++ : number_of(ins.b);
            written(ins.a, 2);
            if (!ins.a.is_volatile) places_.push_back({place_of(ins.a, 2), v});
            if (!ins.a.is_volatile && ins.b == in(AX) && (!first_store_ || first_store_->value != v)) first_store_ = places_.back();
            return;
        }
        if ((ins.op == Mop::Xor || ins.op == Mop::Sub) && ins.a.is_register() && ins.a == ins.b && ins.size == 2) {
            registers_[ins.a.reg] = number_of(immediate(0));
            return;
        }
        if (ins.op == Mop::Les) {
            Operand high = ins.b;
            high.value += 2;
            const int l = number_of(ins.b), h = number_of(high);
            registers_[ins.a.reg] = l;
            registers_[ES] = h;
            return;
        }
        if (ins.op == Mop::Or && ins.size == 2 && ins.a.is_register() && ins.b.is_register() && ins.a.part == Operand::Part::Word && ins.b.part == Operand::Part::Word &&
            registers_[ins.a.reg] == registers_[ins.b.reg]) {   // (it stays what it is; `or si,ax` gives a value of its own)
            registers_[FLAGS] = next_++;
            if (just_copied_ || ins.a.reg != ins.b.reg) {
                registers_[ins.a.reg] = next_++;
                if (ins.b == in(AX)) tested_copies_.emplace_back(registers_[ins.a.reg], registers_[AX]);
            }
            return;
        }
        const Effects e = effects_of(ins);
        if (e.writes_memory && ins.op != Mop::Push && ins.a.is_memory()) written(ins.a, ins.size);
        fresh_registers();
    }

    const LocalFacts& locals_;
    Registers registers_{};
    std::vector<Held> places_;
    std::vector<Ways> ways_;
    bool reached_ = true;
    std::vector<std::pair<std::int32_t, int>> constants_;
    std::vector<std::pair<Operand, int>> selectors_;
    std::vector<std::pair<int, int>> tested_copies_;   // what `or si,ax` left in SI, and what AX had
    std::optional<std::int32_t> compared_;   // what AX was compared with just before
    bool just_copied_ = false;               // AX was copied just before
    std::optional<Held> first_store_;        // where the value that AX had then was stored first
    int settled_ = 0;                        // what was in AX at the last label
    int next_ = 1;
};

bool use_values_at_hand(Body& body, const LocalFacts& locals) {
    Values values(body, locals);
    for (Ins ins : body.code) values.pass(ins);
    values.begin_again(body);
    std::vector<Ins> kept;
    kept.reserve(body.code.size());
    for (Ins& ins : body.code)
        if (values.pass(ins)) kept.push_back(std::move(ins));
    const bool changed = kept.size() != body.code.size();
    body.code = std::move(kept);
    return changed;
}

// --- what nothing reads ---

bool reads_local(const Ins& ins, int local) {
    const auto is_it = [&](const Operand& o) { return o.is_memory() && o.local == local; };
    if (is_it(ins.b) || is_it(ins.c)) return true;
    if (!is_it(ins.a)) return false;
    // (inc, add and the like read it only to write it again)
    const bool only_writes = ins.op == Mop::Mov || (is_arithmetic(ins.op) && ins.op != Mop::Cmp) || ins.op == Mop::Inc || ins.op == Mop::Dec || ins.op == Mop::Neg ||
                             ins.op == Mop::Not || (ins.op >= Mop::Shl && ins.op <= Mop::Rcr);
    return !only_writes;
}

bool drop_unread(Body& body, const LocalFacts& locals) {
    const std::vector<bool>& is_private = locals.is_private;
    // which of a local's first 4 bytes are read, or that any may be (an address, an index, what is larger)
    constexpr unsigned kAny = 0x10;
    const auto bytes_of = [](const Ins& ins, const Operand& o) -> unsigned {
        const bool changes = ins.op == Mop::Inc || ins.op == Mop::Dec || ins.op == Mop::Neg || ins.op == Mop::Not || (ins.op >= Mop::Shl && ins.op <= Mop::Rcr);
        const bool plain = (ins.op == Mop::Mov || ins.op == Mop::Push || is_arithmetic(ins.op) || ins.op == Mop::Test || changes) && o.index == kNoReg && o.value >= 0 && o.value + ins.size <= 4;
        return plain ? ((1U << ins.size) - 1) << o.value : kAny;
    };
    std::vector<unsigned> read(is_private.size(), 0);
    for (const Ins& ins : body.code)
        for (const Operand* o : {&ins.a, &ins.b, &ins.c})
            if (o->is_memory() && o->local >= 0 && reads_local(ins, o->local)) read[static_cast<std::size_t>(o->local)] |= bytes_of(ins, *o);
    const auto is_read = [&](const Ins& ins) {
        const unsigned bytes = read[static_cast<std::size_t>(ins.a.local)], written = bytes_of(ins, ins.a);
        if (ins.op == Mop::Mov && locals.stored_whole[static_cast<std::size_t>(ins.a.local)]) return true;
        return bytes >= kAny || (written == kAny ? bytes != 0 : (bytes & written) != 0);
    };
    const Liveness live(body.code, body.labels, kFirstVirtual);
    // what is changed in its place is read as well when the flags that gives are used: the carry between the halves of a long only if the other half is read
    for (bool again = true; again;) {
        again = false;
        for (std::size_t i = 0; i < body.code.size(); ++i) {
            const Ins& ins = body.code[i];
            if (ins.op == Mop::Mov || !ins.a.is_memory() || ins.a.local < 0 || !live.after(i, FLAGS) || std::ranges::count(effects_of(ins).writes, FLAGS) == 0) continue;
            const Ins* const next = i + 1 < body.code.size() ? &body.code[i + 1] : nullptr;
            const bool carries = next && (next->op == Mop::Adc || next->op == Mop::Sbb || next->op == Mop::Rcl || next->op == Mop::Rcr) && next->a.is_memory() && next->a.local == ins.a.local;
            if (carries && !live.after(i + 1, FLAGS) && !is_read(*next)) continue;
            unsigned& bytes = read[static_cast<std::size_t>(ins.a.local)];
            const unsigned with = bytes | bytes_of(ins, ins.a);
            again = again || with != bytes;
            bytes = with;
        }
    }
    std::vector<Ins> kept;
    kept.reserve(body.code.size());
    for (std::size_t i = 0; i < body.code.size(); ++i) {
        Ins& ins = body.code[i];
        const bool removable = ins.op == Mop::Mov || is_arithmetic(ins.op) || ins.op == Mop::Test || (ins.op >= Mop::Inc && ins.op <= Mop::Not) ||
                               (ins.op >= Mop::ImulBy && ins.op <= Mop::Cwd) || ins.op == Mop::Mul || ins.op == Mop::Imul || ins.op == Mop::Lea || ins.op == Mop::Les;
        bool wanted = !removable || ins.a.is_volatile || ins.b.is_volatile;
        if (!wanted) {
            const Effects e = effects_of(ins);
            for (const Reg r : e.writes) wanted = wanted || r == SP || live.after(i, r);
            if (e.writes_memory) wanted = wanted || ins.a.local < 0 || !is_private[static_cast<std::size_t>(ins.a.local)] || is_read(ins);
        }
        if (wanted) kept.push_back(std::move(ins));
    }
    const bool changed = kept.size() != body.code.size();
    body.code = std::move(kept);
    return changed;
}

// --- jumps ---

bool shorten_jumps(Body& body) {
    std::vector<Ins>& code = body.code;
    bool changed = false;
    // where a label leads
    std::vector<int> leads(static_cast<std::size_t>(body.labels));
    for (int l = 0; l < body.labels; ++l) leads[static_cast<std::size_t>(l)] = l;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (code[i].op != Mop::Label) continue;
        std::size_t k = i;
        while (k < code.size() && code[k].op == Mop::Label) ++k;
        if (k < code.size() && code[k].op == Mop::Jump) leads[static_cast<std::size_t>(code[i].label)] = code[k].label;
        else leads[static_cast<std::size_t>(code[i].label)] = code[k - 1].label;
    }
    const auto end_of = [&](int l) {
        for (int n = 0; n < body.labels && leads[static_cast<std::size_t>(l)] != l; ++n) l = leads[static_cast<std::size_t>(l)];
        return l;
    };
    for (Ins& ins : code) {
        if (ins.op == Mop::Jump || ins.op == Mop::JumpIf) {
            const int to = end_of(ins.label);
            changed = changed || to != ins.label;
            ins.label = to;
        }
        for (int& t : ins.targets) t = end_of(t);
    }
    std::vector<int> used(static_cast<std::size_t>(body.labels), 0);
    for (const Ins& ins : code) {
        if (ins.op == Mop::Jump || ins.op == Mop::JumpIf) ++used[static_cast<std::size_t>(ins.label)];
        for (const int t : ins.targets) ++used[static_cast<std::size_t>(t)];
    }
    std::vector<Ins> out;
    out.reserve(code.size());
    bool reached = true;
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins& ins = code[i];
        if (ins.op == Mop::Label) {
            if (!used[static_cast<std::size_t>(ins.label)]) {
                changed = true;
                continue;
            }
            reached = true;
        }
        if (!reached) {
            changed = true;
            continue;
        }
        const auto next_is = [&](std::size_t from, int label) {
            for (std::size_t k = from; k < code.size() && code[k].op == Mop::Label; ++k)
                if (code[k].label == label) return true;
            return false;
        };
        if ((ins.op == Mop::Jump || ins.op == Mop::JumpIf) && next_is(i + 1, ins.label)) {
            changed = true;
            continue;
        }
        if (ins.op == Mop::JumpIf && i + 1 < code.size() && code[i + 1].op == Mop::Jump && next_is(i + 2, ins.label)) {
            ins.condition = opposite(ins.condition);
            ins.label = code[i + 1].label;
            out.push_back(std::move(ins));
            ++i;
            changed = true;
            continue;
        }
        if (ins.op == Mop::Jump || ins.op == Mop::Return || ins.op == Mop::JumpTable) reached = false;
        out.push_back(std::move(ins));
    }
    code = std::move(out);
    return changed;
}

// The code a jump leads to, which nothing else leads to, put where the jump is; after a jump through a table, that of the values it does not have.
bool bring_nearer(Body& body) {
    std::vector<Ins>& code = body.code;
    std::vector<int> ways(static_cast<std::size_t>(body.labels), 0), last_way(ways);   // the jumps to each label, and where the last one is
    for (std::size_t i = 0; i < code.size(); ++i)
        if (code[i].op == Mop::Jump || code[i].op == Mop::JumpIf) {
            ++ways[static_cast<std::size_t>(code[i].label)];
            last_way[static_cast<std::size_t>(code[i].label)] = static_cast<int>(i);
        }
    const auto ends = [](const Ins& ins) { return ins.op == Mop::Jump || ins.op == Mop::Return || ins.op == Mop::JumpTable; };
    for (std::size_t i = 0; i < code.size(); ++i) {
        int label = -1;
        if (code[i].op == Mop::Jump && !code[i].stays) label = code[i].label;
        else if (code[i].op == Mop::JumpTable)
            for (std::size_t k = i; k-- > 0 && label < 0 && code[k].op != Mop::Label;)
                if (code[k].op == Mop::JumpIf) {
                    label = code[k].label;
                    if (last_way[static_cast<std::size_t>(label)] > static_cast<int>(i)) return false;
                }
        if (label < 0 || (code[i].op == Mop::Jump && ways[static_cast<std::size_t>(label)] > 1)) continue;
        const auto is_label = [&](const Ins& ins) { return ins.op == Mop::Label && ins.label == label; };
        std::size_t from = static_cast<std::size_t>(std::find_if(code.begin(), code.end(), is_label) - code.begin());
        while (from > 0 && code[from - 1].op == Mop::Label) --from;
        if (from <= i + 1 || !ends(code[from - 1])) continue;
        std::size_t to = from;
        while (to < code.size() && !ends(code[to]) && code[to].op != Mop::JumpIf) ++to;
        if (to == code.size() || code[to].op != Mop::Return) continue;
        std::rotate(code.begin() + static_cast<std::ptrdiff_t>(i) + 1, code.begin() + static_cast<std::ptrdiff_t>(from), code.begin() + static_cast<std::ptrdiff_t>(to) + 1);
        if (code[i].op == Mop::Jump) code.erase(code.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    return false;
}

// --- shorter forms ---

// A number written to memory and needed again at once -- written, pushed, or in AX: from AX, when that is free, or its low byte.
// The halves of a long are one number of their own: two longs share it, or it goes with two other stores.
void share_number(Body& body, const std::vector<int>& place) {
    std::vector<Ins>& code = body.code;
    const auto place_of = [&](const Operand& m) { return m.local >= 0 ? place[static_cast<std::size_t>(m.local)] : m.local; };
    const auto stores = [](const Ins& ins) { return ins.op == Mop::Mov && ins.a.is_memory() && ins.b.is_constant() && ins.size <= 2; };
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (!stores(code[i])) continue;
        const int size = code[i].size;
        const std::int32_t number = code[i].b.value;
        if (size == 1) {   // (a byte waits for the next one that the same number is stored in)
            const auto by_name = [](const Operand& m) { return !m.is_memory() || (!m.is_volatile && (m.base == kNoReg || m.base == BP) && m.index == kNoReg && m.segment == kNoReg); };
            const auto apart = [&](const Operand& m) {
                const Operand& at = code[i].a;
                if (!m.is_memory()) return true;
                return by_name(m) && by_name(at) && (place_of(m) != place_of(at) ? (m.local >= 0 || m.symbol != 0) && (at.local >= 0 || at.symbol != 0) : m.symbol != at.symbol || m.value > at.value || m.value + 2 <= at.value);
            };
            std::size_t k = i + 1;
            while (k < code.size() && code[k].op == Mop::Mov && !(stores(code[k]) && code[k].size == 1) && apart(code[k].a) && apart(code[k].b)) ++k;
            if (k > i + 1 && k < code.size() && stores(code[k]) && code[k].size == 1 && code[k].b.value == number)
                std::rotate(code.begin() + static_cast<std::ptrdiff_t>(i), code.begin() + static_cast<std::ptrdiff_t>(i) + 1, code.begin() + static_cast<std::ptrdiff_t>(k));
            if (k > i + 1 && k < code.size() && stores(code[k]) && code[k].size == 1 && code[k].b.value == number) {
                --i;   // (what came here is looked at in its turn)
                continue;
            }
        }
        const Operand ax = size == 1 ? in(AX, Operand::Part::Low) : in(AX);
        std::size_t last = i;
        bool in_place = false;   // the last use is the number in AX itself
        int halves = code[i].of_halves ? 1 : 0, others = 1 - halves;
        for (std::size_t k = i + 1; k < code.size() && !in_place; ++k) {
            const Ins& ins = code[k];
            const bool loads = size == 2 && ins.size == 2 && ins.a == ax &&
                               ((ins.op == Mop::Mov && ins.b.is_constant() && ins.b.value == number) || (ins.op == Mop::Xor && ins.b == ax && number == 0));
            if (loads) {
                last = k;
                in_place = true;
                ++others;
            } else if (ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return || touches(ins, AX)) break;
            else if ((stores(ins) && ins.size == size && ins.b.value == number) || (size == 2 && ins.op == Mop::Push && ins.a.is_constant() && ins.a.value == number)) {
                last = k;
                ++(ins.of_halves ? halves : others);
            }
        }
        if (last == i || (halves > 0 && halves < 4 && others < 2)) continue;
        if ((!in_place && is_wanted_after(code, last, AX)) || is_wanted_after(code, i, FLAGS) || (in_place && is_wanted_after(code, last, FLAGS))) continue;
        for (std::size_t k = i; k <= last; ++k) {
            if (stores(code[k]) && code[k].size == size && code[k].b.value == number) code[k].b = ax;
            else if (size == 2 && code[k].op == Mop::Push && code[k].a.is_constant() && code[k].a.value == number) code[k].a = ax;
        }
        if (in_place) code.erase(code.begin() + static_cast<std::ptrdiff_t>(last));
        std::size_t at = i;
        while (size == 2 && at > 0 && ((number == 0 && (code[at - 1].op == Mop::Mov || code[at - 1].op == Mop::Les)) || (code[at - 1].op == Mop::Mov && code[at - 1].a == in(ES))) && !touches(code[at - 1], AX)) --at;
        Ins first = number == 0 ? make(Mop::Xor, size, ax, ax) : make(Mop::Mov, size, ax, immediate(number));
        first.whole = size == 1;
        code.insert(code.begin() + static_cast<std::ptrdiff_t>(at), first);
        i = last + 1;
    }
}

// What a comparison or a number put in a register says of the register: the register instead of the same number after it.
void use_known_numbers(Body& body) {
    std::vector<Ins>& code = body.code;
    const auto word = [](const Operand& o) { return o.is_register() && !is_segment(o.reg) && o.part == Operand::Part::Word; };
    const auto equality = [](const Ins& ins) { return ins.op == Mop::JumpIf && (ins.condition == Condition::Equal || ins.condition == Condition::NotEqual); };
    // `cmp ax, 1` of a value nothing needs afterwards: `dec ax`
    {
        const Liveness live(code, body.labels, kFirstVirtual);
        for (std::size_t i = 0; i + 1 < code.size(); ++i) {
            Ins& ins = code[i];
            if (ins.op != Mop::Cmp || ins.size != 2 || !word(ins.a) || !ins.b.is_constant() || (ins.b.value != 1 && ins.b.value != -1) || !equality(code[i + 1])) continue;
            if (ins.of_variable) continue;
            if (live.after(i + 1, ins.a.reg) || live.after(i + 1, FLAGS)) continue;
            ins.op = ins.b.value == 1 ? Mop::Dec : Mop::Inc;
            ins.b = {};
        }
    }
    using Known = std::vector<std::pair<Reg, std::int32_t>>;
    Known known;
    const auto forget = [&](Reg r) { std::erase_if(known, [&](const auto& k) { return k.first == r; }); };
    const auto holds = [&](std::int32_t number) {
        const auto it = std::find_if(known.begin(), known.end(), [&](const auto& k) { return k.second == number; });
        return it == known.end() ? kNoReg : it->first;
    };
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins& ins = code[i];
        if (ins.op == Mop::Label || ins.op == Mop::Call || ins.op == Mop::CallThrough) {
            known.clear();
            continue;
        }
        if (ins.op == Mop::JumpIf && ins.condition == Condition::NotEqual && i > 0) {   // past it they were equal
            const Ins& before = code[i - 1];
            const bool nothing = (before.op == Mop::Or || before.op == Mop::Test) && before.a == before.b;
            // (a value just copied is tested as `or si,ax`, which says nothing of SI alone)
            const bool copied = nothing && i > 1 && code[i - 2].op == Mop::Mov && code[i - 2].a == before.a && word(code[i - 2].b);
            if (before.size == 2 && !copied && word(before.a) && (nothing || (before.op == Mop::Cmp && before.b.is_constant()))) known.emplace_back(before.a.reg, nothing ? 0 : before.b.value);
        }
        if (ins.op == Mop::JumpIf || ins.op == Mop::Jump) continue;
        if (ins.size == 2) {
            Operand* const number = ins.op == Mop::Push && ins.a.is_constant() ? &ins.a : (ins.op == Mop::Mov || ins.op == Mop::Cmp) && ins.a.is_memory() && ins.b.is_constant() ? &ins.b : nullptr;
            if (number)
                if (const Reg r = holds(number->value); r != kNoReg) *number = in(r);
        }
        if (ins.op == Mop::Sub && ins.size == 2 && word(ins.a) && ins.a == ins.b && std::ranges::find(known, std::pair{ins.a.reg, 0}) != known.end() && !is_wanted_after(code, i, FLAGS)) {
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(i--));   // (it is 0 already)
            continue;
        }
        for (const Reg r : effects_of(ins).writes) forget(r);
        if (ins.size == 2 && word(ins.a)) {
            if (ins.op == Mop::Mov && ins.b.is_constant()) known.emplace_back(ins.a.reg, ins.b.value);
            else if ((ins.op == Mop::Xor || ins.op == Mop::Sub) && ins.a == ins.b) known.emplace_back(ins.a.reg, 0);
        }
    }
}

// A word changed by a number that says something of one of its halves only: that half is changed.
void use_one_half(Ins& ins) {
    const bool adds = ins.op == Mop::Add && ins.b.is_constant() && (ins.b.value & 0xFF) == 0;   // (nothing is carried out of the low half)
    if (ins.size != 2 || (ins.op != Mop::And && ins.op != Mop::Or && ins.op != Mop::Xor && !adds) || !ins.b.is_constant() || ins.a.is_volatile) return;
    if (ins.a.is_register() ? !(kBytes & bit(ins.a.reg)) : !ins.a.is_memory()) return;
    const int nothing = ins.op == Mop::And ? 0xFF : 0, low = ins.b.value & 0xFF, high = (ins.b.value >> 8) & 0xFF;
    if ((low == nothing) == (high == nothing)) return;
    const bool upper = low == nothing;
    const int left = upper ? high : low;
    if (ins.a.is_register()) ins.a.part = upper ? Operand::Part::High : Operand::Part::Low;
    else if (upper) ins.a.value += 1;
    ins.size = 1;
    ins.b = immediate(static_cast<std::int8_t>(left));
    if (ins.op == Mop::And && left == 0 && ins.a.is_register()) {
        ins.op = Mop::Sub;
        ins.b = ins.a;
    }
}

bool addresses_with(const Ins& ins, Reg r) {
    const auto with = [r](const Operand& o) { return o.is_memory() && (o.base == r || o.index == r); };
    return with(ins.a) || with(ins.b);
}

bool live_before(const std::vector<Ins>& code, const Liveness& live, std::size_t at, Reg r) {
    const Effects e = effects_of(code[at]);
    if (std::find(e.reads.begin(), e.reads.end(), r) != e.reads.end()) return true;
    return std::find(e.writes.begin(), e.writes.end(), r) == e.writes.end() && live.after(at, r);
}

// A parameter goes into its register just before it is first used there; before an address made with it, one instruction earlier.
// What is in the frame already (`is_given`) is fetched where the function begins. Where only one of two ways wants the load it is on that one;
// where both do, on each, or before them when they meet again and no loop is on one of them.
class LateLoads {
public:
    LateLoads(Body& body, const std::vector<int>& place, bool favour_size) : body_(body), code_(body.code), place_(place), favour_size_(favour_size) {}

    void run() {
        std::size_t entries = 0;
        while (entries < code_.size() && code_[entries].at_entry) ++entries;
        for (std::size_t n = entries; n-- > 0;)
            if (!code_[n].is_given) sink(n);
        // several at one place: SI, DI and BX before the others
        for (auto one = code_.begin(); one != code_.end(); ++one) {
            if (!one->at_entry) continue;
            const auto end = std::find_if(one, code_.end(), [](const Ins& ins) { return !ins.at_entry; });
            std::stable_sort(one, end, [](const Ins& a, const Ins& b) { return a.is_given != b.is_given ? b.is_given : a.a.reg > b.a.reg; });
            one = end - 1;
        }
        if (!body_.load_order.empty()) dearest_first();
    }

private:
    // In front of the numbers that other variables start with, that of the dearest variable first.
    void dearest_first() {
        const auto turn = [&](const Ins& ins) {   // (those the function begins with: the last parameter first)
            const auto dear = std::ranges::find(body_.load_order, ins.a.reg) - body_.load_order.begin();
            return body_.at_start & bit(ins.a.reg) ? std::pair(0, -static_cast<std::ptrdiff_t>(ins.b.local)) : std::pair(1, dear);
        };
        for (std::size_t i = 1; i < code_.size(); ++i)
            for (std::size_t at = i; at > 0 && code_[at].at_entry; --at) {
                const Ins& before = code_[at - 1];
                const bool passes = (body_.at_start & bit(code_[at].a.reg)) && starts_variable(before) && !touches(before, code_[at].a.reg);
                if (before.at_entry ? turn(before) <= turn(code_[at]) : !passes) break;
                std::swap(code_[at - 1], code_[at]);
            }
    }

    static bool starts_variable(const Ins& ins) {
        if (ins.size != 2 || !ins.a.is_register() || is_segment(ins.a.reg)) return false;
        return ((ins.op == Mop::Xor || ins.op == Mop::Sub) && ins.a == ins.b) || (ins.op == Mop::Mov && !ins.at_entry && (ins.b.is_constant() || ins.b.is_register()));
    }
    static bool goes_away(const Ins& ins) { return ins.op == Mop::Jump || ins.op == Mop::Return || ins.op == Mop::JumpTable; }

    std::size_t place_of(int label) const {
        return static_cast<std::size_t>(std::find_if(code_.begin(), code_.end(), [&](const Ins& ins) { return ins.op == Mop::Label && ins.label == label; }) - code_.begin());
    }

    // Only the jump at `from` leads to the label at `at`.
    bool leads_alone(std::size_t from, std::size_t at) const {
        const int label = code_[at].label;
        const auto leads = [&](const Ins& ins) {
            return ((ins.op == Mop::Jump || ins.op == Mop::JumpIf) && ins.label == label) || std::find(ins.targets.begin(), ins.targets.end(), label) != ins.targets.end();
        };
        return at > from && at > 0 && goes_away(code_[at - 1]) && std::count_if(code_.begin(), code_.end(), leads) == 1;
    }

    // A loop begins at `from`, and the label at `at` comes after it.
    bool starts_loop(std::size_t from, std::size_t at) const {
        while (from < code_.size() && code_[from].at_entry) ++from;
        if (from >= at || code_[from].op != Mop::Label) return false;
        const int label = code_[from].label;
        return std::any_of(code_.begin() + static_cast<std::ptrdiff_t>(from), code_.begin() + static_cast<std::ptrdiff_t>(at),
                           [&](const Ins& ins) { return (ins.op == Mop::Jump || ins.op == Mop::JumpIf) && ins.label == label; });
    }

    // The jump at `at` leads to the test at the end of the loop that begins behind it.
    bool enters_loop(std::size_t at) const {
        if (code_[at].op != Mop::Jump || at + 1 >= code_.size() || code_[at + 1].op != Mop::Label) return false;
        return std::any_of(code_.begin() + static_cast<std::ptrdiff_t>(at) + 1, code_.end(), [&](const Ins& ins) { return (ins.op == Mop::Jump || ins.op == Mop::JumpIf) && ins.label == code_[at + 1].label; });
    }

    // `ins` writes where `load` reads: a parameter that is given another value, and has its place in memory for that one too.
    bool overwrites(const Ins& ins, const Ins& load) const {
        if (!load.b.is_memory() || load.b.local < 0 || !ins.a.is_memory() || ins.a.local < 0) return false;
        const auto at = [&](const Operand& m) { return place_[static_cast<std::size_t>(m.local)]; };
        return at(ins.a) == at(load.b) && effects_of(ins).writes_memory && ins.op != Mop::Push;
    }

    // What the jump at `from` leaves out, up to the label at `at`, has nothing to do with what `load` loads and is entered and left in no other way.
    bool goes_round(std::size_t from, std::size_t at, const Ins& load) const {
        const auto inside = [&](std::size_t i) { return i > from && i < at; };
        for (std::size_t i = 0; i < code_.size(); ++i) {
            const Ins& ins = code_[i];
            if (inside(i) && (touches(ins, load.a.reg) || overwrites(ins, load))) return false;
            const auto wrong = [&](int label) {
                const std::size_t to = place_of(label);
                return inside(i) ? !(inside(to) || to == at) : inside(to) || (to == at && i != from);
            };
            if ((ins.op == Mop::Jump || ins.op == Mop::JumpIf) && wrong(ins.label)) return false;
            if (std::any_of(ins.targets.begin(), ins.targets.end(), wrong)) return false;
        }
        return true;
    }

    // The load at `n`, wanted on both ways after `to`: after the last call before them, else where that part of the code begins.
    void before_branch(std::size_t n, std::size_t to) {
        const auto stays = [](const Ins& ins) {
            const bool cleans = ins.op == Mop::Add && ins.a.is_register() && ins.a.reg == SP;
            return ins.op == Mop::Label || ins.op == Mop::JumpIf || ins.op == Mop::Call || ins.op == Mop::CallThrough || cleans || ins.at_entry;
        };
        while (to > n && !stays(code_[to])) --to;
        std::rotate(code_.begin() + static_cast<std::ptrdiff_t>(n), code_.begin() + static_cast<std::ptrdiff_t>(n) + 1, code_.begin() + static_cast<std::ptrdiff_t>(to) + 1);
    }

    void put(std::size_t before, const Ins& ins) { code_.insert(code_.begin() + static_cast<std::ptrdiff_t>(before), ins); }

    // The load at `n`, further on.
    static bool clears(const Ins& ins) { return ins.op == Mop::Sub && ins.size == 2 && ins.a == ins.b; }

    void sink(std::size_t n) {
        const Reg r = code_[n].a.reg;
        const Liveness live(code_, body_.labels, kFirstVirtual);
        std::size_t to = n;
        while (to + 1 < code_.size()) {
            const Ins& next = code_[to + 1];
            if (next.op == Mop::Label || goes_away(next) || touches(next, r) || overwrites(next, code_[n])) break;
            if (next.op == Mop::JumpIf) {
                const std::size_t at = place_of(next.label);
                if (live.after(at, r)) {
                    if (at <= to) break;   // (back to the start of a loop)
                    if (live_before(code_, live, to + 2, r)) {
                        if (goes_round(to + 1, at, code_[n])) {
                            to = at;
                            continue;
                        }
                        if (!leads_alone(to + 1, at)) {
                            if (starts_loop(to + 2, at)) split(n, to + 1, at);
                            else before_branch(n, to);
                            return;
                        }
                        split(n, to + 1, at);
                        return;
                    }
                    if (!leads_alone(to + 1, at)) {
                        before_branch(n, to);
                        return;
                    }
                    to = at;
                    continue;
                }
            }
            ++to;
        }
        // (SI and DI, which calls keep, are loaded where the part of the code begins that uses them)
        if ((r == SI || r == DI) && (to + 1 >= code_.size() || (code_[to + 1].op != Mop::Label && !enters_loop(to + 1))))
            while (to > n && code_[to].op != Mop::Label && code_[to].op != Mop::JumpIf && (!code_[to].at_entry || !code_[to - 1].at_entry)) --to;
        // (not before the number the memory is multiplied by)
        const bool multiplied = to + 1 < code_.size() && (code_[to + 1].op == Mop::Imul || code_[to + 1].op == Mop::Mul);
        if (to > n && to + 1 < code_.size() && !multiplied && addresses_with(code_[to + 1], r) && (code_[to].op == Mop::Mov || clears(code_[to])) && !code_[to].at_entry) {
            if (clears(code_[to]) && to > n + 1 && code_[to - 1].op == Mop::Mov && code_[to - 1].a == in(ES)) --to;   // (the segment stays beside it)
            --to;
        }
        // before the numbers other variables start with, when it is used straight after them
        if (to + 1 < code_.size() && touches(code_[to + 1], r) && (!favour_size_ || r == SI || r == DI))
            while (to > n && starts_variable(code_[to])) --to;
        std::rotate(code_.begin() + static_cast<std::ptrdiff_t>(n), code_.begin() + static_cast<std::ptrdiff_t>(n) + 1, code_.begin() + static_cast<std::ptrdiff_t>(to) + 1);
    }

    // The load at `n` wanted on both ways of the jump at `jump`, which leads to the label at `at`: past a loop, if anything else leads there too.
    void split(std::size_t n, std::size_t jump, std::size_t at) {
        const Ins load = code_[n];
        if (leads_alone(jump, at)) {
            put(at + 1, load);
            sink(at + 1);
            put(jump + 1, load);
            sink(jump + 1);
        } else {   // jz there / loop: jnz on / load / jmp there / on: load / loop
            Ins on = make(Mop::Label, 0), away = make(Mop::Jump, 0);
            on.label = body_.labels++;
            away.label = code_[jump].label;
            code_[jump].condition = opposite(code_[jump].condition);
            code_[jump].label = on.label;
            put(jump + 1, load);
            put(jump + 2, away);
            put(jump + 3, on);
            put(jump + 4, load);
        }
        code_.erase(code_.begin() + static_cast<std::ptrdiff_t>(n));
    }

    Body& body_;
    std::vector<Ins>& code_;
    const std::vector<int>& place_;
    bool favour_size_;
};

// `p` stepped on and then `mov` through where it was: the other way round, without the displacement.
void step_after(Body& body) {
    std::vector<Ins>& code = body.code;
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        const Ins& step = code[i];
        const bool one = step.op == Mop::Inc || step.op == Mop::Dec;
        if (step.size != 2 || !step.a.is_register() || !(one || ((step.op == Mop::Add || step.op == Mop::Sub) && step.b.is_constant()))) continue;
        const Reg r = step.a.reg;
        if (!(kPointers & bit(r))) continue;
        const std::int32_t by = (one ? 1 : step.b.value) * (step.op == Mop::Inc || step.op == Mop::Add ? 1 : -1);
        for (std::size_t k = i + 1; k < code.size(); ++k) {
            Ins& next = code[k];
            if (next.op != Mop::Mov) break;
            Operand& m = next.a.is_memory() ? next.a : next.b;
            const Operand& other = next.a.is_memory() ? next.b : next.a;
            if (!m.is_memory() || m.base != r || m.index != kNoReg || m.local >= 0 || (other.is_register() && other.reg == r)) break;
            if (static_cast<std::int16_t>(m.value + by) < 0) break;
            m.value = static_cast<std::int16_t>(m.value + by);
            std::swap(code[k - 1], code[k]);
        }
    }
}

// Two registers made 0: the second one is, and the first gets its value.
void share_nothing(Body& body) {
    const auto clears = [](const Ins& ins) { return ins.op == Mop::Xor && ins.size == 2 && ins.a.is_register() && ins.a == ins.b; };
    for (std::size_t i = 0; i + 1 < body.code.size(); ++i) {
        Ins &one = body.code[i], &two = body.code[i + 1];
        if (!clears(one) || !clears(two) || one.a == two.a) continue;
        std::swap(one, two);
        two.op = Mop::Mov;
        two.b = one.a;
    }
}

// The flags are there already.
void drop_tests(Body& body) {
    // (asked again straight after the jump that asked it, as when one loop follows another)
    for (std::size_t i = 2; i < body.code.size(); ++i) {
        const Ins& before = body.code[i - 2];
        if (before.op == Mop::Cmp && body.code[i - 1].op == Mop::JumpIf && same_instruction(before, body.code[i]) && !before.a.is_volatile && !before.b.is_volatile) body.code[i].op = Mop::Nothing;
    }
    std::erase_if(body.code, [](const Ins& ins) { return ins.op == Mop::Nothing; });
    const Liveness live(body.code, body.labels, kFirstVirtual);
    for (std::size_t i = 1; i + 1 < body.code.size(); ++i) {
        const Ins& before = body.code[i - 1];
        Ins& next = body.code[i + 1];
        Ins& ins = body.code[i];
        const bool memory = ins.op == Mop::Cmp && ins.a.is_memory() && !ins.a.is_volatile && ins.b.is_constant() && ins.b.value == 0;
        if (!memory && (ins.op != Mop::Or || ins.a != ins.b || !ins.a.is_register())) continue;
        if (before.a != ins.a || before.size != ins.size) continue;
        if (before.op != Mop::Dec && before.op != Mop::Inc && before.op != Mop::Add && before.op != Mop::Sub && before.op != Mop::And) continue;
        if (before.op == Mop::And) ins.op = Mop::Nothing;   // (it leaves the flags the same)
        else if (next.op == Mop::JumpIf && (next.condition == Condition::Equal || next.condition == Condition::NotEqual) && !live.after(i + 1, FLAGS)) ins.op = Mop::Nothing;
        else if ((before.op == Mop::Dec || before.op == Mop::Inc) && next.op == Mop::JumpIf && (next.condition == Condition::Less || next.condition == Condition::GreaterEqual) && !live.after(i + 1, FLAGS)) {
            ins.op = Mop::Nothing;   // (the sign alone: these say whether it went over)
            next.condition = next.condition == Condition::Less ? Condition::Sign : Condition::NoSign;
        }
    }
    std::erase_if(body.code, [](const Ins& ins) { return ins.op == Mop::Nothing; });
}

// `add reg, 2` is two of `inc reg`: shorter, or as long.
void step_twice(Body& body) {
    const Liveness live(body.code, body.labels, kFirstVirtual);
    std::vector<Ins> out;
    out.reserve(body.code.size());
    for (std::size_t i = 0; i < body.code.size(); ++i) {
        Ins& ins = body.code[i];
        const bool steps = !ins.at_once && (ins.op == Mop::Add || ins.op == Mop::Sub) && ins.size == 2 && ins.a.is_register() && ins.a.reg != SP && ins.b.is_constant() && ins.b.value == 2;
        const bool only_zero = i + 1 < body.code.size() && body.code[i + 1].op == Mop::JumpIf &&
                               (body.code[i + 1].condition == Condition::Equal || body.code[i + 1].condition == Condition::NotEqual) && !live.after(i + 1, FLAGS);
        if (steps && (!live.after(i, FLAGS) || only_zero)) {
            ins.op = ins.op == Mop::Add ? Mop::Inc : Mop::Dec;
            ins.b = {};
            out.push_back(ins);
        }
        out.push_back(std::move(ins));
    }
    body.code = std::move(out);
}

// A register that is a copy of another one and has a number added to it: the address made from the other one (`lea si,[bx+5]`).
void address_from_original(Body& body) {
    std::vector<Ins>& code = body.code;
    const Liveness live(code, body.labels, kFirstVirtual);
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {   // `mov si,bx; dec si`
        const Ins& copy = code[i];
        Ins& step = code[i + 1];
        const bool one = step.op == Mop::Inc || step.op == Mop::Dec;
        if (copy.op != Mop::Mov || copy.size != 2 || !copy.a.is_register() || !copy.b.is_register() || copy.b.reg != BX || (copy.a.reg != SI && copy.a.reg != DI)) continue;
        if (step.size != 2 || step.a != copy.a || !(one || ((step.op == Mop::Add || step.op == Mop::Sub) && step.b.is_constant())) || live.after(i + 1, FLAGS)) continue;
        const std::int32_t by = one ? 1 : step.b.value;
        Operand address;
        address.kind = Operand::Kind::Memory;
        address.base = BX;
        address.value = step.op == Mop::Inc || step.op == Mop::Add ? by : -by;
        step = make(Mop::Lea, 2, copy.a, address);
        code[i].op = Mop::Nothing;
        ++i;
    }
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins& ins = code[i];
        if (ins.op != Mop::Lea || !ins.a.is_register() || ins.a.reg != ins.b.base || ins.b.index != kNoReg || ins.b.symbol != 0 || ins.b.local >= 0 || ins.b.base == BP) continue;
        const Reg r = ins.a.reg;
        for (std::size_t k = i; k-- > 0;) {
            const Ins& before = code[k];
            if (before.op == Mop::Label || before.op == Mop::Jump || before.op == Mop::JumpIf || before.op == Mop::Call || before.op == Mop::CallThrough) break;
            if (before.op == Mop::Mov && before.size == 2 && before.a == in(r) && before.b.is_register() && (kPointers & bit(before.b.reg))) {
                const Reg from = before.b.reg;
                const bool changed = std::any_of(code.begin() + static_cast<std::ptrdiff_t>(k) + 1, code.begin() + static_cast<std::ptrdiff_t>(i), [&](const Ins& x) {
                    const Registers written = effects_of(x).writes;
                    return std::find(written.begin(), written.end(), from) != written.end();
                });
                if (!changed) {
                    ins.b.base = from;
                    code[k].op = Mop::Nothing;
                }
                break;
            }
            if (touches(before, r)) break;
        }
    }
    std::erase_if(code, [](const Ins& ins) { return ins.op == Mop::Nothing; });
}

// Forms of two instructions beside each other.
void join_two(Body& body) {
    std::vector<Ins>& code = body.code;
    const Liveness live(code, body.labels, kFirstVirtual);
    const auto word_register = [](const Operand& o) { return o.is_register() && !is_segment(o.reg) && o.part == Operand::Part::Word; };
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        Ins &one = code[i], &two = code[i + 1];
        if (one.op != Mop::Mov || one.size != 2 || !word_register(one.a)) continue;
        if (word_register(one.b)) {
            if (two.op == Mop::Or && two.a == one.a && two.b == one.a) two.b = one.b;   // `or si, ax` after `mov si, ax`
            // `mov ax, dx` / `mov [x], ax`: `mov [x], dx`
            if (two.op == Mop::Mov && two.size == 2 && two.a.is_memory() && two.b == one.a && two.a.base != one.a.reg && two.a.index != one.a.reg && !live.after(i + 1, one.a.reg)) {
                two.b = one.b;
                one.op = Mop::Nothing;
            }
            continue;
        }
        // a number of 4 bytes whose high word is its sign
        if (one.a.reg == AX && one.b.is_constant() && one.b.value != 0 && two.size == 2 && two.a.is_register() && two.a.reg == DX) {
            const bool nothing = (two.op == Mop::Xor || two.op == Mop::Sub) && two.a == two.b, number = two.op == Mop::Mov && two.b.is_constant();
            const std::int32_t high = nothing ? 0 : two.b.value;
            if ((nothing || number) && static_cast<std::int16_t>(high) == (static_cast<std::int16_t>(one.b.value) < 0 ? -1 : 0) && !(nothing && live.after(i + 1, FLAGS))) two = make(Mop::Cwd, 2);
        }
        // a far pointer: `les` when something is read through it first
        if (one.a.reg == BX && one.b.is_memory() && one.b.local >= 0 && two.op == Mop::Mov && two.a.is_register() && two.a.reg == ES && i + 2 < code.size()) {
            Operand high = one.b;
            high.value += 2;
            const Ins& next = code[i + 2];
            const bool stores = next.op == Mop::Mov && next.a.is_memory();
            if (two.b == high && !stores && (next.a.segment == ES || next.b.segment == ES)) {
                one.op = Mop::Les;
                two.op = Mop::Nothing;
            }
        }
    }
    std::erase_if(code, [](const Ins& ins) { return ins.op == Mop::Nothing; });
}

// `mov bx,ax; mov es,dx`, for memory that is only compared with a number: the segment first.
void segment_before_compare(std::vector<Ins>& code) {
    for (std::size_t i = 0; i + 2 < code.size(); ++i) {
        const Ins &offset = code[i], &segment = code[i + 1], &use = code[i + 2];
        if (offset.op == Mop::Mov && offset.size == 2 && offset.a == in(BX) && offset.b == in(AX) && segment.op == Mop::Mov && segment.a == in(ES) && segment.b == in(DX) &&
            use.op == Mop::Cmp && use.a.is_memory() && use.a.segment == ES && use.b.is_constant())
            std::swap(code[i], code[i + 1]);
    }
}

void choose_forms(Body& body, bool joins) {
    std::vector<Ins>& code = body.code;
    segment_before_compare(code);
    // (both halves of a long changed by numbers stay words: the two are joined)
    std::vector<bool> is_half(code.size(), false);
    for (std::size_t i = 0; joins && i + 1 < code.size(); ++i) {
        const Ins &x = code[i], &y = code[i + 1];
        const bool alike = x.op == y.op && x.size == 2 && y.size == 2 && x.a.kind == y.a.kind && x.b.is_constant() && y.b.is_constant();
        if (alike && (x.op == Mop::And || x.op == Mop::Or || x.op == Mop::Xor)) is_half[i] = is_half[i + 1] = true;
    }
    const Liveness live(code, body.labels, kFirstVirtual);
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins& ins = code[i];
        const bool flags_wanted = live.after(i, FLAGS);
        if (ins.op == Mop::Shl && ins.a.is_register() && ins.b.is_constant() && ins.b.value == 1 && !flags_wanted) {
            ins.op = Mop::Add;
            ins.b = ins.a;
        }
        if (ins.op == Mop::Mov && ins.exchanges && ins.a.is_register() && ins.b.is_register() && !live.after(i, ins.b.reg)) {   // (a number the register held may be used behind the jump)
            ins.op = Mop::Xchg;
            std::swap(ins.a, ins.b);
        }
        // a register made a number more of itself by an address: an addition
        if (!flags_wanted && ins.op == Mop::Lea && ins.a.is_register() && ins.a.reg == ins.b.base && ins.b.index == kNoReg && ins.b.symbol == 0 && ins.b.local < 0 &&
            ins.b.base != BP && ins.b.value != 0) {
            const std::int32_t by = static_cast<std::int16_t>(ins.b.value);
            ins.op = by == 1 ? Mop::Inc : by == -1 ? Mop::Dec : Mop::Add;
            ins.b = by == 1 || by == -1 ? Operand{} : immediate(by);
        }
        const bool sign_alike = ins.op == Mop::And && ins.size == 2 && ins.a.is_register() && ins.b.is_constant() && !live.after(i, ins.a.reg) &&
                                ((ins.b.value & 0xFF80) == 0 || (ins.b.value & 0xFF) == 0);
        if (flags_wanted && sign_alike && (kBytes & bit(ins.a.reg))) {   // only its flags are asked for, and half of it gives the same
            const bool high = (ins.b.value & 0xFF) == 0;
            ins.size = 1;
            ins.a.part = high ? Operand::Part::High : Operand::Part::Low;
            ins.b = immediate(static_cast<std::int8_t>(high ? ins.b.value >> 8 : ins.b.value));
        }
        if (!flags_wanted && !is_half[i]) use_one_half(ins);
        if (ins.op == Mop::Test && ins.size == 2 && ins.a.is_register() && (kBytes & bit(ins.a.reg)) && ins.b.is_constant()) {
            const auto v = static_cast<std::uint32_t>(ins.b.value) & 0xFFFF;
            const bool high = (v & 0xFF) == 0;
            // (the sign is not the same in the low half of a word)
            const bool zero_alone = i + 1 < code.size() && code[i + 1].op == Mop::JumpIf && (code[i + 1].condition == Condition::Equal || code[i + 1].condition == Condition::NotEqual) && !live.after(i + 1, FLAGS);
            if (v < 0x80 || (v < 0x100 && zero_alone) || high) {
                ins.size = 1;
                ins.a.part = high ? Operand::Part::High : Operand::Part::Low;
                ins.b = immediate(static_cast<std::int8_t>(high ? v >> 8 : v));
            }
        }
        if (i + 1 < code.size() && ins.op == Mop::Mov && ins.size == 2 && ins.a.is_register() && !is_segment(ins.a.reg) && ins.b.is_register() &&
            (kPointers & bit(ins.b.reg))) {
            Ins& next = code[i + 1];
            const bool adds = next.op == Mop::Add || next.op == Mop::Sub, steps = next.op == Mop::Inc || next.op == Mop::Dec;
            if (next.size == 2 && next.a == ins.a && (steps || (adds && next.b.is_immediate() && !next.b.of_segment)) && !live.after(i + 1, FLAGS)) {
                Operand from;
                from.kind = Operand::Kind::Memory;
                from.base = ins.b.reg;
                from.symbol = adds ? next.b.symbol : 0;
                if (next.op == Mop::Sub && from.symbol != 0) continue;
                from.value = steps ? (next.op == Mop::Inc ? 1 : -1) : next.op == Mop::Add ? next.b.value : -next.b.value;
                next.op = Mop::Lea;
                next.b = from;
                ins.op = Mop::Nothing;
            }
        }
    }
    std::erase_if(code, [](const Ins& ins) { return ins.op == Mop::Nothing; });
    step_twice(body);
    // a result is put aside when its register is needed, not before
    for (std::size_t i = 0; i + 2 < code.size(); ++i) {
        const Ins& ins = code[i];
        if (ins.op != Mop::Mov || !ins.lazy || !ins.a.is_register() || code[i + 1].op != Mop::Push || (code[i + 2].op != Mop::Call && code[i + 2].op != Mop::Push)) continue;
        const Effects e = effects_of(code[i + 1]);
        if (std::find(e.reads.begin(), e.reads.end(), ins.a.reg) != e.reads.end()) continue;
        std::swap(code[i], code[i + 1]);
    }
}


Operand from_bp(std::int32_t at) {
    Operand o;
    o.kind = Operand::Kind::Memory;
    o.base = BP;
    o.value = at;
    return o;
}

// What the caller takes off the stack: left to the function's end when that is next, and `mov sp, bp` where that says the same.
void clean_stack(std::vector<Ins>& code, bool only_mark, bool by_frame) {
    int pushed = 0;
    std::map<int, int> at_label;   // what is on the stack where the jumps to a label are
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins& ins = code[i];
        if (ins.op == Mop::Jump || ins.op == Mop::JumpIf) at_label.emplace(ins.label, pushed);
        for (const int t : ins.targets) at_label.emplace(t, pushed);
        if (ins.op == Mop::Label && i > 0 && (code[i - 1].op == Mop::Jump || code[i - 1].op == Mop::Return || code[i - 1].op == Mop::JumpTable))
            if (const auto known = at_label.find(ins.label); known != at_label.end()) pushed = known->second;
        if (ins.op == Mop::Push) pushed += 2;
        if (ins.op == Mop::Pop) pushed -= 2;
        if (ins.op == Mop::Call || ins.op == Mop::CallThrough) pushed -= ins.pops;
        if (ins.op != Mop::Add || !ins.a.is_register() || ins.a.reg != SP) continue;
        pushed -= ins.b.value;
        if (pushed != 0 || !by_frame) continue;
        const auto keeps_on = [](const Ins& next) {
            return next.op != Mop::Push && next.op != Mop::Pop && next.op != Mop::Call && next.op != Mop::CallThrough && next.op != Mop::Jump && next.op != Mop::JumpIf &&
                   next.op != Mop::JumpTable && next.op != Mop::Return;
        };
        std::size_t k = i + 1;
        while (k < code.size() && keeps_on(code[k])) ++k;
        if (k + 1 == code.size() && code[k].op == Mop::Return) ins.op = Mop::Nothing;
        else if (!only_mark) ins = make(Mop::Mov, 2, in(SP), in(BP));
    }
    std::erase_if(code, [](const Ins& ins) { return ins.op == Mop::Nothing; });
}

// The bytes a stretch of code comes to; none for one with jumps, whose places are not known.
std::optional<std::size_t> length_of(std::span<const Ins> code, int processor) {
    std::vector<Ins> alone(code.begin(), code.end());
    for (Ins& ins : alone) {
        if (ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable) return std::nullopt;
        for (Operand* o : {&ins.a, &ins.b})
            if (o->is_memory() && o->local >= 0) *o = from_bp(-2);   // (a byte's distance, as most are)
    }
    return encode(alone, 0, processor).bytes.size();
}

// The bytes a way out may take, with what is done just before it, and still be there in each place it is needed when speed is wanted.
constexpr std::size_t kShortEnd = 6;

// A jump to a few instructions and the function's end: those instead of the jump.
void end_at_once(Body& body, std::size_t way_out, int processor) {
    std::vector<Ins>& code = body.code;
    if (way_out > kShortEnd) return;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (code[i].op != Mop::Jump || code[i].stays) continue;
        const auto label = std::find_if(code.begin(), code.end(), [&](const Ins& ins) { return ins.op == Mop::Label && ins.label == code[i].label; });
        const auto from = std::find_if(label, code.end(), [](const Ins& ins) { return ins.op != Mop::Label; });
        const auto end = std::find_if(from, code.end(), [](const Ins& ins) { return ins.op == Mop::Return || ins.op == Mop::Label; });
        if (end == code.end() || end->op != Mop::Return) continue;
        const std::vector<Ins> tail(from, end + 1);
        const auto length = length_of(std::span(tail).first(tail.size() - 1), processor);
        if (!length || *length + way_out > kShortEnd) continue;
        code[i] = tail.front();
        code.insert(code.begin() + static_cast<std::ptrdiff_t>(i) + 1, tail.begin() + 1, tail.end());
    }
}

// Whether every way to a label does the same just before it.
bool all_alike(const std::vector<Ins>& code, int label) {
    const Ins* first = nullptr;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (std::find(code[i].targets.begin(), code[i].targets.end(), label) != code[i].targets.end()) return false;
        if (code[i].op == Mop::JumpIf && code[i].label == label) return false;
        if ((code[i].op != Mop::Jump && code[i].op != Mop::Label) || code[i].label != label) continue;
        if (i == 0) return false;
        if (code[i].op == Mop::Label && (code[i - 1].op == Mop::Jump || code[i - 1].op == Mop::Return)) continue;
        if (first && !same_instruction(*first, code[i - 1])) return false;
        first = &code[i - 1];
    }
    return true;
}

// A jump to the function's end, when that is as short as the jump: the end itself. `only_alike`: just where all the ways to it end alike.
void return_at_once(std::vector<Ins>& code, bool only_alike) {
    for (Ins& ins : code) {
        if (ins.op != Mop::Jump || (only_alike && !all_alike(code, ins.label))) continue;
        auto to = std::find_if(code.begin(), code.end(), [&](const Ins& label) { return label.op == Mop::Label && label.label == ins.label; });
        while (to != code.end() && to->op == Mop::Label) ++to;
        if (to != code.end() && to->op == Mop::Return) ins = Ins(*to);
    }
}

// A test that leads to an end with nothing left to do leads to the next end, when that is the same: code goes on with what is between.
void skip_to_end(Body& body) {
    std::vector<Ins>& code = body.code;
    for (std::size_t i = 1; i + 1 < code.size(); ++i) {
        if (code[i].op != Mop::Return || code[i + 1].op != Mop::Label) continue;
        std::size_t test = i - 1;
        while (test > 0 && code[test].op == Mop::Label) --test;
        if (code[test].op != Mop::JumpIf || code[test].label != code[i + 1].label) continue;
        std::size_t end = i + 1;
        while (end < code.size() && code[end].op != Mop::Return && code[end].op != Mop::Jump && code[end].op != Mop::JumpIf && code[end].op != Mop::JumpTable) ++end;
        if (end == code.size() || !same_instruction(code[i], code[end])) continue;
        Ins here = make(Mop::Label);
        here.label = body.labels++;
        code[test].condition = opposite(code[test].condition);
        code[test].label = here.label;
        std::vector<Ins> labels(code.begin() + static_cast<std::ptrdiff_t>(test) + 1, code.begin() + static_cast<std::ptrdiff_t>(i));
        labels.push_back(here);
        code.insert(code.begin() + static_cast<std::ptrdiff_t>(end), labels.begin(), labels.end());
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(test) + 1, code.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        i = test;
    }
}

// `sub ah,ah` beside `mov al,[bp+6]`: it is not there while the half is still 0, and it stands in front only where the instruction before gives the
// register the memory is reached through, which that is slow to use at once.
void place_clears(std::vector<Ins>& code) {
    const auto clears = [](const Ins& ins) {
        return ins.op == Mop::Sub && ins.size == 1 && ins.a.is_register() && ins.a.part == Operand::Part::High && ins.b.is_register() && ins.b.reg == ins.a.reg && ins.b.part == Operand::Part::High;
    };
    const auto low_only = [](const Ins& ins) {
        const bool simple = ins.op == Mop::Mov || ins.op == Mop::Add || ins.op == Mop::Sub || ins.op == Mop::And || ins.op == Mop::Or || ins.op == Mop::Xor;
        return simple && ins.size == 1 && ins.a.is_register() && ins.a.part == Operand::Part::Low;
    };
    RegSet zero = 0;
    std::vector<Ins> kept;
    kept.reserve(code.size());
    for (Ins& ins : code) {
        if (clears(ins)) {
            if (zero & bit(ins.a.reg)) continue;
            zero |= bit(ins.a.reg);
        } else if (ins.op == Mop::Label) zero = 0;
        else if (!low_only(ins))
            for (const Reg r : effects_of(ins).writes)
                if (r < kFirstVirtual) zero &= static_cast<RegSet>(~bit(r));
        kept.push_back(std::move(ins));
    }
    code = std::move(kept);
    for (std::size_t i = 1; i + 1 < code.size(); ++i) {
        const Ins& load = code[i + 1];
        const auto uses = [&](const Operand& o) { return o.reg == code[i].a.reg || o.base == code[i].a.reg; };
        if (clears(code[i]) && (load.op == Mop::Mov || load.op == Mop::Les) && load.a.is_register() && load.size == 2 && !uses(load.a) && !uses(load.b)) {
            std::swap(code[i], code[i + 1]);
            continue;
        }
        if (!clears(code[i]) || load.op != Mop::Mov || !low_only(load) || load.a.reg != code[i].a.reg || !load.b.is_memory() || load.b.base == kNoReg) continue;
        const Registers given = effects_of(code[i - 1]).writes;
        const auto gives = [&](Reg r) { return r != kNoReg && std::ranges::find(given, r) != given.end(); };
        if (load.b.index != kNoReg || code[i - 1].op == Mop::Enter || (!gives(load.b.base) && !gives(load.b.index))) std::swap(code[i], code[i + 1]);
    }
}

// What is done last on two ways that meet, when it is the same: there once, where they meet.
void share_tails(Body& body) {
    std::vector<Ins>& code = body.code;
    const auto stops = [](const Ins& ins) { return ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return; };
    for (std::size_t from = 0; from < code.size(); ++from) {
        if (code[from].op != Mop::Jump) continue;
        std::size_t to = from + 1;
        while (to < code.size() && !(code[to].op == Mop::Label && code[to].label == code[from].label)) ++to;
        if (to == code.size()) continue;
        while (code[to - 1].op == Mop::Label) --to;
        std::size_t n = 0;
        while (n < from && to - n > from + 1 && !stops(code[from - 1 - n]) && same_instruction(code[from - 1 - n], code[to - 1 - n])) ++n;
        if (n == 0) continue;
        Ins here = make(Mop::Label);
        here.label = code[from].label = body.labels++;
        const auto at = [&](std::size_t k) { return code.begin() + static_cast<std::ptrdiff_t>(k); };
        code.insert(at(to - n), here);
        code.erase(at(from - n), at(from));
        from -= n;
    }
    for (int n = 0; n < 4 && shorten_jumps(body); ++n) {}
}

// The most ends a function has: with more, those before the last ones jump to the last.
constexpr std::ptrdiff_t kMostEnds = 6;

void keep_last_ends(Body& body) {
    std::vector<Ins>& code = body.code;
    const auto is_return = [](const Ins& ins) { return ins.op == Mop::Return; };
    std::ptrdiff_t over = std::count_if(code.begin(), code.end(), is_return) - kMostEnds;
    if (over <= 0) return;
    Ins to = make(Mop::Jump), here = make(Mop::Label);
    to.label = here.label = body.labels++;
    code.insert(std::find_if(code.rbegin(), code.rend(), is_return).base() - 1, here);
    for (Ins& ins : code)
        if (over > 0 && is_return(ins)) {
            ins = to;
            --over;
        }
}

// Two ends of the function that do the same: there once. The last end keeps it when it is one of them, else the first.
void share_ends(Body& body, const Function& f, std::size_t way_out) {
    std::vector<Ins>& code = body.code;
    const auto same = [&](std::size_t a, std::size_t b) {
        std::size_t n = 0;
        while (n < a && n < b && a - n > 0 && b - n > a) {
            const Ins &x = code[a - 1 - n], &y = code[b - 1 - n];
            if (x.op == Mop::Label || x.op == Mop::Jump || x.op == Mop::JumpIf || x.op == Mop::JumpTable || x.op == Mop::Return || !same_instruction(x, y)) break;
            ++n;
        }
        return n;
    };
    // (one that comes straight before the other is gone through)
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        if (code[i].op != Mop::Return || code[i + 1].op != Mop::Label) continue;
        const auto end = std::find_if(code.begin() + static_cast<std::ptrdiff_t>(i) + 1, code.end(), [](const Ins& ins) { return ins.op == Mop::Return; });
        if (end == code.end() || !same_instruction(*end, code[i])) continue;
        const auto b = static_cast<std::size_t>(end - code.begin());
        const std::size_t n = same(i, b);
        if (code[b - n - 1].op != Mop::Label || !std::all_of(code.begin() + static_cast<std::ptrdiff_t>(i) + 1, code.begin() + static_cast<std::ptrdiff_t>(b - n), [](const Ins& ins) { return ins.op == Mop::Label; })) continue;
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(i - n), code.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        i -= n;
    }
    for (bool again = true; again;) {
        again = false;
        std::vector<std::size_t> ends;
        for (std::size_t i = 0; i < code.size(); ++i)
            if (code[i].op == Mop::Return) ends.push_back(i);
        for (std::size_t one = 0; one < ends.size() && !again; ++one)
            for (std::size_t two = ends.size(); two-- > one + 1 && !again;) {
                const std::size_t a = ends[one], b = ends[two], n = same(a, b);
                if (n == 0 || !same_instruction(code[a], code[b])) continue;
                const auto length = length_of(std::span(code).subspan(b - n, n), f.processor);
                const bool last = b + 1 == code.size();
                // (a short one that the function's last end does too stays everywhere)
                const bool like_last = last || (ends.back() + 1 == code.size() && same(a, ends.back()) >= n);
                if (!length || (f.favour_size ? like_last && *length + way_out <= 3 : *length < 3 && *length + way_out <= kShortEnd)) continue;
                const std::size_t kept = last ? b : a, gone = last ? a : b;
                const int label = body.labels++;
                Ins to = make(Mop::Jump), here = make(Mop::Label);
                to.label = here.label = label;
                const auto at = [&](std::size_t k) { return code.begin() + static_cast<std::ptrdiff_t>(k); };
                const auto drop = [&] {
                    code.erase(at(gone - n), at(gone + 1));
                    code.insert(at(gone - n), to);
                };
                if (kept > gone) {
                    code.insert(at(kept - n), here);
                    drop();
                } else {
                    drop();
                    code.insert(at(kept - n), here);
                }
                again = true;
            }
    }
    for (int n = 0; n < 4 && shorten_jumps(body); ++n) {}
}

}  // namespace

void tidy(Body& body, const LocalFacts& locals, bool favour_size, bool joins) {
    for (int round = 0; round < 10; ++round) {
        bool again = shorten_jumps(body);
        again = use_values_at_hand(body, locals) || again;
        again = drop_unread(body, locals) || again;
        if (!again) break;
    }
    for (int n = 0; n < body.labels && bring_nearer(body); ++n) shorten_jumps(body);
    step_after(body);
    drop_tests(body);
    use_known_numbers(body);
    share_number(body, locals.place);
    share_nothing(body);
    LateLoads(body, locals.place, favour_size).run();
    join_two(body);
    address_from_original(body);
    choose_forms(body, joins);
}

std::vector<int> uses_in_memory(const Body& body, std::size_t locals) {
    std::vector<int> weight(body.code.size(), 1);
    std::vector<std::size_t> at(static_cast<std::size_t>(body.labels), 0);
    for (std::size_t i = 0; i < body.code.size(); ++i) {
        const Ins& ins = body.code[i];
        if (ins.op == Mop::Label) at[static_cast<std::size_t>(ins.label)] = i + 1;
        const std::size_t to = ins.op == Mop::Jump || ins.op == Mop::JumpIf ? at[static_cast<std::size_t>(ins.label)] : 0;
        if (to == 0) continue;
        for (std::size_t k = to; k <= i; ++k) weight[k] = std::min(weight[k] * 4, 256);
    }
    std::vector<int> out(locals, 0);
    for (std::size_t i = 0; i < body.code.size(); ++i)
        for (const Operand* o : {&body.code[i].a, &body.code[i].b})
            if (o->is_memory() && o->local >= 0) out[static_cast<std::size_t>(o->local)] += weight[i];
    return out;
}

// Where each variable is that the function was given: the one register or the one place in the frame of all that hold its values.
static std::vector<MachineCode::Home> homes_of(const Body& body, const std::vector<Local>& locals, const std::vector<std::int32_t>& places, const std::vector<int>& used, bool has_frame) {
    using Home = MachineCode::Home;
    struct Found {
        Home home;
        bool is_one = true;
    };
    std::vector<Found> found;
    const auto is_at = [&](int variable, const Home& h) {
        Found& f = found[static_cast<std::size_t>(variable)];
        if (f.home.kind == Home::Kind::Nowhere) f.home = h;
        else if (f.home != h) f.is_one = false;
    };
    for (const Local& l : locals)
        if (l.variable >= static_cast<int>(found.size())) found.resize(static_cast<std::size_t>(l.variable) + 1);
    for (std::size_t i = 0; i < locals.size(); ++i) {
        const Local& l = locals[i];
        if (l.variable < 0) continue;
        const std::size_t home = l.home >= 0 ? static_cast<std::size_t>(l.home) : i;
        const RegSet registers = i < body.in_registers.size() ? body.in_registers[i] : RegSet{0};
        if (registers != 0) {
            if (std::has_single_bit(registers)) is_at(l.variable, {Home::Kind::Register, std::countr_zero(registers)});
            else found[static_cast<std::size_t>(l.variable)].is_one = false;
        } else if (has_frame && (used[home] > 0 || (l.parameter && l.passed < 0))) {
            is_at(l.variable, {Home::Kind::Frame, places[home]});
        }
    }
    std::vector<Home> homes;
    for (const Found& f : found) homes.push_back(f.is_one ? f.home : Home{});
    return homes;
}

void finish(Body& body, const Function& f, const std::vector<Local>& locals) {
    std::vector<Ins>& code = body.code;
    // (what arrives in registers is pushed where the function begins, not stored)
    std::erase_if(code, [](const Ins& ins) { return ins.stores_argument; });
    // (a word that comes in AX and is copied has its place in the frame too when there is one for other variables; with /Gw it goes by way of that)
    const bool has_variables = std::any_of(code.begin(), code.end(), [&](const Ins& ins) {
        return std::ranges::any_of(std::array{&ins.a, &ins.b}, [&](const Operand* o) {
            return o->is_memory() && o->local >= 0 && !locals[static_cast<std::size_t>(o->local)].parameter;
        });
    });
    std::optional<std::size_t> pushed_too;
    if (f.keeps_frame || has_variables) {
        const auto comes = std::find_if(locals.begin(), locals.end(), [](const Local& l) { return l.passed == AX && l.size == 2; });
        const auto copy = std::find_if(code.begin(), code.end(), [](const Ins& ins) { return ins.op != Mop::Nothing; });
        if (comes != locals.end() && copy != code.end() && copy->op == Mop::Mov && copy->size == 2 && (copy->a == in(DX) || copy->a == in(CX)) && copy->b == in(AX)) {
            pushed_too = static_cast<std::size_t>(comes - locals.begin());
            if (f.keeps_frame) {
                copy->b = Operand{};
                copy->b.kind = Operand::Kind::Memory;
                copy->b.local = static_cast<int>(*pushed_too);
                copy->b.base = BP;
            }
        }
    }
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {   // (the low word of a long goes into its register after it is pushed)
        const Ins &copied = code[i], &pushed = code[i + 1];
        if (copied.of_long && copied.b == in(AX) && copied.a.is_register() && pushed.op == Mop::Push && pushed.a == in(AX)) std::swap(code[i], code[i + 1]);
    }
    RegSet kept = 0;
    const auto home_of = [&](int local) {
        const int home = locals[static_cast<std::size_t>(local)].home;
        return static_cast<std::size_t>(home >= 0 ? home : local);
    };
    // whether the word above the first one of a local is reached
    const auto above_reached = [&](std::size_t local) {
        return std::any_of(code.begin(), code.end(), [&](const Ins& ins) {
            const auto reaches = [&](const Operand& o) {
                return o.is_memory() && o.local >= 0 && home_of(o.local) == local && (o.value >= 2 || ins.op == Mop::Lea || ins.op == Mop::Les || ins.op == Mop::CallThrough);
            };
            return reaches(ins.a) || reaches(ins.b) || (ins.code && std::ranges::any_of(ins.code->in_frame, [&](const InlineCode::InFrame& o) { return home_of(o.local) == local; }));
        });
    };
    std::vector<int> used(locals.size(), 0);
    for (const Ins& ins : code) {
        for (const Reg r : effects_of(ins).writes)
            if (r == SI || r == DI) kept |= bit(r);
        for (const Operand* o : {&ins.a, &ins.b})
            if (o->is_memory() && o->local >= 0) ++used[home_of(o->local)];
        if (ins.code)
            for (const InlineCode::InFrame& o : ins.code->in_frame) ++used[home_of(o.local)];
    }
    if (pushed_too) ++used[*pushed_too];
    std::vector<bool> has_place(locals.size(), false);
    for (std::size_t i = 0; i < locals.size(); ++i)
        if (locals[i].has_place && !f.shortest) has_place[home_of(static_cast<int>(i))] = true;
    const bool naked = f.entry == Entry::Naked, interrupt = f.entry == Entry::Interrupt, saves_all = interrupt || f.entry == Entry::SavesRegisters;
    const std::optional<HelperFrame> helper = f.frame_helper != 0 ? std::optional<HelperFrame>(std::in_place, f) : std::nullopt;
    if (!f.saves_si_di || naked || saves_all || helper) kept = 0;
    std::vector<Reg> also_kept;
    for (const Reg r : {AX, CX, DX, BX, ES, SI, DI}) {
        if (r == static_cast<Reg>(f.gives_low) || r == static_cast<Reg>(f.gives_high)) {
            kept &= static_cast<RegSet>(~bit(r));
            continue;
        }
        if (naked || saves_all || (f.keeps & bit(r)) == 0 || (kept & bit(r)) != 0) continue;
        if (std::ranges::any_of(code, [&](const Ins& ins) { return std::ranges::count(effects_of(ins).writes, r) != 0; })) also_kept.push_back(r);
    }
    const bool windows = f.windows_entry && f.far_code && !naked && !saves_all && !helper, sets_ds = !windows && !naked && !saves_all && f.ds_from != Function::DsFrom::Nothing,
               marked = f.marked && f.far_code && !windows && !naked && !saves_all && !helper, keeps_ds = windows || ((f.load_ds || sets_ds) && !naked && !saves_all);
    const bool ds_first = windows || (keeps_ds && f.stack_check != 0);   // DS is pushed above the variables
    const std::int32_t above = helper ? HelperFrame::above_variables(f) : ds_first || interrupt ? 2 : 0;
    const int to_parameters = interrupt ? 0 : (f.far_code ? 6 : 4) + (saves_all ? 18 : 0);
    // the locals' places, downwards: those whose address nobody has, then the small ones first, and of one size the one that is used more
    std::vector<std::int32_t> places(locals.size(), 0);
    std::vector<std::size_t> in_frame;
    const int spare_words = helper ? 0 : f.spare_words;
    std::int32_t room = spare_words > 0 ? 2 : 0;
    bool frame = helper || saves_all || keeps_ds || marked || f.keeps_frame || f.loses_sp || f.moves_stack || spare_words > 0;
    std::vector<std::size_t> arriving;   // in registers
    for (std::size_t i = 0; i < locals.size(); ++i) {
        if (locals[i].passed >= 0) {
            if (used[i]) {
                frame = true;
                arriving.push_back(i);
            }
            continue;
        }
        if (!used[i] && (!has_place[i] || locals[i].parameter)) continue;
        if (used[i] || locals[i].makes_frame) frame = true;   // (else a place that nothing reaches has its room only when there is a frame)
        if (locals[i].parameter) places[i] = locals[i].offset + to_parameters;
        else in_frame.push_back(i);
    }
    std::stable_sort(in_frame.begin(), in_frame.end(), [&](std::size_t a, std::size_t b) {
        if (locals[a].has_address != locals[b].has_address) return locals[b].has_address;
        const int size_a = std::max(locals[a].size, locals[a].room), size_b = std::max(locals[b].size, locals[b].room);
        return size_a != size_b ? size_a < size_b : used[a] > used[b];
    });
    for (const std::size_t i : in_frame) {
        const int size = std::max(locals[i].size, locals[i].room);
        room += size;
        if (size > 1) room += room & 1;
        places[i] = -room - above;
    }
    room += room & 1;
    if (spare_words > 1) room += 2 * (spare_words - 1);
    if (!frame) room = 0;
    // below them what arrived in registers, pushed from the last parameter to the first
    std::vector<Reg> pushes;
    std::int32_t pushed = 0;
    for (auto i = arriving.rbegin(); i != arriving.rend(); ++i) {
        const auto from = static_cast<Reg>(locals[*i].passed);
        if (locals[*i].size == 4 && above_reached(*i)) {
            pushes.push_back(DX);
            pushed += 2;
        }
        pushes.push_back(from);
        pushed += 2;
        places[*i] = -room - pushed - (interrupt ? 2 : 0);
    }
    const bool moves_sp = f.stack_check != 0 || room != 0 || pushed != 0 || kept != 0 || !also_kept.empty() || keeps_ds || std::ranges::any_of(code, [](const Ins& ins) {
        return ins.op == Mop::Push || ins.op == Mop::Call || ins.op == Mop::CallThrough;
    });
    const std::size_t leave = f.processor >= 1 ? 1 : moves_sp ? 3 : 1;
    const std::size_t saved = ((kept & bit(SI)) ? 1u : 0u) + ((kept & bit(DI)) ? 1u : 0u) + also_kept.size();
    // (inline assembly may leave something on the stack, which `leave` frees in other functions)
    const bool sets_sp_back = helper && (f.loses_sp || std::ranges::any_of(code, [](const Ins& ins) { return ins.code != nullptr; }));
    const bool finds_sp = f.loses_sp && (saved > 0 || (keeps_ds && !ds_first));   // what is popped is found by BP
    // (bytes that need no more said about them)
    const auto plain = [](std::vector<Ins>& out, std::initializer_list<int> bytes) {
        InlineCode code_here;
        for (const int b : bytes) code_here.bytes.push_back(static_cast<std::uint8_t>(b));
        out.push_back(make(Mop::Call));
        out.back().code = std::make_shared<const InlineCode>(std::move(code_here));
    };
    const auto after = [&](std::vector<Ins>& out, const Ins& ret) {
        if (naked) return;
        if (helper) {
            if (sets_sp_back) out.push_back(helper->stack_back(room));
            out.push_back(HelperFrame::way_out());
            return;
        }
        if (saves_all) {
            constexpr std::int32_t kSavedAx = 18, kSavedDx = 14;
            if (!interrupt && f.result != Type::Void && !is_float(f.result)) {
                out.push_back(make(Mop::Mov, 2, from_bp(kSavedAx), in(AX)));
                if (size_of(f.result) == 4) out.push_back(make(Mop::Mov, 2, from_bp(kSavedDx), in(DX)));
            }
            if (interrupt || moves_sp) out.push_back(make(Mop::Mov, 2, in(SP), in(BP)));
            if (f.processor >= 1) plain(out, {0x07, 0x1F, 0x61});   // pop es, pop ds, popa
            else plain(out, {0x07, 0x1F, 0x5F, 0x5E, 0x5D, 0x5B, 0x5B, 0x5A, 0x59, 0x58});
            if (interrupt) {
                plain(out, {0xCF});
                return;
            }
            Ins back = ret;
            back.far_call = f.far_code;
            back.pops = f.pops;
            out.push_back(back);
            return;
        }
        if (f.gives_high >= 0) {
            for (const Reg r : {DX, AX}) out.push_back(make(Mop::Push, 2, in(r)));
            for (const int r : {f.gives_low, f.gives_high}) out.push_back(make(Mop::Pop, 2, in(static_cast<Reg>(r))));
        } else if (f.gives_low >= 0 && static_cast<Reg>(f.gives_low) != AX) out.push_back(make(Mop::Mov, 2, in(static_cast<Reg>(f.gives_low)), in(AX)));
        if (finds_sp) out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-(room + pushed + 2 * static_cast<std::int32_t>(saved) + (keeps_ds ? 2 : 0)))));
        if (keeps_ds && !ds_first) out.push_back(make(Mop::Pop, 2, in(DS)));
        for (const Reg r : also_kept) out.push_back(make(Mop::Pop, 2, in(r)));
        for (const Reg r : {SI, DI})
            if (kept & bit(r)) out.push_back(make(Mop::Pop, 2, in(r)));
        if (ds_first) {
            out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-2)));
            out.push_back(make(Mop::Pop, 2, in(DS)));
            out.push_back(make(Mop::Pop, 2, in(BP)));
            if (windows || marked) out.push_back(make(Mop::Dec, 2, in(BP)));
        } else if (frame && f.processor < 1) {
            if (moves_sp) out.push_back(make(Mop::Mov, 2, in(SP), in(BP)));
            out.push_back(make(Mop::Pop, 2, in(BP)));
        } else if (frame) {
            out.push_back(make(Mop::Leave));
        }
        if (marked && !ds_first) out.push_back(make(Mop::Dec, 2, in(BP)));
        Ins r = ret;
        r.far_call = f.far_code;
        r.pops = f.pops;
        out.push_back(r);
    };
    // a long way out is there once, at the function's end; one of 3 bytes and less everywhere it is needed
    constexpr std::size_t kOnlyOne = 100;
    const std::size_t way_out = naked || saves_all ? kOnlyOne : helper ? (sets_sp_back ? 5u : 1u) : (windows ? 7u : ds_first ? 6u : (keeps_ds ? 1u : 0u) + (frame ? leave : 0u) + 1u) + saved + (f.pops ? 2u : 0u) + (finds_sp ? 3u : 0u) + (marked ? 1u : 0u);
    if (!f.favour_size) share_tails(body);
    // (what is popped before `leave` must be where SP is, and `mov sp,bp` would free what _alloca gave)
    const bool only_mark = room != 0 || pushed != 0 || keeps_ds;
    clean_stack(code, only_mark, frame && !helper && !kept && also_kept.empty() && (!keeps_ds || ds_first) && (only_mark || !f.moves_stack));
    skip_to_end(body);
    if (f.favour_size && way_out <= 3) return_at_once(code, true);
    share_tails(body);
    if (f.favour_size && way_out <= 3) return_at_once(code, false);
    share_ends(body, f, way_out);
    if (!f.favour_size) end_at_once(body, way_out, f.processor);
    if (way_out > (f.favour_size ? 3 : kShortEnd)) {
        const auto is_return = [](const Ins& ins) { return ins.op == Mop::Return; };
        const auto last = std::find_if(code.rbegin(), code.rend(), is_return);
        if (last != code.rend() && std::count_if(code.begin(), code.end(), is_return) > 1) {
            const std::size_t at = static_cast<std::size_t>(code.rend() - last) - 1;
            const int end = body.labels++;
            for (std::size_t i = 0; i < at; ++i)
                if (is_return(code[i])) {
                    code[i] = make(Mop::Jump);
                    code[i].label = end;
                }
            Ins label = make(Mop::Label);
            label.label = end;
            code.insert(code.begin() + static_cast<std::ptrdiff_t>(at), label);
            for (int n = 0; n < 4 && shorten_jumps(body); ++n) {}
        }
    } else keep_last_ends(body);
    std::vector<Ins> out;
    if ((windows && f.takes_ds) || (sets_ds && f.ds_from == Function::DsFrom::Ds)) {
        out.push_back(make(Mop::Mov, 2, in(AX), in(DS)));
        out.push_back(make(Mop::Nothing));
    } else if (sets_ds && f.ds_from == Function::DsFrom::Stack) out.push_back(make(Mop::Mov, 2, in(AX), in(SS)));
    else if (sets_ds) out.push_back(make(Mop::Mov, 2, in(AX), segment_of(f.data_segment)));
    if (windows || marked) out.push_back(make(Mop::Inc, 2, in(BP)));
    if (helper) out.push_back(helper->way_in(room));
    const auto load_ds = [&] {
        if (!sets_ds) out.push_back(make(Mop::Mov, 2, in(AX), segment_of(f.data_segment)));
        out.push_back(make(Mop::Mov, 2, in(DS), in(AX)));
    };
    if (saves_all) {
        if (f.processor >= 1) plain(out, {0x60, 0x1E, 0x06});   // pusha, push ds, push es
        else plain(out, {0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x1E, 0x06});
        out.push_back(make(Mop::Mov, 2, in(BP), in(SP)));
        if (interrupt) out.push_back(make(Mop::Push, 2, in(DS)));
        if (f.load_ds && pushes.empty()) load_ds();
        if (interrupt) plain(out, {0xFC});   // cld
        if (room && (!f.stack_check || interrupt)) out.push_back(make(Mop::Sub, 2, in(SP), immediate(room)));
    } else if (naked || helper) {
    } else if (frame) {
        if (room && !windows && !f.stack_check && f.processor >= 1) out.push_back(make(Mop::Enter, 2, immediate(room)));
        else {
            out.push_back(make(Mop::Push, 2, in(BP)));
            out.push_back(make(Mop::Mov, 2, in(BP), in(SP)));
            if (room && !windows && !f.stack_check) out.push_back(make(Mop::Sub, 2, in(SP), immediate(room)));
        }
    }
    if (windows) {
        out.push_back(make(Mop::Push, 2, in(DS)));
        if (f.takes_ds) out.push_back(make(Mop::Mov, 2, in(DS), in(AX)));
        if (room && !f.stack_check) out.push_back(make(Mop::Sub, 2, in(SP), immediate(room)));
    } else if (ds_first) {
        out.push_back(make(Mop::Push, 2, in(DS)));
        load_ds();
    }
    if (f.stack_check && !naked && !interrupt && !helper) {
        const Operand size = in(f.check_by_cx ? CX : AX);
        if (room == 0 && !f.check_by_cx) out.push_back(make(Mop::Xor, 2, size, size));
        else out.push_back(make(Mop::Mov, 2, size, immediate(room)));
        Ins& check = out.emplace_back(make(Mop::Call));
        check.symbol = f.stack_check;
        check.far_call = f.far_routines;
    }
    for (const Reg r : pushes) out.push_back(make(Mop::Push, 2, in(r)));
    for (const Reg r : {DI, SI})
        if (kept & bit(r)) out.push_back(make(Mop::Push, 2, in(r)));
    for (auto r = also_kept.rbegin(); r != also_kept.rend(); ++r) out.push_back(make(Mop::Push, 2, in(*r)));
    if (saves_all && f.load_ds && !pushes.empty()) load_ds();
    if ((f.load_ds || sets_ds) && keeps_ds && (windows || !ds_first)) {
        if (!windows) out.push_back(make(Mop::Push, 2, in(DS)));
        load_ds();
    }

    body.homes = homes_of(body, locals, places, used, frame || saves_all);
    const std::size_t way_in = out.size();
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins& ins = code[i];
        ins.even_table = ins.op == Mop::JumpTable && !f.favour_size;
        const bool aligned = !f.favour_size && (ins.op == Mop::Return || ins.op == Mop::Jump) && i + 1 < code.size();
        if (ins.op == Mop::Return) {
            const std::size_t first_out = out.size();
            if (f.end_line != 0) ins.line = static_cast<std::uint16_t>(f.end_line);
            after(out, ins);
            if (first_out < out.size()) {
                out[first_out].line = ins.line;
                out[first_out].begins_way_out = true;
            }
        } else {
            for (Operand* o : {&ins.a, &ins.b})
                if (o->is_memory() && o->local >= 0) {
                    o->value += places[home_of(o->local)];
                    o->local = -1;
                }
            if (ins.code && !ins.code->in_frame.empty()) {
                InlineCode placed = *ins.code;
                for (const InlineCode::InFrame& o : placed.in_frame) {
                    const std::int32_t at = places[home_of(o.local)] + o.plus;
                    placed.bytes[o.at] = static_cast<std::uint8_t>(at);
                    placed.bytes[o.at + 1] = static_cast<std::uint8_t>(at >> 8);
                }
                placed.in_frame.clear();
                ins.code = std::make_shared<const InlineCode>(std::move(placed));
            }
            out.push_back(std::move(ins));
        }
        if (aligned) out.push_back(make(Mop::Align));
    }
    if (way_in < out.size()) out[way_in].after_way_in = true;
    code = std::move(out);
    // (BP is slow to use at once: a number goes into its register meanwhile)
    if (!body.load_order.empty())
        for (std::size_t i = 1; i + 2 < code.size() && i < 4; ++i) {
            const Ins &load = code[i], &number = code[i + 1];
            const bool is_number = (number.op == Mop::Xor && number.a == number.b) || (number.op == Mop::Mov && number.b.is_constant());
            if (code[i - 1].op == Mop::Mov && code[i - 1].a == in(BP) && load.at_entry && is_number && number.size == 2 && number.a.is_register() && number.a != load.a) std::swap(code[i], code[i + 1]);
        }
    place_clears(code);
    fill_gaps(code);
}

void count_with_loop(Body& body) {
    const auto may_count = [](const Ins& ins, const Ins& next) { return ins.op == Mop::Dec && ins.a == in(CX) && next.op == Mop::JumpIf; };
    if (std::ranges::adjacent_find(body.code, may_count) == body.code.end()) return;
    const Liveness live(body.code, body.labels, kFirstVirtual);
    std::vector<int> before;   // the labels up to here
    std::vector<Ins> out;
    out.reserve(body.code.size());
    for (std::size_t i = 0; i < body.code.size(); ++i) {
        Ins& ins = body.code[i];
        if (ins.op == Mop::Label) before.push_back(ins.label);
        const bool counts = ins.op == Mop::JumpIf && ins.condition == Condition::NotEqual && !out.empty() && out.back().op == Mop::Dec && out.back().size == 2 && out.back().a == in(CX) &&
                            !live.after(i, FLAGS) &&   // (`loop` leaves the flags as they were)
                            std::ranges::find(before, ins.label) != before.end();
        if (counts) out.pop_back();
        out.push_back(std::move(ins));
        out.back().counts_down = counts;
    }
    body.code = std::move(out);
}

}  // namespace cb::build::codegen16
