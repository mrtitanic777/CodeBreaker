#include "build/codegen16/lower.hpp"

#include <algorithm>
#include <bit>
#include <deque>
#include <format>
#include <optional>
#include <span>
#include <utility>

#include "build/codegen16/long_routines.hpp"
#include "build/codegen16/long_shifts.hpp"
#include "build/codegen16/products.hpp"
#include "build/codegen16/simplify.hpp"
#include "build/codegen16/switches.hpp"

namespace cb::build::codegen16 {

namespace {

constexpr bool is_pair(Type t) { return size_of(t) == 4; }
constexpr std::int32_t low_word(std::int32_t v) { return static_cast<std::int16_t>(v); }
constexpr std::int32_t high_word(std::int32_t v) { return static_cast<std::int16_t>(static_cast<std::uint32_t>(v) >> 16); }
bool is_zero(const Node& e) { return e.op == Op::Constant && e.value == 0; }
std::optional<int> power_of_two(std::int32_t v) {
    const auto u = static_cast<std::uint16_t>(v);
    if (!std::has_single_bit(u)) return std::nullopt;
    return std::countr_zero(u);
}

void find_addresses(const Node& e, const Function& f, std::vector<bool>& may) {
    const auto local_of = [&](const Node* a) { return a->op == Op::LocalAddress ? a->local : -1; };
    const auto refuse = [&](int local) { may[static_cast<std::size_t>(local)] = false; };
    if (e.op == Op::LocalAddress) {
        refuse(e.local);
        return;
    }
    const Node* a = e.a;
    if (a && local_of(a) >= 0 && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update)) {
        const Local& l = f.locals[static_cast<std::size_t>(a->local)];
        const bool whole = a->value == 0 && size_of(e.type) == l.size;
        const bool part = e.op == Op::Load && a->value >= 0 && a->value + size_of(e.type) <= l.size;
        if (!whole && !part) refuse(a->local);
        a = nullptr;
    }
    for (const Node* k : {a, static_cast<const Node*>(e.b), static_cast<const Node*>(e.c)})
        if (k) find_addresses(*k, f, may);
    for (const Node* k : e.arguments) find_addresses(*k, f, may);
}

struct Pair {
    Operand low, high;
};

class Lowering {
public:
    Lowering(const Function& f, const std::vector<bool>& in_register, const std::vector<RegSet>& homes) : f_(f), home_(f.locals.size(), kNoReg), from_call_(f.locals.size(), false) {
        out_.labels = f.labels;
        for (std::size_t i = 0; i < f.locals.size(); ++i) {
            if (!in_register[i]) continue;
            home_[i] = temp(static_cast<RegSet>(homes[i] & (f.locals[i].size == 1 ? kBytes : kWords)));
            out_.virtuals.back().local = static_cast<int>(i);
        }
    }

    Lowered run() {
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            if (home_[i] == kNoReg || !f_.locals[i].arrives() || f_.locals[i].passed >= 0) continue;
            const int size = f_.locals[i].size;
            Ins& in_place = emit(Mop::Mov, size == 1 ? 1 : 2, home(static_cast<int>(i)), local(static_cast<int>(i), 0));
            in_place.whole = size == 1;
            in_place.at_entry = true;
            in_place.is_given = f_.locals[i].is_given;
        }
        arguments_in_registers();
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            statement(f_.body[i]);
            if (f_.body[i].kind == Step::Kind::Switch && rest_from_ != 0) default_in_switch(i);
        }
        return std::move(out_);
    }

private:
    // What arrives in registers goes to its own place before anything else is done: nothing has changed those registers yet.
    void arguments_in_registers() {
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            const Local& l = f_.locals[i];
            if (l.passed < 0) continue;
            const int number = static_cast<int>(i);
            const auto from = static_cast<Reg>(l.passed);
            const int size = l.size == 1 ? 1 : 2;
            if (home_[i] != kNoReg) {
                emit(Mop::Mov, size, home(number), sized(from, size)).whole = size == 1;
                continue;
            }
            emit(Mop::Mov, size, local(number, 0), sized(from, size)).stores_argument = true;
            if (l.size == 4) emit(Mop::Mov, 2, local(number, 2), in(DX)).stores_argument = true;
        }
    }

    // --- what is written ---
    Ins& emit(Mop op, int size, Operand a = {}, Operand b = {}, Operand c = {}) {
        Ins& ins = out_.code.emplace_back();
        ins.line = line_;
        ins.op = op;
        ins.size = size;
        ins.a = a;
        ins.b = b;
        ins.c = c;
        return ins;
    }
    Reg temp(RegSet allowed, Reg like = kNoReg) {
        out_.virtuals.push_back({allowed, like, -1});
        return static_cast<Reg>(kFirstVirtual + out_.virtuals.size() - 1);
    }
    Virtual& of(Reg r) { return out_.virtuals[r - kFirstVirtual]; }
    int new_label() { return out_.labels++; }
    void put_label(int label) { emit(Mop::Label, 0).label = label; }
    Ins& jump(int label) {
        Ins& ins = emit(Mop::Jump, 0);
        ins.label = label;
        return ins;
    }
    void jump_if(Condition c, int label) {
        Ins& ins = emit(Mop::JumpIf, 0);
        ins.condition = c;
        ins.label = label;
    }
    static Operand sized(Reg r, int size) { return in(r, size == 1 ? Operand::Part::Low : Operand::Part::Word); }

    // --- locals ---
    Operand home(int local) const { return sized(home_[static_cast<std::size_t>(local)], f_.locals[static_cast<std::size_t>(local)].size); }
    Operand local(int number, std::int32_t at) const {
        Operand o;
        o.kind = Operand::Kind::Memory;
        o.local = number;
        o.base = BP;
        o.value = at;
        o.is_volatile = f_.locals[static_cast<std::size_t>(number)].is_volatile;
        return o;
    }
    // The register a value read or written through this address is in, if it is a local's.
    std::optional<Reg> register_at(const Node& address) const {
        if (address.op != Op::LocalAddress || home_[static_cast<std::size_t>(address.local)] == kNoReg) return std::nullopt;
        if (is_far(address.local) && address.value >= 2) return std::nullopt;   // (its segment is not in it)
        return home_[static_cast<std::size_t>(address.local)];
    }
    // A far pointer's offset may have a register; its segment stays in the frame.
    bool is_far(int local) const { return f_.locals[static_cast<std::size_t>(local)].type == Type::Far; }
    // Both halves of a far pointer whose offset has one.
    std::optional<Pair> pair_at(const Node& address) const {
        if (address.op != Op::LocalAddress || address.value != 0 || !is_far(address.local)) return std::nullopt;
        const auto r = register_at(address);
        if (!r) return std::nullopt;
        return Pair{in(*r), local(address.local, 2)};
    }
    // `p++` of a local in a register, by a number.
    std::optional<Reg> steps_after(const Node& e) const {
        if (e.op != Op::Update || !e.old_value || e.is_volatile || e.b->op != Op::Constant || (e.binary != Op::Add && e.binary != Op::Sub)) return std::nullopt;
        return register_at(*e.a);
    }

    // --- how much work a value is ---
    enum class Work : std::uint8_t { None, Some, NeedsAx, Calls };
    Work work(const Node& e) const {
        switch (e.op) {
        case Op::Constant: case Op::SegmentOf: return Work::None;
        case Op::GlobalAddress: case Op::CodeAddress: return Work::None;
        case Op::LocalAddress: case Op::SegmentRegister: return Work::Some;
        case Op::Load: {
            const Node& a = *e.a;
            if (a.op == Op::LocalAddress || (a.op == Op::GlobalAddress && a.type != Type::Far)) return Work::None;
            return std::max(Work::Some, work(a));
        }
        case Op::Call: return Work::Calls;
        case Op::Scan: return Work::Calls;
        case Op::Div: case Op::Mod: return std::max(is_pair(e.type) ? Work::Calls : Work::NeedsAx, inside(e));
        case Op::Absolute: return std::max(Work::NeedsAx, inside(e));
        case Op::RotateLeft: case Op::RotateRight: return std::max(is_pair(e.type) ? Work::Calls : Work::Some, inside(e));
        case Op::Shl: case Op::Shr:
            if (is_pair(e.type)) return std::max(e.b->op == Op::Constant && (e.b->value == 1 || e.b->value >= 16) ? Work::NeedsAx : Work::Calls, inside(e));
            return std::max(Work::Some, inside(e));
        case Op::Mul: return std::max(e.b->op == Op::Constant && !is_pair(e.type) ? Work::Some : is_pair(e.type) && steps_for(e).empty() && !words_multiplied(e) ? Work::Calls : Work::NeedsAx, inside(e));
        case Op::Cast:
            if (e.a->type == Type::I8 || is_pair(e.type)) return std::max(Work::NeedsAx, inside(e));
            if (size_of(e.type) == size_of(e.a->type)) return work(*e.a);
            return std::max(Work::Some, inside(e));
        default: return std::max(is_pair(e.type) ? Work::NeedsAx : Work::Some, inside(e));
        }
    }
    Work inside(const Node& e) const {
        Work w = Work::None;
        for (const Node* k : {e.a, e.b, e.c})
            if (k) w = std::max(w, work(*k));
        return w;
    }

    // --- addresses ---
    struct Parts {
        const Node* far_base = nullptr;   // a far pointer all of it starts from
        int local = -1;
        SymbolId symbol = 0;
        std::int32_t value = 0;
        std::vector<const Node*> terms;
    };
    void take_apart(const Node& e, Parts& p) const {
        if (e.op == Op::Constant && e.type != Type::Far) p.value += e.value;
        else if (e.op == Op::LocalAddress && p.local < 0 && (home_[static_cast<std::size_t>(e.local)] == kNoReg || (is_far(e.local) && e.value >= 2))) {
            p.local = e.local;
            p.value += e.value;
        } else if (e.op == Op::GlobalAddress && e.type != Type::Far && p.symbol == 0) {
            p.symbol = e.symbol;
            p.value += e.value;
        } else if (e.op == Op::Add) {
            take_apart(*e.a, p);
            take_apart(*e.b, p);
        } else if (e.op == Op::Cast && size_of(e.type) == 2 && size_of(e.a->type) == 2) take_apart(*e.a, p);
        else if (e.type == Type::Far) p.far_base = &e;
        else p.terms.push_back(&e);
    }

    // The value in a register of these, which nothing changes while it is used.
    Reg register_of(const Node& e, RegSet allowed, Reg like = kNoReg) {
        if (e.op == Op::Load) {
            if (const auto r = register_at(*e.a); r && size_of(e.type) == 2 && (of(*r).allowed & allowed)) {
                of(*r).allowed &= allowed;
                return *r;
            }
        }
        if (e.op == Op::Cast && size_of(e.type) == 2 && size_of(e.a->type) == 2) return register_of(*e.a, allowed, like);
        return fresh(e, like, allowed).reg;
    }

    // The far pointer in memory whose segment this is and whose offset is one of the terms, which goes; null when none is.
    const Node* whole_pointer(const Node& segment, std::vector<const Node*>& terms) {
        const Node& high = without_cast(segment);
        if (high.op != Op::Load || high.a->op != Op::LocalAddress || register_at(*high.a)) return nullptr;
        const auto it = std::ranges::find_if(terms, [&](const Node* t) {
            const Node& low = without_cast(*t);
            return low.op == Op::Load && low.a->op == Op::LocalAddress && low.a->local == high.a->local && low.a->value + 2 == high.a->value && !low.is_volatile && !high.is_volatile;
        });
        if (it == terms.end()) return nullptr;
        Node& whole = made_.emplace_back(without_cast(**it));
        whole.type = Type::Far;
        terms.erase(it);
        return &whole;
    }

    // The memory at an address. What it needs is worked out here; it is used by the very next instructions, for ES is not kept.
    Operand place(const Node& address, bool is_volatile = false) {
        if (held_ == &address) return held_place_;
        Parts p;
        take_apart(address, p);
        Operand m;
        m.kind = Operand::Kind::Memory;
        m.is_volatile = is_volatile;
        const Node* base = p.far_base;
        const Node* segment = nullptr;
        if (f_.shortest && base && base->op == Op::Cast && base->a->op == Op::MakeFar) base = base->a;
        if (base && base->op == Op::MakeFar) {
            segment = base->a;
            Parts inner;
            take_apart(*base->b, inner);
            if (inner.far_base) throw NotYet("a far pointer in an offset");
            if (inner.local >= 0) p.local = inner.local;
            if (inner.symbol) p.symbol = inner.symbol;
            p.value += inner.value;
            p.terms.insert(p.terms.end(), inner.terms.begin(), inner.terms.end());
            base = nullptr;
            if (const Node* whole = f_.shortest && p.local < 0 ? whole_pointer(*segment, p.terms) : nullptr) {
                base = whole;
                segment = nullptr;
            }
        } else if (base && base->op == Op::GlobalAddress) {
            if (p.symbol) throw NotYet("two names in an address");
            p.symbol = base->symbol;
            p.value += base->value;
        }

        if (!base && !segment && p.local < 0 && p.terms.size() == 1) {   // *p++: p is changed at once, and what it was is a displacement
            const Node& t = *p.terms[0];
            if (const auto r = steps_after(t); r && size_of(t.type) == 2 && (of(*r).allowed & kPointers)) {
                const std::int32_t by = t.binary == Op::Add ? t.b->value : -t.b->value;
                of(*r).allowed &= kPointers;
                step_variable(in(*r), by, 2);
                m.base = *r;
                m.symbol = p.symbol;
                m.value = low_word(p.value - by);
                return m;
            }
        }
        const bool base_in_register = base && base->op != Op::GlobalAddress;
        const std::size_t slots = 2 - (base_in_register ? 1 : 0) - (p.local >= 0 ? 1 : 0);
        std::vector<Reg> got;
        const auto choose = [&](std::size_t n, std::size_t all) -> RegSet {   // which registers the nth of `all` may be in
            if (p.local >= 0) return bit(SI) | bit(DI);
            if (all == 1) return kPointers;
            // (an index into what a far pointer in memory points to, with a displacement: the pointer goes to BX)
            const bool turned = all == 2 && base && base->op == Op::Load && !pair_at(*base->a) && p.value != 0 && p.terms.size() == 1 && work(*p.terms[0]) != Work::None;
            return (n == 0) != turned ? bit(BX) : static_cast<RegSet>(bit(SI) | bit(DI));
        };
        if (p.terms.size() > slots) {   // too many: added up first
            Reg sum = kNoReg;
            for (auto t = p.terms.rbegin(); t != p.terms.rend(); ++t) {
                if (sum == kNoReg) sum = fresh(**t, kNoReg, choose(0, base_in_register ? 2 : 1)).reg;
                else emit(Mop::Add, 2, in(sum), value(**t));
            }
            got.push_back(sum);
            p.terms.clear();
        }
        const std::size_t all = p.terms.size() + got.size() + (base_in_register ? 1 : 0);
        // (`p[i]`: the index first, unless a number is beside them)
        if (!base && !segment && p.local < 0 && p.terms.size() == 2 && p.value == 0 && p.symbol == 0 && work(*p.terms[0]) == Work::None) std::swap(p.terms[0], p.terms[1]);
        // a value that is only read from the frame comes after the far pointer, the others before it
        std::vector<const Node*> after;
        for (const Node* t : p.terms) {
            if (base_in_register && work(*t) == Work::None) after.push_back(t);
            else got.push_back(register_of(*t, choose(got.size(), all), all == 1 ? BX : kNoReg));
        }
        if (segment) {
            if (segment->op == Op::SegmentRegister) m.segment = static_cast<Reg>(segment->value);
            else {
                const Operand s = segment->op == Op::Load ? value(*segment) : in(fresh(*segment).reg);
                emit(Mop::Mov, 2, in(ES), s);
                m.segment = ES;
            }
        } else if (base && base->op == Op::GlobalAddress) {
            const Reg s = temp(kWords);
            emit(Mop::Mov, 2, in(s), segment_of(base->symbol));
            emit(Mop::Mov, 2, in(ES), in(s));
            m.segment = ES;
        } else if (base && base->op == Op::Cast && base->a->op == Op::MakeFar) {   // made of two numbers: the offset, then the segment
            const Node &offset = *base->a->b, &number = *base->a->a;
            const RegSet allowed = choose(got.size(), all);
            Reg r = kNoReg;
            if (work(offset) == Work::None) r = fresh(offset, all == 1 ? BX : kNoReg, allowed).reg;
            else {
                const Operand sum = fresh(offset, AX);
                out_.code.back().at_once = true;
                r = temp(allowed, all == 1 ? BX : kNoReg);
                emit(Mop::Mov, 2, in(r), sum);
            }
            const Operand s = fresh(number, CX);
            emit(Mop::Mov, 2, in(ES), s);
            m.segment = ES;
            got.push_back(r);
        } else if (base) {
            const RegSet allowed = choose(got.size(), all);
            Reg r = temp(allowed, all == 1 ? BX : kNoReg);
            const bool steps = base->op == Op::Update && base->old_value && !base->is_volatile && base->b->op == Op::Constant;
            const auto home = base->op == Op::Load || steps ? pair_at(*base->a) : std::nullopt;
            if (home) {
                emit(Mop::Mov, 2, in(ES), home->high);
                if (steps) {
                    emit(Mop::Mov, 2, in(r), home->low);
                    step_variable(home->low, base->binary == Op::Add ? base->b->value : -base->b->value, 2);
                } else if (of(home->low.reg).allowed & allowed) {
                    r = home->low.reg;
                    of(r).allowed &= allowed;
                } else emit(Mop::Mov, 2, in(r), home->low);
            } else if (steps && (base->a->op == Op::LocalAddress || (base->a->op == Op::GlobalAddress && base->a->type != Type::Far))) {
                const Operand from = place(*base->a);
                emit(Mop::Les, 2, in(r), from);
                add_constant(from, base->binary == Op::Add ? base->b->value : -base->b->value, 2);
            } else if (base->op == Op::Load) {
                const Operand from = place(*base->a, base->is_volatile);
                emit(Mop::Les, 2, in(r), from);
            } else {
                const Pair v = fresh_pair(*base);
                const bool low_first = all == 1 && base->op != Op::Load;
                if (low_first) emit(Mop::Mov, 2, in(r), v.low);
                emit(Mop::Mov, 2, in(ES), v.high);
                if (!low_first) emit(Mop::Mov, 2, in(r), v.low);
            }
            m.segment = ES;
            got.push_back(r);
        }
        for (const Node* t : after) got.push_back(register_of(*t, choose(got.size(), all)));
        m.symbol = p.symbol;
        m.value = p.value;
        if (p.local >= 0) {
            m.local = p.local;
            m.base = BP;
            if (!got.empty()) m.index = got[0];
            if (m.segment == SS) m.segment = kNoReg;
        } else {
            if (!got.empty()) m.base = got[0];
            if (got.size() > 1) m.index = got[1];
            if (m.segment == DS) m.segment = kNoReg;
        }
        return m;
    }
    static Operand further(Operand m, std::int32_t by) {
        m.value += by;
        return m;
    }

    // --- words and bytes ---
    // The value where it is: a number, memory or a register. It is used at once.
    Operand value(const Node& e) {
        const int size = size_of(e.type);
        switch (e.op) {
        case Op::Constant: return immediate(size == 1 ? static_cast<std::int8_t>(e.value) : low_word(e.value));
        case Op::GlobalAddress: case Op::CodeAddress:
            if (e.type != Type::Far) return address_of(e.symbol, e.value);
            break;
        case Op::SegmentOf:
            if (e.of_code && !f_.shortest) return fresh(e, DX);   // (a function's segment is loaded, a variable's is a number)
            return segment_of(e.symbol);
        case Op::Load:
            if (const auto r = register_at(*e.a)) {
                if (size == 1) {
                    if (!(of(*r).allowed & kBytes)) {   // it has no register with halves
                        const Reg t = temp(kBytes);
                        emit(Mop::Mov, 2, in(t), in(*r));
                        return in(t, e.a->value ? Operand::Part::High : Operand::Part::Low);
                    }
                    of(*r).allowed &= kBytes;
                    return in(*r, e.a->value ? Operand::Part::High : Operand::Part::Low);
                }
                return in(*r);
            }
            return place(*e.a, e.is_volatile);
        case Op::Cast:
            if (size == 2 && size_of(e.a->type) == 2) return value(*e.a);
            break;
        case Op::Assign: case Op::Update:   // (what it changed is what it gives)
            if (register_at(*e.a) && !e.old_value) return change(e, true);
            break;
        default: break;
        }
        return fresh(e);
    }
    Operand in_a_register(const Node& e, Reg like = kNoReg) {
        if (e.op == Op::Load && register_at(*e.a)) return value(e);
        if (e.op == Op::Cast && size_of(e.type) == 2 && size_of(e.a->type) == 2) return in_a_register(*e.a, like);
        return fresh(e, like);
    }

    // The value in a register of its own, which may be changed.
    Operand fresh(const Node& e, Reg like = kNoReg, RegSet allowed = kWords) {
        const int size = size_of(e.type);
        if (size != 1 && size != 2) throw NotYet("a value of 4 bytes as one of 2");
        if (size == 1) allowed &= kBytes;
        const auto copy = [&](const Operand& from) {
            const bool of_local = from.is_register() && is_virtual(from.reg) && of(from.reg).local >= 0;   // (which keeps its own)
            const Reg t = temp(allowed, from.is_register() && !of_local && like == kNoReg ? from.reg : like);
            emit(Mop::Mov, size, sized(t, size), from).whole = size == 1;
            return sized(t, size);
        };
        switch (e.op) {
        case Op::Constant:
            if (size == 2 && e.value == 0) {
                const Reg t = temp(allowed, like);
                emit(Mop::Xor, 2, in(t), in(t));
                return in(t);
            }
            return copy(value(e));
        case Op::SegmentOf: return copy(segment_of(e.symbol));
        case Op::GlobalAddress: case Op::CodeAddress: case Op::Load: return copy(value(e));
        case Op::LocalAddress: {
            // (what is in the frame would be an old value, and a near pointer reaches it only where DS is the stack's segment)
            if (register_at(e)) throw NotYet("the address of a local in a register");
            const Reg t = temp(allowed, like);
            emit(Mop::Lea, 2, in(t), local(e.local, e.value));
            return in(t);
        }
        case Op::SegmentRegister: return copy(in(static_cast<Reg>(e.value)));
        case Op::Assign: case Op::Update: {
            if (const auto r = steps_after(e); r && size == 2) {
                const Operand old = copy(in(*r));
                step_variable(in(*r), e.binary == Op::Add ? e.b->value : -e.b->value, 2);
                return old;
            }
            return copy(change(e, true));
        }
        case Op::Negate: case Op::Complement: {
            const Operand t = fresh(*e.a, like, allowed);
            emit(e.op == Op::Negate ? Mop::Neg : Mop::Not, size, t);
            return t;
        }
        case Op::Cast: return converted(e, like, allowed);
        case Op::Add: case Op::Sub:
            if (const auto made = word_of_bytes(e, like, allowed)) return *made;
            return sum(e, like, allowed);
        case Op::And: case Op::Or: case Op::Xor:
            if (const auto made = word_of_bytes(e, like, allowed)) return *made;
            return bits(e, like, allowed);
        case Op::Scan: scan(e); return copy(in(CX));
        case Op::Mul: return product(e, like, allowed);
        case Op::Div: case Op::Mod: return quotient(e, like, allowed);
        case Op::Shl: case Op::Shr: case Op::RotateLeft: case Op::RotateRight: return shifted(e, like, allowed);
        case Op::Absolute:
            put(AX, *e.a);
            emit(Mop::Cwd, 2);
            emit(Mop::Xor, 2, in(AX), in(DX));
            emit(Mop::Sub, 2, in(AX), in(DX));
            return taken(AX, like, allowed);
        case Op::Not: case Op::Compare: case Op::AndAnd: case Op::OrOr: return truth(e, like, allowed);
        case Op::Choose: return chosen(e, like, allowed);
        case Op::Comma: evaluate(*e.a); return fresh(*e.b, like, allowed);
        case Op::Call: {
            call(e);
            if (e.library == Library::Strlen) return copy(in(CX));
            return copy(in(AX, size == 1 ? Operand::Part::Low : Operand::Part::Word));
        }
        case Op::MakeFar: case Op::Copy: case Op::Fill: case Op::Move: case Op::Record: case Op::MakeArgument: case Op::FloatStep: break;
        case Op::FloatStatus: {
            if (e.symbol != 0) {
                float_routine(e.symbol, {});
                emit(Mop::Lahf, 2);
            } else {
                Ins& ins = emit(Mop::X87, 2);
                ins.x87 = e.value;
                ins.emulated = f_.floats == FloatCode::Emulated;
            }
            const Reg t = temp(allowed, AX);
            emit(Mop::Mov, 2, in(t), in(AX));
            return in(t);
        }
        }
        throw NotYet("an operator of 2 bytes");
    }

    // A value put into one of the processor's registers, for an instruction that wants it there.
    void put(Reg r, const Node& e) {
        const Operand v = e.op == Op::Constant && !is_zero(e) ? value(e) : in_a_register(e, r);
        emit(Mop::Mov, size_of(e.type), sized(r, size_of(e.type)), v).whole = size_of(e.type) == 1;
    }
    Operand taken(Reg from, Reg like, RegSet allowed) {
        const Reg t = temp(allowed, like == kNoReg ? from : like);
        emit(Mop::Mov, 2, in(t), in(from)).lazy = true;
        return in(t);
    }

    Operand converted(const Node& e, Reg like, RegSet allowed) {
        const Node& a = *e.a;
        const int size = size_of(e.type), from = size_of(a.type);
        if (e.type == Type::Far) throw NotYet("a number as a far pointer");
        if (from == 4) {
            Operand low;
            if (a.type == Type::Far && a.op == Op::Load) low = pair(a).low;
            else low = fresh_pair(a).low;
            if (size == 1) {
                if (low.is_register()) {
                    of(low.reg).allowed &= kBytes;
                    if (!of(low.reg).allowed) throw NotYet("a byte of an address");
                    low.part = Operand::Part::Low;
                }
            }
            const Reg t = temp(allowed, like == kNoReg && low.is_register() ? low.reg : like);
            emit(Mop::Mov, size, sized(t, size), low).whole = size == 1;
            return sized(t, size);
        }
        if (size == from) return fresh(a, like, allowed);
        if (size == 1 && a.op == Op::Shr && a.b->op == Op::Constant && (a.b->value & 31) == 8) {   // the high half
            const Reg w = fresh(*a.a, like, static_cast<RegSet>(allowed & kBytes)).reg;
            emit(Mop::Mov, 1, in(w, Operand::Part::Low), in(w, Operand::Part::High)).whole = true;
            return in(w, Operand::Part::Low);
        }
        if (size == 1) {   // the low half of a word
            const Reg w = fresh(a, like, static_cast<RegSet>(allowed & kBytes)).reg;
            return in(w, Operand::Part::Low);
        }
        if (a.type == Type::I8) {
            const Operand b = value(a);
            emit(Mop::Mov, 1, in(AX, Operand::Part::Low), b).whole = true;
            emit(Mop::Cbw, 2);
            return taken(AX, like, allowed);
        }
        const RegSet halves = allowed & kBytes;
        if (!halves) {
            const Operand t = converted(e, kNoReg, kBytes);
            const Reg r = temp(allowed, like);
            emit(Mop::Mov, 2, in(r), t);
            return in(r);
        }
        const auto clear = [&](Reg t, bool whole) {
            emit(Mop::Sub, 1, in(t, Operand::Part::High), in(t, Operand::Part::High)).whole = whole;
        };
        const Operand b = value(a);
        const Reg t = temp(halves, like);
        const bool frame = b.is_memory() && b.base != kNoReg;
        if (frame) clear(t, true);
        emit(Mop::Mov, 1, in(t, Operand::Part::Low), b).whole = !frame;
        if (!frame) clear(t, false);
        return in(t);
    }

    // A constant added, in the shortest way.
    // A variable a number further on: by one `add` when speed is wanted, not by two `inc`.
    void step_variable(const Operand& variable, std::int32_t v, int size) {
        const std::size_t before = out_.code.size();
        add_constant(variable, v, size);
        if (out_.code.size() != before && variable.is_register()) out_.code.back().at_once = !f_.favour_size;
    }
    void add_constant(const Operand& t, std::int32_t v, int size) {
        v = size == 1 ? static_cast<std::int8_t>(v) : low_word(v);
        if (v == 0) return;
        if (v == 1 || v == -1) emit(v == 1 ? Mop::Inc : Mop::Dec, size, t);
        else if (v < 0 && v != -32768 && !(size == 1 && v == -128)) emit(Mop::Sub, size, t, immediate(-v));
        else emit(Mop::Add, size, t, immediate(v));
    }

    struct Term {
        const Node* e;
        bool minus;
        Operand ready = {};
        bool is_ready = false;
    };
    void take_sum(const Node& e, bool minus, std::vector<Term>& terms, std::int32_t& constant) const {
        if (e.op == Op::Add || e.op == Op::Sub) {
            take_sum(*e.a, minus, terms, constant);
            take_sum(*e.b, minus != (e.op == Op::Sub), terms, constant);
        } else if (e.op == Op::Cast && size_of(e.type) == size_of(e.a->type)) take_sum(*e.a, minus, terms, constant);
        else if (e.op == Op::Constant) constant += minus ? -e.value : e.value;
        else terms.push_back({&e, minus});
    }

    // --- a comparison without sign as the processor's carry, for the shortest code ---
    // The comparison whose result, 0 or 1, the value is; null when the carry cannot be made to say it easily.
    const Node* asks_carry(const Node& e) const {
        if (!f_.shortest) return nullptr;
        const Node* c = &e;
        while (c->op == Op::Cast && size_of(c->type) <= 2) c = c->a;
        if (c->op != Op::Compare || size_of(c->a->type) != 2 || size_of(c->b->type) != 2 || is_signed(c->a->type)) return nullptr;
        if (c->relation == Relation::Equal || c->relation == Relation::NotEqual || (c->a->op == Op::Constant && c->b->op == Op::Constant)) return nullptr;
        for (const Node* k : {c->a, c->b})
            if (work(*k) >= Work::NeedsAx || has_effect(*k)) return nullptr;
        return c;
    }
    // Sets the carry. True: it is set when the comparison holds; false: when it does not.
    bool set_carry(const Node& c) {
        // as `less < than`, or as the opposite of that
        const bool turned = c.relation == Relation::Greater || c.relation == Relation::LessEqual;
        const bool holds = c.relation == Relation::Less || c.relation == Relation::Greater;
        const Node &less = turned ? *c.b : *c.a, &than = turned ? *c.a : *c.b;
        const Node* sum = &less;
        while (sum->op == Op::Cast && size_of(sum->a->type) == 2) sum = sum->a;
        const Node* part = &than;
        while (part->op == Op::Cast && size_of(part->a->type) == 2) part = part->a;
        if (sum->op == Op::Add) {   // (a + b < a: what the addition itself carries)
            for (const auto& [same, other] : {std::pair{sum->a, sum->b}, std::pair{sum->b, sum->a}}) {
                const Node* s = same;
                while (s->op == Op::Cast && size_of(s->a->type) == 2) s = s->a;
                if (!same_tree(*s, *part)) continue;
                const Operand t = fresh(*same);
                emit(Mop::Add, 2, t, value(*other));
                return holds;
            }
        }
        if (less.op == Op::Constant && low_word(less.value) != -1) {   // n < x: not x < n + 1
            const Operand x = value(than);
            emit(Mop::Cmp, 2, x.is_immediate() ? fresh(than) : x, immediate(low_word(less.value + 1)));
            return !holds;
        }
        const bool ready = than.op == Op::Constant || (than.op == Op::Load && register_at(*than.a));   // (the other may stay in memory)
        Operand x = ready ? value(less) : in_a_register(less);
        if (x.is_immediate()) x = fresh(less);
        emit(Mop::Cmp, 2, x, value(than));
        return holds;
    }
    // Adds the comparison's 0 or 1 to `t`, or takes it off.
    void add_carry(const Operand& t, const Node& c, bool minus) {
        const bool holds = set_carry(c);
        emit(holds == minus ? Mop::Sbb : Mop::Adc, 2, t, immediate(holds ? 0 : -1));
    }

    // A sum: Microsoft C takes its parts from the last to the first, starting with one that is not subtracted.
    // --- a word made of two bytes: `h << 8 | l` with an `l` that is no more than a byte ---
    // One of the bytes: a number, a byte of memory that is reached by name, or what `e` is worked out to.
    struct Byte {
        const Node* e = nullptr;
        int half = 0;            // of what is in memory: 0 the first byte, 1 the next
        bool in_memory = false, of_frame = false;
        std::optional<std::int32_t> number;

        bool is_worked_out() const { return !in_memory && !number; }
    };
    std::optional<Byte> byte_of(const Node& e, int half) const {
        const Node* x = &e;
        while (half == 0 && x->op == Op::Cast) x = x->a;
        if (x->op == Op::Constant) return Byte{x, half, false, false, (x->value >> (8 * half)) & 0xFF};
        if (x->op == Op::Load && !x->is_volatile && size_of(x->type) > half && x->a->type != Type::Far && (x->a->op == Op::GlobalAddress || x->a->op == Op::LocalAddress)) {
            if (register_at(*x->a) || pair_at(*x->a)) return std::nullopt;
            return Byte{x, half, true, x->a->op == Op::LocalAddress, std::nullopt};
        }
        if (half != 0 || size_of(x->type) > 2 || x->op == Op::Load || x->is_volatile || work(*x) == Work::None) return std::nullopt;
        return Byte{x, 0, false, false, std::nullopt};
    }
    std::optional<Byte> high_byte(const Node& e) const {
        const Node* x = &e;
        while (x->op == Op::Cast && size_of(x->a->type) == 2 && size_of(x->type) == 2) x = x->a;
        if (size_of(x->type) != 2) return std::nullopt;
        if (x->op == Op::Constant && x->value != 0 && (x->value & 0xFF) == 0) return byte_of(*x, 1);
        if (!x->b || x->b->op != Op::Constant) return std::nullopt;
        if ((x->op == Op::Shl && x->b->value == 8) || (x->op == Op::Mul && x->b->value == 256)) return byte_of(*x->a, 0);
        if (x->op == Op::And && low_word(x->b->value) == low_word(0xFF00) && x->a->op == Op::Load) return byte_of(*x->a, 1);
        return std::nullopt;
    }
    std::optional<Byte> low_byte(const Node& e) const {
        const Node* x = &e;
        while (x->op == Op::Cast && size_of(x->a->type) == 2 && size_of(x->type) == 2) x = x->a;
        if (x->op == Op::Constant) return x->value > 0 && x->value <= 0xFF ? byte_of(*x, 0) : std::nullopt;
        if (x->op == Op::Cast && x->a->type == Type::U8 && size_of(x->type) == 2) return byte_of(*x->a, 0);
        if (x->op == Op::And && x->b->op == Op::Constant && x->b->value == 0xFF) return byte_of(*x->a, 0);
        return std::nullopt;
    }
    std::optional<Operand> word_of_bytes(const Node& e, Reg like, RegSet allowed) {
        if (size_of(e.type) != 2 || (e.op != Op::Or && e.op != Op::Add) || !(allowed & kBytes)) return std::nullopt;
        auto high = high_byte(*e.a), low = low_byte(*e.b);
        if (!high || !low) {
            high = high_byte(*e.b);
            low = low_byte(*e.a);
        }
        if (!high || !low || (high->number && low->number) || (high->is_worked_out() && low->is_worked_out())) return std::nullopt;
        const auto put_byte = [&](Reg t, const Byte& b, Operand::Part part, bool first) {
            const Operand from = b.number ? immediate(static_cast<std::int8_t>(*b.number)) : further(place(*b.e->a, false), b.half);
            emit(Mop::Mov, 1, in(t, part), from).whole = first;
        };
        if (high->is_worked_out()) {   // it makes room for the other one
            const Operand v = fresh(*high->e, AX);
            const Reg kept = temp(kBytes, CX), t = temp(static_cast<RegSet>(allowed & kBytes), like == kNoReg ? AX : like);
            of(v.reg).allowed &= kBytes;
            emit(Mop::Mov, 2, in(kept), in(v.reg));
            put_byte(t, *low, Operand::Part::Low, true);
            emit(Mop::Mov, 1, in(t, Operand::Part::High), in(kept, Operand::Part::Low));
            return in(t);
        }
        if (low->is_worked_out()) {
            const Operand v = fresh(*low->e, AX, static_cast<RegSet>(allowed & kBytes));
            put_byte(v.reg, *high, Operand::Part::High, false);
            return in(v.reg);
        }
        const Reg t = temp(static_cast<RegSet>(allowed & kBytes), like == kNoReg ? AX : like);
        const bool high_first = high->number || (!low->number && !high->of_frame && low->of_frame);
        put_byte(t, high_first ? *high : *low, high_first ? Operand::Part::High : Operand::Part::Low, true);
        put_byte(t, high_first ? *low : *high, high_first ? Operand::Part::Low : Operand::Part::High, false);
        return in(t);
    }

    // A product of a word by a number the processor multiplies by, or that is worked out from its bits.
    static bool by_number(const Node& e) {
        return e.op == Op::Mul && size_of(e.type) == 2 && e.b->op == Op::Constant && !power_of_two(e.b->value) && !power_of_two(-e.b->value);
    }

    Operand sum(const Node& e, Reg like, RegSet allowed) {
        const int size = size_of(e.type);
        std::vector<Term> terms;
        std::int32_t constant = 0;
        take_sum(e, false, terms, constant);
        std::vector<Term> carries;
        if (f_.shortest && size == 2 && !has_effect(e) && std::ranges::any_of(terms, [&](const Term& t) { return !asks_carry(*t.e); })) {
            std::ranges::copy_if(terms, std::back_inserter(carries), [&](const Term& t) { return asks_carry(*t.e) != nullptr; });
            std::erase_if(terms, [&](const Term& t) { return asks_carry(*t.e) != nullptr; });
        }
        const Operand t = sum_of(e, terms, constant, like, allowed);
        for (const Term& c : carries) add_carry(t, *asks_carry(*c.e), c.minus);
        return t;
    }
    Operand sum_of(const Node& e, std::vector<Term>& terms, std::int32_t constant, Reg like, RegSet allowed) {
        const int size = size_of(e.type);
        const bool subtracts = std::any_of(terms.begin(), terms.end(), [](const Term& t) { return t.minus; });
        std::vector<Term*> heavy;
        for (Term& t : terms)
            if (work(*t.e) >= Work::NeedsAx) heavy.push_back(&t);
        const bool calls = std::any_of(heavy.begin(), heavy.end(), [&](const Term* t) { return work(*t->e) == Work::Calls; });
        if (calls && !subtracts) std::reverse(heavy.begin(), heavy.end());
        for (std::size_t i = 0; i + 1 < heavy.size(); ++i) {
            heavy[i]->ready = fresh(*heavy[i]->e);
            heavy[i]->is_ready = true;
        }
        // (products by a number come before what is only read or shifted, the first of them first)
        std::vector<Term*> products;
        if (heavy.empty())
            for (Term& t : terms)
                if (by_number(*t.e)) products.push_back(&t);
        Term* start = nullptr;
        if (!products.empty()) {
            const auto first = std::ranges::find_if(products, [](const Term* t) { return !t->minus; });
            start = first == products.end() ? products.front() : *first;
        } else if (!heavy.empty()) {
            start = heavy.back();
            if (start->minus) {
                const auto other = std::find_if(heavy.begin(), heavy.end(), [](const Term* t) { return !t->minus; });
                if (other != heavy.end()) {
                    start->ready = fresh(*start->e);
                    start->is_ready = true;
                    start = *other;
                }
            }
        } else {
            const auto first = std::find_if(terms.rbegin(), terms.rend(), [](const Term& t) { return !t.minus; });
            start = first == terms.rend() ? &terms.back() : &*first;
            // (a variable in its register is added to one in the frame)
            if (terms.size() == 2 && start->e->op == Op::Load && register_at(*start->e->a) && f_.locals[static_cast<std::size_t>(start->e->a->local)].passed < 0) {
                Term& other = start == &terms[0] ? terms[1] : terms[0];
                if (!other.minus && other.e->op == Op::Load && other.e->a->op == Op::LocalAddress && !register_at(*other.e->a)) start = &other;
            }
            // one that is worked out, when the others are only read
            const auto worked = [&](const Term& t) { return work(*t.e) != Work::None; };
            if (std::count_if(terms.begin(), terms.end(), worked) == 1) {
                const auto it = std::find_if(terms.begin(), terms.end(), worked);
                if (!it->minus) start = &*it;
            }
        }
        if (terms.empty()) return fresh(e, like, allowed);
        Operand t;
        if (constant != 0 && heavy.empty() && std::all_of(terms.begin(), terms.end(), [](const Term& k) { return k.minus; })) {   // a number less something
            t = sized(temp(allowed, like), size);
            emit(Mop::Mov, size, t, immediate(size == 1 ? static_cast<std::int8_t>(constant) : low_word(constant))).whole = size == 1;
            for (auto k = terms.rbegin(); k != terms.rend(); ++k) emit(Mop::Sub, size, t, value(*k->e));
            return t;
        }
        if (heavy.empty() && terms.size() == 2 && work(*start->e) == Work::None && start->e->op == Op::Load && !register_at(*start->e->a)) {
            Term& other = start == &terms[0] ? terms[1] : terms[0];
            if (other.e->op == Op::Load && by_pointer(*other.e->a)) {   // the pointer comes first
                other.ready = value(*other.e);
                other.is_ready = true;
            }
        }
        if (start->is_ready) {
            t = in(temp(allowed, like), start->ready.part);
            emit(Mop::Mov, size, t, start->ready).whole = size == 1;
        } else t = fresh(*start->e, like, allowed);
        for (const Term* k : products)
            if (k != start) emit(k->minus != start->minus ? Mop::Sub : Mop::Add, size, t, value(*k->e));
        for (auto k = terms.rbegin(); k != terms.rend(); ++k) {
            if (&*k == start || std::ranges::find(products, &*k) != products.end()) continue;
            const Operand v = k->is_ready ? k->ready : value(*k->e);
            emit(k->minus != start->minus ? Mop::Sub : Mop::Add, size, t, v);
        }
        if (start->minus) emit(Mop::Neg, size, t);
        add_constant(t, constant, size);
        return t;
    }

    Operand bits(const Node& e, Reg like, RegSet allowed) {
        const int size = size_of(e.type);
        const Mop op = e.op == Op::And ? Mop::And : e.op == Op::Or ? Mop::Or : Mop::Xor;
        if (e.b->op == Op::Constant) {
            const auto v = e.b->value;
            if (op == Mop::And && size == 2 && v > 0 && v < 0x100 && (allowed & kBytes) && e.a->op == Op::Load && !register_at(*e.a->a)) {
                // only the low byte is read
                const Operand from = place(*e.a->a, e.a->is_volatile);
                const Reg t = temp(allowed & kBytes, like);
                emit(Mop::Mov, 1, in(t, Operand::Part::Low), from).whole = true;
                emit(op, 2, in(t), immediate(v));
                return in(t);
            }
            if (op == Mop::And && size == 2 && (v & 0xFF) == 0 && (v & 0xFFFF) != 0 && (allowed & kBytes) && e.a->op == Op::Load && !register_at(*e.a->a)) {
                // only the high byte is read
                const Operand from = further(place(*e.a->a, e.a->is_volatile), 1);
                const Reg t = temp(allowed & kBytes, like);
                const bool all = (v & 0xFFFF) == 0xFF00;
                if (all) emit(Mop::Sub, 1, in(t, Operand::Part::Low), in(t, Operand::Part::Low)).whole = true;
                emit(Mop::Mov, 1, in(t, Operand::Part::High), from).whole = !all;
                if (!all) emit(op, 2, in(t), immediate(v));
                return in(t);
            }
            const Operand t = fresh(*e.a, like, allowed);
            emit(op, size, t, value(*e.b));
            return t;
        }
        const Node *first = e.b, *second = e.a;
        if (by_number(*second)) std::swap(first, second);
        if (work(*first) == Work::None && work(*second) == Work::Some && (second->op != Op::Load || by_pointer(*second->a))) std::swap(first, second);
        if (work(*first) < Work::NeedsAx && work(*second) >= Work::NeedsAx) std::swap(first, second);
        // (`h << 8 | l`: the high byte first)
        const bool of_bytes = op == Mop::Or && size == 2 && second == e.a && second->op == Op::Shl && second->b->op == Op::Constant && second->b->value == 8;
        if (of_bytes && work(*first) == Work::Some && work(*second) == Work::Some) std::swap(first, second);
        Operand kept;
        if (work(*first) >= Work::NeedsAx && work(*second) >= Work::NeedsAx) {
            if (!has_call(e) || of_bytes) std::swap(first, second);   // the left one first, unless there are calls
            kept = fresh(*first);
            if (has_call(*second) && size == 2) {   // (it is put into the frame when it is ready, not at every step)
                const Reg ready = temp(kWords);
                emit(Mop::Mov, 2, in(ready), kept);
                kept = in(ready);
            }
            const Operand t = fresh(*second, like, allowed);
            emit(op, size, t, kept);
            return t;
        }
        const Operand t = fresh(*first, like, allowed);
        emit(op, size, t, value(*second));
        return t;
    }

    // How it is multiplied by a small number for speed; empty when it is not.
    std::vector<Doubling> steps_for(const Node& e) const {
        const bool later = f_.processor < 1 && !is_pair(e.type);   // (early_processors.cpp does it)
        return later || f_.favour_size || e.b->op != Op::Constant ? std::vector<Doubling>{} : doublings_for(e.b->value);
    }

    Operand product(const Node& e, Reg like, RegSet allowed) {
        const int size = size_of(e.type);
        if (size != 2) throw NotYet("a product of bytes");
        if (e.b->op == Op::Constant) {
            // (a number below 0: the other sign's product, and that turned over)
            if (const auto over = static_cast<std::int16_t>(e.b->value); over < 0 && over != INT16_MIN && (over >= -15 || power_of_two(-over))) {
                Node number = *e.b, other = e;
                number.value = -over;
                other.b = &number;
                const Operand t = number.value == 1 ? fresh(*e.a, like, allowed) : fresh(other, like, allowed);
                emit(Mop::Neg, 2, t);
                return t;
            }
            if (const auto n = power_of_two(e.b->value)) {
                if (*n == 8 && (allowed & kBytes)) {
                    Node by = *e.b, shift = e;
                    by.value = 8;
                    shift.op = Op::Shl;
                    shift.b = &by;
                    return shifted_by_byte(shift, like, allowed);
                }
                const Operand t = fresh(*e.a, like, allowed);
                if (*n) emit(Mop::Shl, 2, t, immediate(*n));
                return t;
            }
            if (const auto steps = steps_for(e); !steps.empty()) {
                const Operand t = fresh(*e.a, like, allowed), once = in(temp(kWords));
                emit(Mop::Mov, 2, once, t);
                for (const Doubling& step : steps) {
                    emit(Mop::Shl, 2, t, immediate(step.times));
                    if (step.adds != 0) emit(step.adds > 0 ? Mop::Add : Mop::Sub, 2, t, once);
                }
                return t;
            }
            const Operand from = value(*e.a);
            if (from.is_immediate()) throw NotYet("a product of two numbers");
            const Reg t = temp(allowed, like);
            emit(Mop::ImulBy, 2, in(t), from, immediate(low_word(e.b->value)));
            return in(t);
        }
        const Node *left = e.a, *right = e.b;
        if (left->op == Op::GlobalAddress || left->op == Op::CodeAddress || left->op == Op::SegmentOf) std::swap(left, right);
        if (work(*left) >= Work::NeedsAx && work(*right) == Work::None) std::swap(left, right);   // `a * b * c`
        if (work(*left) >= Work::Some) {
            const Operand l = in_a_register(*left);
            put(AX, *right);
            emit(is_signed(e.type) ? Mop::Imul : Mop::Mul, 2, l);
        } else {
            put(AX, *right);
            emit(is_signed(e.type) ? Mop::Imul : Mop::Mul, 2, value(*left));
        }
        return taken(AX, like, allowed);
    }

    Operand quotient(const Node& e, Reg like, RegSet allowed) {
        const bool with_sign = is_signed(e.type), wants_rest = e.op == Op::Mod;
        if (size_of(e.type) != 2) throw NotYet("a quotient of bytes");
        if (e.b->op == Op::Constant) {
            if (const auto n = power_of_two(e.b->value); n && (!with_sign || (e.b->value > 0 && !(wants_rest && f_.processor < 1)))) {
                if (!with_sign) {
                    const Operand t = fresh(*e.a, like, allowed);
                    if (wants_rest) emit(Mop::And, 2, t, immediate(low_word(e.b->value - 1)));
                    else if (*n) emit(Mop::Shr, 2, t, immediate(*n));
                    return t;
                }
                const Operand mask = immediate(low_word(e.b->value - 1));
                put(AX, *e.a);
                emit(Mop::Cwd, 2);
                if (wants_rest) {
                    emit(Mop::Xor, 2, in(AX), in(DX));
                    emit(Mop::Sub, 2, in(AX), in(DX));
                    emit(Mop::And, 2, in(AX), mask);
                    emit(Mop::Xor, 2, in(AX), in(DX));
                    emit(Mop::Sub, 2, in(AX), in(DX));
                } else {
                    if (*n == 1) emit(Mop::Sub, 2, in(AX), in(DX));
                    else {
                        emit(Mop::And, 2, in(DX), mask);
                        emit(Mop::Add, 2, in(AX), in(DX));
                    }
                    if (*n) emit(Mop::Sar, 2, in(AX), immediate(*n));
                }
                return taken(AX, like, allowed);
            }
        }
        Operand by;
        bool ready = false;
        const Node& of = *e.a;
        const bool number_first = e.in_place || (of.op == Op::Load && of.a->op == Op::LocalAddress && !register_at(*of.a));
        if ((value_is_number(*e.b) && !number_first) || (by_number(*e.b) && work(of) == Work::None)) {   // what is divided is there first
            if (of.op == Op::Load && size_of(of.type) == 2 && !register_at(*of.a) && of.a->op != Op::GlobalAddress && work(*of.a) < Work::NeedsAx) {
                const Operand m = place(*of.a, of.is_volatile);
                by = in_a_register(*e.b, CX);
                emit(Mop::Mov, 2, in(AX), m);
            } else {
                put(AX, of);
                by = in_a_register(*e.b, CX);
            }
            if (with_sign) emit(Mop::Cwd, 2);
            else emit(Mop::Sub, 2, in(DX), in(DX));
            emit(with_sign ? Mop::Idiv : Mop::Div, 2, by);
            return taken(wants_rest ? DX : AX, like, allowed);
        }
        if (work(*e.b) >= Work::Some || value_is_number(*e.b)) {
            by = in_a_register(*e.b, CX);
            ready = true;
        }
        if (with_sign) {
            put(AX, *e.a);
            emit(Mop::Cwd, 2);
        } else {
            const bool first = !ready && work(*e.a) == Work::None;
            if (first) emit(Mop::Sub, 2, in(DX), in(DX));
            put(AX, *e.a);
            if (!first) emit(Mop::Sub, 2, in(DX), in(DX));
        }
        if (!ready) by = value(*e.b);
        emit(with_sign ? Mop::Idiv : Mop::Div, 2, by);
        return taken(wants_rest ? DX : AX, like, allowed);
    }
    static bool value_is_number(const Node& e) {
        return e.op == Op::Constant || e.op == Op::GlobalAddress || e.op == Op::CodeAddress || e.op == Op::SegmentOf;
    }

    // The count of a shift in CL. What the shift works on may be in any other register by then.
    void count_in_cl(const Node& count) {
        Operand from;
        if (count.op == Op::Constant) from = immediate(count.value & 31);
        else if (count.op == Op::Load && !register_at(*count.a)) from = place(*count.a, count.is_volatile);
        else {
            from = in_a_register(count);
            if (from.part == Operand::Part::Word) {
                emit(Mop::Mov, 2, in(CX), from);
                return;
            }
        }
        emit(Mop::Mov, 1, in(CX, Operand::Part::Low), from).whole = true;
    }
    static bool rotates(Op op) { return op == Op::RotateLeft || op == Op::RotateRight; }
    static Mop shift_of(const Node& e, Op op) {
        if (rotates(op)) return op == Op::RotateLeft ? Mop::Rol : Mop::Ror;
        return op == Op::Shl ? Mop::Shl : is_signed(e.type) ? Mop::Sar : Mop::Shr;
    }

    Operand shifted(const Node& e, Reg like, RegSet allowed) {
        const int size = size_of(e.type);
        const Mop op = shift_of(e, e.op);
        if (size == 2 && !rotates(e.op) && e.b->op == Op::Constant && (e.b->value & 31) == 8 && (allowed & kBytes)) return shifted_by_byte(e, like, allowed);
        if (e.b->op == Op::Constant) {
            const Operand t = fresh(*e.a, like, allowed);
            emit(op, size, t, immediate(e.b->value & 31));
            return t;
        }
        if (work(*e.b) >= Work::Some) {
            const Operand n = in_a_register(*e.b, CX);
            const Operand t = fresh(*e.a, like, allowed);
            emit(Mop::Mov, n.part == Operand::Part::Word ? 2 : 1, n.part == Operand::Part::Word ? in(CX) : in(CX, Operand::Part::Low), n).whole = true;
            emit(op, size, t, in(CX, Operand::Part::Low));
            return t;
        }
        const Operand t = fresh(*e.a, like, allowed);
        count_in_cl(*e.b);
        emit(op, size, t, in(CX, Operand::Part::Low));
        return t;
    }

    // A word shifted by 8: one half goes to the other.
    Operand shifted_by_byte(const Node& e, Reg like, RegSet allowed) {
        const auto low = [](Reg r) { return in(r, Operand::Part::Low); };
        const auto high = [](Reg r) { return in(r, Operand::Part::High); };
        if (e.op == Op::Shr && is_signed(e.type)) {
            emit(Mop::Mov, 2, in(AX), fresh(*e.a, AX));
            emit(Mop::Mov, 1, low(AX), high(AX)).whole = true;
            emit(Mop::Cbw, 2);
            return taken(AX, like, allowed);
        }
        const bool left = e.op == Op::Shl;
        const Node* source = e.a;
        while (source->op == Op::Cast) source = source->a;
        if (left && source->op == Op::Load && !source->is_volatile && !register_at(*source->a) && !pair_at(*source->a)) {   // only its low byte is read
            const Reg t = temp(static_cast<RegSet>(allowed & kBytes), like);
            const Operand m = place(*source->a, false);
            const bool of_frame = m.local >= 0 || (m.base != kNoReg && m.index == kNoReg);
            if (of_frame) emit(Mop::Sub, 1, low(t), low(t)).whole = true;
            emit(Mop::Mov, 1, high(t), m).whole = !of_frame;
            if (!of_frame) emit(Mop::Sub, 1, low(t), low(t));
            return in(t);
        }
        const Reg t = fresh(*e.a, like, static_cast<RegSet>(allowed & kBytes)).reg;
        emit(Mop::Mov, 1, left ? high(t) : low(t), left ? low(t) : high(t)).whole = true;
        emit(Mop::Sub, 1, left ? low(t) : high(t), left ? low(t) : high(t)).whole = false;
        return in(t);
    }

    // --- tests ---
    // A value whose being 0 can be asked with `cmp value, 1` and the carry.
    bool asks_zero(const Node& e, const Node*& of_what, bool& when_zero) const {
        if (e.op == Op::Not) {
            if (!asks_zero(*e.a, of_what, when_zero)) return false;
            when_zero = !when_zero;
            return true;
        }
        if (e.op == Op::Compare) {
            if (!is_zero(*e.b) || is_pair(e.a->type) || (e.relation != Relation::Equal && e.relation != Relation::NotEqual)) return false;
            of_what = e.a;
            when_zero = e.relation == Relation::Equal;
            return true;
        }
        if (e.op == Op::AndAnd || e.op == Op::OrOr || is_pair(e.type)) return false;
        of_what = &e;
        when_zero = false;
        return true;
    }
    void compare_with_one(const Node& what) {
        const Operand v = value(what);
        emit(Mop::Cmp, size_of(what.type), v.is_immediate() ? fresh(what) : v, immediate(1));   // carry: it is 0
    }

    Operand truth(const Node& e, Reg like, RegSet allowed) {
        const Node* what = nullptr;
        bool when_zero = false;
        if (asks_zero(e, what, when_zero)) {
            compare_with_one(*what);
            const Reg t = temp(allowed, like);
            emit(Mop::Sbb, 2, in(t), in(t));
            emit(when_zero ? Mop::Neg : Mop::Inc, 2, in(t));
            return in(t);
        }
        if (const Node* c = asks_carry(e)) {
            const bool holds = set_carry(*c);
            const Reg t = temp(allowed, like);
            emit(Mop::Sbb, 2, in(t), in(t));
            emit(holds ? Mop::Neg : Mop::Inc, 2, in(t));
            return in(t);
        }
        const Reg t = temp(allowed, like);
        const int no = new_label(), end = new_label();
        if (e.op == Op::OrOr) {
            branch(e, no, true);
            emit(Mop::Xor, 2, in(t), in(t));
            jump(end);
            put_label(no);
            emit(Mop::Mov, 2, in(t), immediate(1));
            put_label(end);
            return in(t);
        }
        branch(e, no, false);
        emit(Mop::Mov, 2, in(t), immediate(1));
        jump(end);
        put_label(no);
        emit(Mop::Xor, 2, in(t), in(t));
        put_label(end);
        return in(t);
    }

    Operand chosen(const Node& e, Reg like, RegSet allowed) {
        const int size = size_of(e.type);
        const Node* what = nullptr;
        bool when_zero = false;
        if (size == 2 && e.b->op == Op::Constant && e.c->op == Op::Constant && asks_zero(*e.a, what, when_zero)) {
            compare_with_one(*what);   // all ones when it is 0
            const std::int32_t zero = when_zero ? e.b->value : e.c->value, other = when_zero ? e.c->value : e.b->value;
            const Reg t = temp(allowed, like);
            if (zero == 0 && low_word(other) != 1) {   // (all ones when it is not 0)
                emit(Mop::Cmc, 0);
                emit(Mop::Sbb, 2, in(t), in(t));
                if (low_word(other) != -1) emit(Mop::And, 2, in(t), immediate(low_word(other)));
                return in(t);
            }
            emit(Mop::Sbb, 2, in(t), in(t));
            if (other == 0 && low_word(zero) == 1) {
                emit(Mop::Neg, 2, in(t));
                return in(t);
            }
            if (low_word(zero - other) != -1) emit(Mop::And, 2, in(t), immediate(low_word(zero - other)));
            add_constant(in(t), other, 2);
            return in(t);
        }
        const Reg t = temp(allowed, like);
        const int no = new_label(), end = new_label();
        branch(*e.a, no, false);
        move_to(sized(t, size), *e.b);
        jump(end);
        put_label(no);
        move_to(sized(t, size), *e.c);
        put_label(end);
        return sized(t, size);
    }
    void move_to(const Operand& to, const Node& e) {
        if (is_zero(e) && size_of(e.type) == 2) emit(Mop::Xor, 2, to, to);
        else {
            const Operand v = value_is_number(e) || e.op == Op::Load ? value(e) : fresh(e, to.reg);
            emit(Mop::Mov, size_of(e.type), to, v).whole = size_of(e.type) == 1;
        }
    }

    // The place in the frame of the first parameter that is read here, or -1.
    int first_parameter(const Node& e) const {
        if (e.op == Op::Load && e.a->op == Op::LocalAddress) {
            const Local& l = f_.locals[static_cast<std::size_t>(e.a->local)];
            return l.parameter ? l.offset : -1;
        }
        for (const Node* k : {e.a, e.b, e.c})
            if (k)
                if (const int at = first_parameter(*k); at >= 0) return at;
        return -1;
    }

    // The flags for a comparison; the condition it holds under.
    Condition compare(const Node& e) {
        const Node &a = *e.a, &b = *e.b;
        const int size = size_of(a.type);
        const bool with_sign = is_signed(a.type);
        if (b.op == Op::Constant) {
            // (the variable that has just been given the number is at hand)
            if (b.local >= 0 && size == 2 && home_[static_cast<std::size_t>(b.local)] != kNoReg && a.op == Op::Load && work(a) == Work::None && !register_at(*a.a)) {
                const Operand x = value(a);
                emit(Mop::Cmp, size, x, in(home_[static_cast<std::size_t>(b.local)]));
                return condition_of(e.relation, with_sign);
            }
            if (b.value == 0) {
                test(a, with_sign && e.relation != Relation::Equal && e.relation != Relation::NotEqual);
                return condition_of(e.relation, with_sign);
            }
            Operand v = value(a);
            if (v.is_immediate()) v = fresh(a);
            emit(Mop::Cmp, size, v, value(b)).of_variable = v.is_register() && is_virtual(v.reg) && of(v.reg).local >= 0;
            return condition_of(e.relation, with_sign);
        }
        const auto widened = [](const Node& n) { return n.op == Op::Cast && size_of(n.type) == 2 && size_of(n.a->type) == 1; };
        if (widened(a) != widened(b)) {   // a byte made a word is in a register anyway
            const bool turned = widened(b);
            const Node &wide = turned ? b : a, &other = turned ? a : b;
            if (work(wide) != Work::Calls && other.op == Op::Load && work(other) == Work::None && !register_at(*other.a)) {
                const Operand x = in_a_register(wide);
                emit(Mop::Cmp, size, x, value(other));
                return condition_of(turned ? swapped(e.relation) : e.relation, with_sign);
            }
        }
        const auto homed = [&](const Node& n) { return n.op == Op::Load && register_at(*n.a); };
        if (size == 1) {
            const auto passed = [&](const Node& n) {
                const Node& x = n.op == Op::Cast ? *n.a : n;
                return x.op == Op::Load && x.a->op == Op::LocalAddress && f_.locals[static_cast<std::size_t>(x.a->local)].passed >= 0 ? x.a->local : -1;
            };
            const auto of_module = [](const Node& n) { return n.op == Op::Load && n.a->op == Op::GlobalAddress && n.a->type != Type::Far; };
            const bool by_register = std::count_if(f_.locals.begin(), f_.locals.end(), [](const Local& l) { return l.passed >= 0; }) > 1 ||
                                std::any_of(f_.body.begin(), f_.body.end(), [&](const Step& s) { return s.value && has_call(*s.value); });
            const bool turned = passed(b) >= 0;
            const Node &one = turned ? b : a, &other = turned ? a : b;
            if (passed(one) >= 0 && of_module(other)) {
                const auto condition = condition_of(turned ? swapped(e.relation) : e.relation, with_sign);
                if (one.op == Op::Load && !homed(one)) {   // the one that was passed is in the frame, and the other is read
                    const Operand y = in_a_register(other);
                    emit(Mop::Cmp, 1, value(one), y);
                    return condition;
                }
                if (by_register && home_[static_cast<std::size_t>(passed(one))] != kNoReg) {
                    const Operand x = value(one);
                    emit(Mop::Cmp, 1, x, value(other));
                    return condition;
                }
            }
        }
        const auto in_homes = [&](const Node& n) {   // memory reached through registers that hold variables
            Parts p;
            take_apart(*n.a, p);
            return !p.far_base && !p.terms.empty() && std::all_of(p.terms.begin(), p.terms.end(), [&](const Node* t) { return homed(*t); });
        };
        const auto read_only = [&](const Node& n) { return n.op == Op::Load && !homed(n) && work(n) != Work::Calls; };
        if (read_only(a) && read_only(b) && (work(a) == Work::None) != (work(b) == Work::None) && !in_homes(a) && !in_homes(b)) {
            // the one that is simply read is read, and compared with the other where it lies
            const bool turned = work(a) == Work::None;
            const Node &far = turned ? b : a, &near = turned ? a : b;
            const bool place_first = work(far) >= Work::NeedsAx;
            Operand x = place_first ? value(far) : Operand{};
            const Operand y = in_a_register(near);
            if (!place_first) x = value(far);
            emit(Mop::Cmp, size, x, y);
            return condition_of(turned ? swapped(e.relation) : e.relation, with_sign);
        }
        if (read_only(a) && read_only(b) && work(a) == Work::Some && work(b) == Work::Some && !in_homes(a) && !in_homes(b)) {
            // both have to be reached: the one from the earlier parameter is read
            const int x = first_parameter(*a.a), y = first_parameter(*b.a);
            if (x >= 0 && y >= 0 && y < x) {
                const Operand v = in_a_register(b);
                emit(Mop::Cmp, size, value(a), v);
                return condition_of(e.relation, with_sign);
            }
        }
        // (what was worked out comes first, and a variable's register comes before a place in the frame)
        const auto called = [&](const Node& n) { return homed(n) && from_call_[static_cast<std::size_t>(n.a->local)]; };
        const auto comes_first = [&](const Node& n, const Operand& x, const Node& other) {
            if (size != 2) return false;
            if (n.op != Op::Load) return x.is_memory() || x.is_register();
            return called(n) && !called(other) && (x.is_register() || (x.is_memory() && x.local >= 0));
        };
        if (work(b) >= Work::NeedsAx || (work(b) == Work::Some && work(a) == Work::None)) {
            const Operand y = in_a_register(b);
            Operand x = value(a);
            if (x.is_immediate()) x = fresh(a);
            if (comes_first(b, x, a)) {
                emit(Mop::Cmp, size, y, x);
                return condition_of(swapped(e.relation), with_sign);
            }
            emit(Mop::Cmp, size, x, y);
            return condition_of(e.relation, with_sign);
        }
        if (homed(b) && !homed(a)) {   // the one in memory beside the one in a register
            const Operand y = value(b);
            const Operand x = value(a);
            if (comes_first(b, x, a) || (at_bottom_ && x.is_memory())) {
                emit(Mop::Cmp, size, y, x);
                return condition_of(swapped(e.relation), with_sign);
            }
            if (!x.is_immediate()) {
                emit(Mop::Cmp, size, x, y);
                return condition_of(e.relation, with_sign);
            }
        }
        if (a.op == Op::Add && b.op == Op::Add && size == 2 && work(a) == Work::Some && work(b) == Work::Some) {   // two sums: the second first
            const Operand y = in_a_register(b);
            emit(Mop::Cmp, size, y, value(a));
            return condition_of(swapped(e.relation), with_sign);
        }
        const Operand x = in_a_register(a);
        const Operand y = value(b);
        if ((at_bottom_ && homed(a) && !homed(b)) || comes_first(a, y, b)) {
            emit(Mop::Cmp, size, x, y);
            return condition_of(e.relation, with_sign);
        }
        if (y.is_immediate()) {
            emit(Mop::Cmp, size, x, y);
            return condition_of(e.relation, with_sign);
        }
        emit(Mop::Cmp, size, y, x);
        return condition_of(swapped(e.relation), with_sign);
    }

    // The flags for a value beside 0; `by_sign`: whether it is over or under 0 is asked too.
    void test(const Node& e, bool by_sign = false) {
        const int size = size_of(e.type);
        if (is_pair(e.type)) {
            const Pair p = pair(e);
            const Reg t = temp(kWords, AX);
            emit(Mop::Mov, 2, in(t), p.high);
            emit(Mop::Or, 2, in(t), p.low);
            return;
        }
        // (half of a word has its sign elsewhere: the word is worked out)
        if (e.op == Op::And && !(by_sign && size == 2 && e.b->op == Op::Constant)) {
            const Node &a = *e.a, &b = *e.b;
            if (b.op == Op::Constant) {
                const auto v = static_cast<std::uint32_t>(b.value) & (size == 1 ? 0xFFu : 0xFFFFu);
                if (size == 2 && a.op == Op::Load && !register_at(*a.a) && (v < 0x100 || (v & 0xFF) == 0)) {
                    const bool high = v >= 0x100;
                    const Operand m = place(*a.a, a.is_volatile);
                    emit(Mop::Test, 1, high ? further(m, 1) : m, immediate(static_cast<std::int8_t>(high ? v >> 8 : v)));
                    return;
                }
                Operand x = value(a);
                if (x.is_immediate()) x = fresh(a);
                emit(Mop::Test, size, x, value(b));
                return;
            }
            const Node *first = &b, *second = &a;
            if (work(*first) < work(*second)) std::swap(first, second);
            const Operand r = in_a_register(*first);
            Operand x = value(*second);
            if (x.is_immediate()) emit(Mop::Test, size, r, x);
            else emit(Mop::Test, size, x, r);
            return;
        }
        Operand v = value(e);
        if (v.is_immediate()) v = fresh(e);
        if (v.is_memory()) emit(Mop::Cmp, size, v, immediate(0));
        else emit(Mop::Or, size, v, v);
    }

    void branch(const Node& e, int label, bool when) {
        switch (e.op) {
        case Op::Not: branch(*e.a, label, !when); return;
        case Op::AndAnd:
        case Op::OrOr:
            if ((e.op == Op::OrOr) == when) {
                branch(*e.a, label, when);
                branch(*e.b, label, when);
            } else {
                const int past = new_label();
                branch(*e.a, past, !when);
                branch(*e.b, label, when);
                put_label(past);
            }
            return;
        case Op::Comma:
            evaluate(*e.a);
            branch(*e.b, label, when);
            return;
        case Op::Compare: {
            if (is_pair(e.a->type)) {
                branch_on_pairs(e, label, when);
                return;
            }
            const Condition c = compare(e);
            jump_if(when ? c : opposite(c), label);
            return;
        }
        default:
            test(e);
            jump_if(when ? Condition::NotEqual : Condition::Equal, label);
        }
    }

    // Which of two values in memory Microsoft C 8 loads to compare them: a variable of the module rather than a local, that rather than a part
    // of a record, and what a pointer leads to last. 0: it has to be worked out.
    int nearness(const Node& e) const {
        if (e.op != Op::Load || work(e) >= Work::NeedsAx) return 0;
        const Node* a = e.a;
        while (a->op == Op::Add && a->b->op == Op::Constant) a = a->a;
        if (a->op == Op::GlobalAddress) return 4;
        if (a->op == Op::LocalAddress) return f_.locals[static_cast<std::size_t>(a->local)].is_record ? 2 : 3;
        return 1;
    }
    void branch_on_pairs(const Node& e, int label, bool when) {
        const Node &a = *e.a, &b = *e.b;
        const Relation r = when ? e.relation : opposite(e.relation);
        if (b.op == Op::Constant && b.value == 0 && (r == Relation::Equal || r == Relation::NotEqual)) {
            test(a);
            jump_if(condition_of(r, false), label);
            return;
        }
        if (b.op == Op::Constant && b.value == 0 && is_signed(a.type) && (r == Relation::Less || r == Relation::GreaterEqual)) {   // the sign is in the high half
            const Operand high = pair(a).high;
            if (high.is_memory()) emit(Mop::Cmp, 2, high, immediate(0));
            else emit(Mop::Or, 2, high, high);
            jump_if(condition_of(r, true), label);
            return;
        }
        Pair x, y = {};
        bool turned = false;   // the memory of the second beside the registers of the first
        const bool number = b.op == Op::Constant;
        if (number) {
            y = pair(b);
            x = a.op == Op::Load && work(a) == Work::None ? pair(a) : fresh_pair(a);
        } else if (const int first = nearness(a), second = nearness(b); first == 0 && second == 0) {
            y = fresh_pair(b);
            x = fresh_pair(a);
        } else if (first == 0 || second == 0) {   // what is worked out is in registers, and first
            turned = first != 0;
            x = fresh_pair(turned ? b : a);
            y = pair(turned ? a : b);
        } else {
            turned = first >= second;
            y = fresh_pair(turned ? a : b);
            x = pair(turned ? b : a);
        }
        const bool with_sign = is_signed(a.type);
        const int past = new_label();
        const Relation s = turned ? swapped(r) : r;
        if (s == Relation::Equal || s == Relation::NotEqual) {
            emit(Mop::Cmp, 2, x.low, y.low).of_halves = true;
            jump_if(Condition::NotEqual, s == Relation::Equal ? past : label);
            emit(Mop::Cmp, 2, x.high, y.high).of_halves = true;
            jump_if(condition_of(s, false), label);
        } else {
            const bool less = s == Relation::Less || s == Relation::LessEqual;
            // No low half is above FFFFh and none is below 0: then the high halves say it alone.
            const bool needs_low = !number || a.is_volatile || (!with_sign && b.value == 0) || low_word(b.value) != (s == Relation::Greater || s == Relation::LessEqual ? -1 : 0);
            if (!needs_low) {
                const bool when_same = s == Relation::LessEqual || s == Relation::GreaterEqual, is_below_one = !with_sign && high_word(b.value) == 0;
                emit(Mop::Cmp, 2, x.high, y.high);
                if (is_below_one) jump_if(less ? Condition::Equal : Condition::NotEqual, label);
                else {
                    // (two jumps where one would do, as Microsoft C 8 has them)
                    if (!when_same || !f_.shortest) jump_if(condition_of(less ? Relation::Less : Relation::Greater, with_sign), label);
                    if (when_same) jump_if(condition_of(s, with_sign), label);
                }
                put_label(past);
                return;
            }
            emit(Mop::Cmp, 2, x.high, y.high).of_halves = true;
            if (number && !with_sign && high_word(b.value) == 0) jump_if(Condition::NotEqual, less ? past : label);   // (nothing is below 0)
            else {
                jump_if(condition_of(less ? Relation::Less : Relation::Greater, with_sign), label);
                jump_if(condition_of(less ? Relation::Greater : Relation::Less, with_sign), past);
            }
            emit(Mop::Cmp, 2, x.low, y.low).of_halves = true;
            Condition c = condition_of(s, false);
            if (number && low_word(b.value) == 0) c = c == Condition::Above ? Condition::NotEqual : c == Condition::BelowEqual ? Condition::Equal : c;
            jump_if(c, label);
        }
        put_label(past);
    }

    // --- values of 4 bytes ---
    Pair pair(const Node& e) {
        if (e.op == Op::Constant) return {immediate(low_word(e.value)), immediate(high_word(e.value))};
        if (e.op == Op::Load) {
            if (const auto halves = pair_at(*e.a)) return *halves;
            const Operand m = place(*e.a, e.is_volatile);
            return {m, further(m, 2)};
        }
        if (e.op == Op::Cast && is_pair(e.a->type)) return pair(*e.a);
        if (e.op == Op::MakeFar && e.a->op == Op::Constant && e.b->op == Op::Constant) return {immediate(low_word(e.b->value)), immediate(low_word(e.a->value))};
        if ((e.op == Op::GlobalAddress || e.op == Op::CodeAddress) && e.type == Type::Far) return {address_of(e.symbol, e.value), segment_of(e.symbol)};
        return fresh_pair(e);
    }
    Pair fresh_pair(const Node& e) {
        if (e.op == Op::Cast && is_pair(e.a->type)) return fresh_pair(*e.a);
        const auto copy = [&](const Pair& from) {
            const Reg low = temp(kWords, AX), high = temp(kWords, DX);
            // (the high half's memory may be reached through what the low half goes to: both are read before either is given a register of that)
            if (from.low.is_immediate() && from.low.symbol == 0 && from.low.value == 0) emit(Mop::Xor, 2, in(low), in(low));
            else emit(Mop::Mov, 2, in(low), from.low);
            if (from.high.is_constant() && from.high.value == 0) emit(Mop::Sub, 2, in(high), in(high));
            else emit(Mop::Mov, 2, in(high), from.high);
            return Pair{in(low), in(high)};
        };
        switch (e.op) {
        case Op::Constant: case Op::Load: case Op::GlobalAddress: case Op::CodeAddress: return copy(pair(e));
        case Op::Assign: case Op::Update: return copy(change_pair(e, true));
        case Op::Cast: {
            const Node& a = *e.a;
            if (e.type == Type::Far) throw NotYet("a number as a far pointer");
            if (is_signed(a.type)) {
                if (size_of(a.type) == 1) {
                    emit(Mop::Mov, 1, in(AX, Operand::Part::Low), value(a)).whole = true;
                    emit(Mop::Cbw, 2);
                } else put(AX, a);
                emit(Mop::Cwd, 2);
                return copy({in(AX), in(DX)});
            }
            const Node* plain = &a;
            while (plain->op == Op::Cast && size_of(plain->a->type) == 2) plain = plain->a;
            if (size_of(a.type) == 2 && work(a) == Work::None && plain->op != Op::GlobalAddress) {   // (an address goes to AX first)
                const Reg high = temp(kWords, DX);
                emit(Mop::Sub, 2, in(high), in(high));
                return {fresh(a, AX), in(high)};
            }
            Operand low;
            if (size_of(a.type) == 1) {
                Node wide = e;
                wide.type = Type::U16;
                low = converted(wide, AX, kWords);
            } else low = fresh(a, AX);
            const Reg high = temp(kWords, DX);
            emit(Mop::Sub, 2, in(high), in(high));
            return {low, in(high)};
        }
        case Op::Negate: {
            const Pair p = fresh_pair(*e.a);
            emit(Mop::Neg, 2, p.low);
            emit(Mop::Adc, 2, p.high, immediate(0));
            emit(Mop::Neg, 2, p.high);
            return p;
        }
        case Op::Absolute: {
            const Pair p = fresh_pair(*e.a);
            const int done = new_label();
            emit(Mop::Or, 2, p.high, p.high);
            jump_if(Condition::GreaterEqual, done);
            emit(Mop::Neg, 2, p.low);
            emit(Mop::Adc, 2, p.high, immediate(0));
            emit(Mop::Neg, 2, p.high);
            put_label(done);
            return p;
        }
        case Op::RotateLeft: case Op::RotateRight: {     // (the value in DX:AX, the places in CL: a loop, or a routine of the library)
            const bool always = e.b->op == Op::Constant;
            if (always && (e.b->value & 31) == 0) return fresh_pair(*e.a);
            const bool ready = work(*e.b) != Work::None;
            Operand count;
            if (ready) count = in_a_register(*e.b);
            const Pair p = ready || work(*e.a) != Work::None ? fresh_pair(*e.a) : pair(*e.a);
            emit(Mop::Mov, 2, in(AX), p.low);
            emit(Mop::Mov, 2, in(DX), p.high);
            if (ready) emit(Mop::Mov, size_of(e.b->type) == 1 ? 1 : 2, in(CX, size_of(e.b->type) == 1 ? Operand::Part::Low : Operand::Part::Word), count).whole = true;
            else count_in_cl(*e.b);
            if (!f_.favour_size) {
                const int again = new_label(), next = new_label(), end = always ? -1 : new_label();
                write(rotated_by_cl(e.op == Op::RotateLeft, again, next, end));
                return copy({in(AX), in(DX)});
            }
            Ins& ins = emit(Mop::Call, 0);
            ins.symbol = e.symbol;
            ins.far_call = f_.far_routines;
            ins.takes = static_cast<RegSet>(bit(AX) | bit(DX) | bit(CX));
            return copy({in(AX), in(DX)});
        }
        case Op::Complement: {
            const Pair p = fresh_pair(*e.a);
            emit(Mop::Not, 2, p.low);
            emit(Mop::Not, 2, p.high);
            return p;
        }
        case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: {
            if (e.type == Type::Far) {   // only the offset
                const Pair p = fresh_pair(*e.a);
                if (e.b->op == Op::Constant && e.op == Op::Add) add_constant(p.low, e.b->value, 2);
                else emit(e.op == Op::Sub ? Mop::Sub : Mop::Add, 2, p.low, size_of(e.b->type) == 4 ? pair(*e.b).low : value(*e.b));
                return p;
            }
            const Node *first = e.a, *second = e.b;
            if (e.op != Op::Sub && second->op != Op::Constant) {
                if (work(*first) <= work(*second)) std::swap(first, second);
            }
            if (e.op == Op::Or && second->op == Op::Constant && high_word(second->value) == 0 && first->op == Op::MakeFar && first->b->op == Op::Constant && first->b->value == 0) {
                const Reg low = temp(kWords, AX), high = temp(kWords, DX);   // `(long)s << 16 | 5`
                emit(Mop::Mov, 2, in(low), immediate(low_word(second->value)));
                emit(Mop::Mov, 2, in(high), value(*first->a));
                return {in(low), in(high)};
            }
            Pair q;
            const bool simple = second->op == Op::Constant || (second->op == Op::Load && work(*second) == Work::None);
            if (!simple && work(*second) >= Work::NeedsAx) q = fresh_pair(*second);
            const Pair p = fresh_pair(*first);
            if (simple || work(*second) < Work::NeedsAx) q = pair(*second);
            combine(e.op, p, q);
            return p;
        }
        case Op::Mul: {
            if (const auto steps = steps_for(e); !steps.empty()) {
                const Pair p = fresh_pair(*e.a);
                const Pair once = {in(temp(kWords, CX)), in(temp(kWords, BX))};
                emit(Mop::Mov, 2, once.low, p.low);
                emit(Mop::Mov, 2, once.high, p.high);
                for (const Doubling& step : steps) {
                    for (int n = 0; n < step.times; ++n) combine(Op::Add, p, p);
                    if (step.adds != 0) combine(step.adds > 0 ? Op::Add : Op::Sub, p, once);
                }
                return p;
            }
            if (const auto how = words_multiplied(e)) {   // two words: the processor's own product is 4 bytes
                Node left = *e.a, right = *e.b;
                for (Node* n : {&left, &right}) {
                    if (n->op == Op::Constant) n->type = Type::I16;
                    else if (size_of(n->a->type) == 2) *n = Node(*n->a);
                    else n->type = Type::I16;
                }
                const bool ready = work(left) != Work::None;
                Operand l;
                if (ready) l = in_a_register(left);
                put(AX, right);
                if (!ready) l = value(left);
                emit(*how, 2, l);
                return copy({in(AX), in(DX)});
            }
            [[fallthrough]];
        }
        case Op::Div: case Op::Mod: {
            const bool second = e.op != Op::Mul || e.b->op == Op::Constant;   // (the one pushed first)
            push(second ? *e.b : *e.a);
            push(second ? *e.a : *e.b);
            call_routine(LongForm::Values, operator_of(e.op, e.type), 0);
            out_.code.back().without_sign = !is_signed(e.type);
            out_.code.back().divides_late = e.divides_late;
            return copy({in(AX), in(DX)});
        }
        case Op::Shl: case Op::Shr: {
            const int n = e.b->op == Op::Constant ? e.b->value & 31 : 0;
            const bool left = e.op == Op::Shl, with_sign = is_signed(e.type);
            if (n >= 16 || (n > 1 && !f_.favour_size)) {
                const Pair p = pair(*e.a);
                if (n < 16) {
                    emit(Mop::Mov, 2, in(AX), p.low);
                    emit(Mop::Mov, 2, in(DX), p.high);
                    write(shifted_by(n, left, with_sign));
                } else if (left) {
                    emit(Mop::Mov, 2, in(AX), p.low);
                    if (n == 17) emit(Mop::Add, 2, in(AX), in(AX));
                    else if (n > 17) emit(Mop::Shl, 2, in(AX), immediate(n - 16));
                    emit(Mop::Mov, 2, in(DX), in(AX));
                    emit(Mop::Sub, 2, in(AX), in(AX));
                } else {
                    if (n == 16 && !with_sign) {
                        Operand high = p.high;
                        if (high.is_register()) {
                            high = in(temp(kWords, AX));
                            emit(Mop::Mov, 2, high, p.high);
                        }
                        emit(Mop::Sub, 2, in(DX), in(DX));
                        emit(Mop::Mov, 2, in(AX), high);
                        return copy({in(AX), in(DX)});
                    }
                    emit(Mop::Mov, 2, in(AX), p.high);
                    if (n > 16) emit(with_sign ? Mop::Sar : Mop::Shr, 2, in(AX), immediate(n - 16));
                    if (with_sign) emit(Mop::Cwd, 2);
                    else emit(Mop::Sub, 2, in(DX), in(DX));
                }
                return copy({in(AX), in(DX)});
            }
            if (n != 1 && n < 16) {
                const bool ready = work(*e.b) != Work::None;
                Operand count;
                if (ready) count = in_a_register(*e.b);
                const Pair p = ready || work(*e.a) != Work::None ? fresh_pair(*e.a) : pair(*e.a);
                emit(Mop::Mov, 2, in(AX), p.low);
                emit(Mop::Mov, 2, in(DX), p.high);
                if (ready) emit(Mop::Mov, size_of(e.b->type) == 1 ? 1 : 2, in(CX, size_of(e.b->type) == 1 ? Operand::Part::Low : Operand::Part::Word), count).whole = true;
                else count_in_cl(*e.b);
                if (!f_.favour_size) {
                    const int again = new_label(), end = new_label();
                    write(shifted_by_cl(left, with_sign, again, end));
                    return copy({in(AX), in(DX)});
                }
                call_routine(LongForm::Values, operator_of(e.op, e.type), static_cast<RegSet>(bit(AX) | bit(DX) | bit(CX)));
                return copy({in(AX), in(DX)});
            }
            const Pair p = fresh_pair(*e.a);   // (once)
            if (left) {
                emit(Mop::Add, 2, p.low, p.low);
                emit(Mop::Adc, 2, p.high, p.high);
            } else {
                emit(with_sign ? Mop::Sar : Mop::Shr, 2, p.high, immediate(1));
                emit(Mop::Rcr, 2, p.low, immediate(1));
            }
            return p;
        }
        case Op::HugeStep: {
            const Pair p = fresh_pair(*e.a);
            step_huge(p, e);
            return p;
        }
        case Op::MakeFar: {
            const Operand low = fresh(*e.b, AX);
            if (is_zero(*e.a)) {
                const Reg high = temp(kWords, DX);
                emit(Mop::Sub, 2, in(high), in(high));
                return {low, in(high)};
            }
            return {low, fresh(*e.a, DX)};
        }
        case Op::Choose: {
            const Reg low = temp(kWords, AX), high = temp(kWords, DX);
            const int no = new_label(), end = new_label();
            const auto arm = [&](const Node& x) {
                const Pair p = pair(x);
                // (memory reached through a register the first half may be given)
                const Pair q = p.low.is_memory() && p.low.base != BP && p.low.base != kNoReg ? copy(p) : p;
                emit(Mop::Mov, 2, in(low), q.low);
                emit(Mop::Mov, 2, in(high), q.high);
            };
            branch(*e.a, no, false);
            arm(*e.b);
            jump(end);
            put_label(no);
            arm(*e.c);
            put_label(end);
            return {in(low), in(high)};
        }
        case Op::Comma: evaluate(*e.a); return fresh_pair(*e.b);
        case Op::Call: call(e); return copy({in(AX), in(DX)});
        default: break;
        }
        throw NotYet("an operator of 4 bytes");
    }
    // How two words made wider are multiplied, when both are.
    static std::optional<Mop> words_multiplied(const Node& e) {
        const auto fits = [](const Node& n, bool with_sign) {
            if (n.op == Op::Constant) return with_sign ? n.value >= -0x8000 && n.value <= 0x7FFF : n.value >= 0 && n.value <= 0xFFFF;
            if (n.op != Op::Cast || size_of(n.a->type) > 2) return false;
            return size_of(n.a->type) == 1 ? with_sign || !is_signed(n.a->type) : is_signed(n.a->type) == with_sign;
        };
        if (fits(*e.a, true) && fits(*e.b, true)) return Mop::Imul;
        if (fits(*e.a, false) && fits(*e.b, false)) return Mop::Mul;
        return std::nullopt;
    }
    void write(const std::vector<Ins>& code) { out_.code.insert(out_.code.end(), code.begin(), code.end()); }
    static LongOperator operator_of(Op op, Type type) {
        const bool with_sign = is_signed(type);
        switch (op) {
        case Op::Mul: return LongOperator::Mul;
        case Op::Div: return with_sign ? LongOperator::Div : LongOperator::UnsignedDiv;
        case Op::Mod: return with_sign ? LongOperator::Rem : LongOperator::UnsignedRem;
        case Op::Shl: return LongOperator::Shl;
        default: return with_sign ? LongOperator::Shr : LongOperator::UnsignedShr;
        }
    }
    void call_routine(LongForm form, LongOperator op, RegSet takes) {
        Ins& ins = emit(Mop::Call, 0);
        ins.symbol = kFirstLongRoutine + long_routine(f_.far_routines, form, op);
        const bool shifts = op == LongOperator::Shl || op == LongOperator::Shr || op == LongOperator::UnsignedShr;
        if (form == LongForm::Values) ins.pops = shifts ? 0 : 8;
        else ins.pops = (shifts ? 2 : 4) + (form == LongForm::Far ? 4 : 2);
        ins.far_call = f_.far_routines;
        ins.takes = takes;
        ins.keeps_segment = shifts && form == LongForm::Values;
    }
    // Whether the instruction there reads a word of a name or of the frame into a register.
    bool read_plainly(std::size_t at) const {
        if (at >= out_.code.size()) return false;
        const Ins& ins = out_.code[at];
        return ins.op == Mop::Mov && ins.a.is_register() && ins.b.is_memory() && !ins.b.is_volatile && ins.b.index == kNoReg && (ins.b.base == kNoReg || ins.b.base == BP);
    }
    // Memory changed by one of the library's routines. False: it has to be loaded, worked out and stored.
    bool changed_by_routine(const Node& e) {
        if (e.is_volatile || pair_at(*e.a)) return false;
        Parts p;
        take_apart(*e.a, p);
        if (p.local >= 0 && (p.terms.empty() || f_.floating_stack)) return false;   // (its address is a near one: DS has to be the stack's segment)
        if (e.binary == Op::Shl || e.binary == Op::Shr) {
            if (e.b->op == Op::Constant) emit(Mop::Push, 2, immediate(e.b->value & 31));
            else {
                Node count = *e.b;
                if (size_of(count.type) > 1 && count.op == Op::Load && !register_at(*count.a)) count.type = Type::U8;
                push(count);
            }
        } else push(*e.b);
        push(*e.a);
        call_routine(e.a->type == Type::Far ? LongForm::Far : LongForm::Near, operator_of(e.binary, e.type), 0);
        return true;
    }

    void combine(Op op, const Pair& p, const Pair& q) {
        const auto each = [&](Mop low, Mop high) {
            const std::int32_t nothing = op == Op::And ? -1 : 0;   // (a half that stays as it is)
            const bool carries = op == Op::Add || op == Op::Sub;
            if (carries || !q.low.is_constant() || low_word(q.low.value) != nothing) emit(low, 2, p.low, q.low);
            if (carries || !q.high.is_constant() || low_word(q.high.value) != nothing) emit(high, 2, p.high, q.high);
        };
        switch (op) {
        case Op::Add: each(Mop::Add, Mop::Adc); break;
        case Op::Sub: each(Mop::Sub, Mop::Sbb); break;
        case Op::And: each(Mop::And, Mop::And); break;
        case Op::Or: each(Mop::Or, Mop::Or); break;
        case Op::Xor: each(Mop::Xor, Mop::Xor); break;
        default: throw NotYet("a change of 4 bytes in place");
        }
    }

    // The far pointer there moved as a HugeStep says.
    void step_huge(const Pair& p, const Node& e) {
        const bool back = e.value < 0;   // (no carry then: it went below 0)
        emit(Mop::Add, 2, p.low, immediate(e.value));
        if (e.old_value) {
            const int done = new_label();
            jump_if(back ? Condition::Below : Condition::AboveEqual, done);
            emit(back ? Mop::Sub : Mop::Add, 2, p.high, value(*e.b));
            put_label(done);
            return;
        }
        const Operand t = in(temp(kWords));
        emit(Mop::Sbb, 2, t, t);
        if (back) emit(Mop::Not, 2, t);
        emit(Mop::And, 2, t, value(*e.b));
        emit(back ? Mop::Sub : Mop::Add, 2, p.high, t);
    }

    // --- what changes memory ---
    // An Assign or Update of 1 or 2 bytes; its value, when it is wanted.
    // Whether an address is a near pointer that lies in the frame, with nothing but a number added.
    bool by_pointer(const Node& address) const {
        Parts p;
        take_apart(address, p);
        if (p.far_base || p.local >= 0 || p.terms.size() != 1) return false;
        const Node& t = *p.terms[0];
        return t.op == Op::Load && t.a->op == Op::LocalAddress && !register_at(*t.a);
    }

    // `a = -a`, `a = ~a`: done to the memory itself.
    std::optional<Operand> turned_in_place(const Node& e) {
        const Node& by = *e.b;
        if (e.is_volatile || (by.op != Op::Negate && by.op != Op::Complement) || by.a->op != Op::Load || by.a->is_volatile || by.a->type != e.type || by.type != e.type) return std::nullopt;
        if (!same_tree(*by.a->a, *e.a) || has_effect(*e.a)) return std::nullopt;
        const Operand m = place(*e.a);
        const Mop op = by.op == Op::Negate ? Mop::Neg : Mop::Not;
        const int size = std::min(size_of(e.type), 2);
        emit(op, size, m);
        if (size_of(e.type) == 4) {
            if (op == Mop::Neg) emit(Mop::Adc, 2, further(m, 2), immediate(0));
            emit(op, 2, further(m, 2));
        }
        return m;
    }

    // Memory multiplied by a number: the number is put in AX, and that is multiplied by the memory.
    std::optional<Operand> multiplied_in_place(const Node& e, bool wanted) {
        const int size = size_of(e.type);
        const Node* by = e.b;
        if (size == 1 && by->op == Op::Cast && size_of(by->type) == 1) by = by->a;
        if (e.is_volatile || by->op != Op::Mul || is_pair(by->type) || by->b->op != Op::Constant || by->b->value < 3 || power_of_two(by->b->value)) return std::nullopt;
        const Node* now = by->a;
        if (size == 1 && now->op == Op::Cast) now = now->a;
        if (now->op != Op::Load || now->is_volatile || size_of(now->type) != size || !same_tree(*now->a, *e.a) || work(*e.a) >= Work::NeedsAx) return std::nullopt;
        const Operand ax = size == 1 ? in(AX, Operand::Part::Low) : in(AX);
        emit(Mop::Mov, size, ax, immediate(size == 1 ? static_cast<std::int8_t>(by->b->value) : low_word(by->b->value))).whole = size == 1;
        const Operand m = place(*e.a);
        emit(is_signed(now->type) ? Mop::Imul : Mop::Mul, size, m);
        emit(Mop::Mov, size, m, ax);
        if (!wanted) return m;
        return size == 1 ? in(taken(AX, kNoReg, kBytes).reg, Operand::Part::Low) : taken(AX, kNoReg, kWords);
    }

    Operand change(const Node& e, bool wanted) {
        const int size = size_of(e.type);
        const auto reg = register_at(*e.a);
        if (e.op == Op::Assign) {
            if (!reg) {
                if (const auto made = multiplied_in_place(e, wanted)) return *made;
                if (!wanted)
                    if (const auto made = turned_in_place(e)) return *made;
            }
            if (reg) {
                const Operand to = sized(*reg, size);
                if (!mentions(*e.b, e.a->local)) {
                    const bool of_long = f_.locals[static_cast<std::size_t>(e.a->local)].room > 0;
                    const Operand v = value_is_number(*e.b) && !is_zero(*e.b) ? value(*e.b) : e.b->op == Op::Load ? value(*e.b) : fresh(*e.b, of_long ? kNoReg : *reg);
                    Ins& copied = emit(Mop::Mov, size, to, v);
                    copied.whole = size == 1;
                    copied.of_long = of_long;
                } else {
                    const Operand v = fresh(*e.b, *reg);
                    emit(Mop::Mov, size, to, v).whole = size == 1;
                }
                return to;
            }
            Operand v;
            if (value_is_number(*e.b)) v = value(*e.b);
            else if (e.b->op == Op::SegmentRegister) v = in(static_cast<Reg>(e.b->value));
            else if (by_pointer(*e.a) && e.b->op == Op::Load && work(*e.b) == Work::None && !register_at(*e.b->a)) {   // the pointer, then what is written
                const Operand to = place(*e.a, e.is_volatile);
                v = in_a_register(*e.b);
                emit(Mop::Mov, size, to, v);
                return v;
            } else v = in_a_register(*e.b);
            const Operand m = place(*e.a, e.is_volatile);
            emit(Mop::Mov, size, m, v);
            return v;
        }
        // Update
        if (size == 2 && !wanted && (e.binary == Op::Add || e.binary == Op::Sub) && (e.a->op == Op::LocalAddress || (e.a->op == Op::GlobalAddress && e.a->type != Type::Far)))
            if (const Node* c = asks_carry(*e.b)) {
                const Operand m = reg ? in(*reg) : place(*e.a, e.is_volatile);
                add_carry(m, *c, e.binary == Op::Sub);
                return m;
            }
        Operand v = {}, reached = {};
        if (!reg && by_pointer(*e.a) && e.b->op == Op::Load && work(*e.b) == Work::None && !register_at(*e.b->a)) reached = place(*e.a, e.is_volatile);
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        const bool number = e.b->op == Op::Constant;
        if (!number && !shifts && !(reg && (work(*e.b) == Work::None || (e.b->op == Op::Load && work(*e.b) == Work::Some)))) {
            v = value_is_number(*e.b) ? value(*e.b) : in_a_register(*e.b);
            if (size == 1 && v.is_register() && v.part == Operand::Part::Word) throw NotYet("a word added to a byte");
        }
        Operand count = {};
        if (shifts && !number && work(*e.b) >= Work::Some) count = in_a_register(*e.b, CX);
        const Operand m = reg ? sized(*reg, size) : reached.is_memory() ? reached : place(*e.a, e.is_volatile);
        Operand old;
        if (wanted && e.is_volatile) throw NotYet("the value of a volatile one changed");
        if (wanted && e.old_value) {
            old = sized(temp(size == 1 ? kBytes : kWords), size);
            emit(Mop::Mov, size, old, m).whole = size == 1;
        }
        if (shifts) {
            const Mop op = shift_of(e, e.binary);
            if (number) emit(op, size, m, immediate(e.b->value & 31));
            else {
                if (count.is_register()) {
                    const bool word = count.part == Operand::Part::Word;
                    emit(Mop::Mov, word ? 2 : 1, word ? in(CX) : in(CX, Operand::Part::Low), count).whole = true;
                } else count_in_cl(*e.b);
                emit(op, size, m, in(CX, Operand::Part::Low));
            }
        } else if (number && e.binary == Op::Add) {
            step_variable(m, e.b->value, size);
        } else {
            Mop op = Mop::Add;
            switch (e.binary) {
            case Op::Add: op = Mop::Add; break;
            case Op::Sub: op = Mop::Sub; break;
            case Op::And: op = Mop::And; break;
            case Op::Or: op = Mop::Or; break;
            case Op::Xor: op = Mop::Xor; break;
            default: throw NotYet("a change in place");
            }
            if (number || v.kind == Operand::Kind::None) v = value(*e.b);
            emit(op, size, m, v);
        }
        return wanted && e.old_value ? old : m;
    }
    static bool mentions(const Node& e, int local) {
        if (e.op == Op::LocalAddress && e.local == local) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && mentions(*k, local)) return true;
        return std::any_of(e.arguments.begin(), e.arguments.end(), [&](const Node* k) { return mentions(*k, local); });
    }

    // What `a = b = c` puts in all of them.
    static const Node& last_value(const Node& e) { return e.op == Op::Assign ? last_value(*e.b) : e; }

    // Memory behind a far pointer that is loaded, worked with and stored: the pointer is loaded once, and ES is kept in a register while a routine is called.
    std::optional<Pair> changed_where_it_is(const Node& e) {
        Parts p;
        take_apart(*e.a, p);
        if (f_.processor < 3 || !p.far_base || p.far_base->op != Op::Load || !p.terms.empty() || p.local >= 0 || p.symbol != 0 || pair_at(*p.far_base->a) || e.is_volatile) return std::nullopt;
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        const Reg r = temp(shifts && f_.favour_size ? static_cast<RegSet>(bit(SI) | bit(DI)) : static_cast<RegSet>(bit(BX) | bit(SI) | bit(DI)), BX);
        emit(Mop::Les, 2, in(r), place(*p.far_base->a, p.far_base->is_volatile));
        const std::size_t from = out_.code.size();
        held_place_ = Operand{};
        held_place_.kind = Operand::Kind::Memory;
        held_place_.segment = ES;
        held_place_.base = r;
        held_place_.value = p.value;
        const Operand m = held_place_;
        held_ = e.a;
        Node load, made;
        load.op = Op::Load;
        load.type = made.type = e.type;
        load.a = e.a;
        made.op = e.binary;
        made.a = &load;
        made.b = e.b;
        if (e.binary == Op::Mul && e.b->op != Op::Constant) std::swap(made.a, made.b);   // (what the pointer leads to is loaded last)
        const Pair v = fresh_pair(made);
        held_ = nullptr;
        const bool calls = std::any_of(out_.code.begin() + static_cast<std::ptrdiff_t>(from), out_.code.end(), [](const Ins& ins) { return ins.op == Mop::Call && !ins.keeps_segment; });
        if (calls) {
            const Reg segment = temp(kWords);
            Ins keep;
            keep.op = Mop::Mov;
            keep.size = 2;
            keep.a = in(segment);
            keep.b = in(ES);
            out_.code.insert(out_.code.begin() + static_cast<std::ptrdiff_t>(from), keep);
            emit(Mop::Mov, 2, in(ES), in(segment));
        }
        emit(Mop::Mov, 2, m, v.low);
        emit(Mop::Mov, 2, further(m, 2), v.high);
        return v;
    }

    Pair change_pair(const Node& e, bool wanted) {
        if (e.op == Op::Assign) {
            if (!wanted && !pair_at(*e.a) && e.type != Type::Far)
                if (const auto m = turned_in_place(e)) return {*m, further(*m, 2)};
            if (e.b->op == Op::HugeStep && !e.is_volatile && e.b->a->op == Op::Load && !e.b->a->is_volatile && !has_effect(*e.a) && same_tree(*e.b->a->a, *e.a)) {
                Pair p;
                if (const auto halves = pair_at(*e.a)) p = *halves;
                else {
                    p.low = place(*e.a);
                    p.high = further(p.low, 2);
                }
                step_huge(p, *e.b);
                return p;
            }
            Pair v;
            const Node* from = e.b;
            while (from->op == Op::Cast && is_pair(from->a->type)) from = from->a;
            const auto is_variable = [&](const Node& x) { return x.op == Op::Load && size_of(x.type) == 2 && register_at(*x.a).has_value(); };
            const bool numbered = from->op == Op::Or && from->b->op == Op::Constant && high_word(from->b->value) == 0 && from->a->op == Op::MakeFar && is_zero(*from->a->b) && is_variable(*from->a->a);
            if (e.b->op == Op::Constant || ((e.b->op == Op::GlobalAddress || e.b->op == Op::CodeAddress) && e.b->type == Type::Far)) v = pair(*e.b);
            else if (from->op == Op::MakeFar) {
                v.low = from->b->op == Op::Load || !value_is_number(*from->b) ? in_a_register(*from->b, AX) : value(*from->b);
                v.high = from->a->op == Op::SegmentRegister ? in(static_cast<Reg>(from->a->value)) : value_is_number(*from->a) ? value(*from->a) : in_a_register(*from->a, is_variable(*from->b) ? AX : DX);
            } else if (numbered) v = {immediate(low_word(from->b->value)), value(*from->a->a)};
            else if (from->op == Op::Cast && !is_signed(from->a->type) && is_variable(*from->a)) v = {value(*from->a), immediate(0)};
            else if (e.b->op == Op::Assign && !e.b->is_volatile && last_value(*e.b).op == Op::Constant && last_value(*e.b).value == 0) {
                change_pair(*e.b, true);
                v = {immediate(0), immediate(0)};
            } else v = fresh_pair(*e.b);
            if (const auto halves = pair_at(*e.a)) {
                const bool numbers = v.low.is_constant() && v.high.is_constant();
                emit(Mop::Mov, 2, halves->low, v.low).of_halves = numbers;
                emit(Mop::Mov, 2, halves->high, v.high).of_halves = numbers;
                return *halves;
            }
            const bool nothing = v.low.is_constant() && v.high.is_constant() && v.low.value == 0 && v.high.value == 0;
            if (nothing && (e.b->op == Op::Constant || e.b->op == Op::Assign) && !steps_old(*e.a)) {   // from the high half down
                const Operand m = place(*e.a, e.is_volatile);
                const Reg t = temp(kWords, AX);
                emit(Mop::Sub, 2, in(t), in(t));
                emit(Mop::Mov, 2, further(m, 2), in(t));
                emit(Mop::Mov, 2, m, in(t));
                return v;
            }
            // two words just read from where no register is needed: the pointer they go through is loaded between them
            const bool between = e.b->op == Op::Load && by_pointer(*e.a) && read_plainly(out_.code.size() - 2) && read_plainly(out_.code.size() - 1);
            const std::size_t loaded = out_.code.size();
            const Operand m = place(*e.a, e.is_volatile);
            if (between) std::rotate(out_.code.begin() + static_cast<std::ptrdiff_t>(loaded) - 1, out_.code.begin() + static_cast<std::ptrdiff_t>(loaded), out_.code.end());
            const bool numbers = v.low.is_constant() && v.high.is_constant();
            emit(Mop::Mov, 2, m, v.low).of_halves = numbers;
            emit(Mop::Mov, 2, further(m, 2), v.high).of_halves = numbers;
            return v;
        }
        const bool far = e.type == Type::Far;
        Pair v = {};
        const bool number = e.b->op == Op::Constant;
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        if (!far && (e.binary == Op::Mul || e.binary == Op::Div || e.binary == Op::Mod || (shifts && !(number && e.b->value == 1)))) {
            if (!(wanted && e.old_value) && !(shifts && number && !f_.favour_size) && f_.processor < 3 && changed_by_routine(e)) {
                if (!wanted) return {};
                const Pair now = {in(temp(kWords, AX)), in(temp(kWords, DX))};   // (it gives the new value too)
                emit(Mop::Mov, 2, now.low, in(AX));
                emit(Mop::Mov, 2, now.high, in(DX));
                return now;
            }
            if (has_effect(*e.a) || (wanted && e.old_value)) throw NotYet("a change of 4 bytes by a routine, its value used");
            const int count = shifts && number ? e.b->value & 31 : 0;
            if (!wanted && (!f_.favour_size || f_.processor >= 3) && !e.is_volatile && count >= 16 && !pair_at(*e.a) && (e.binary == Op::Shl || !is_signed(e.type)) && work(*e.a) == Work::None) {
                // one half is made of the other, which is 0 then
                const bool left = e.binary == Op::Shl;
                const Operand t = in(temp(kWords, AX));
                const Operand m = place(*e.a);
                emit(Mop::Mov, 2, t, left ? m : further(m, 2));
                if (left && count == 17) emit(Mop::Add, 2, t, t);
                else if (count > 16) emit(left ? Mop::Shl : Mop::Shr, 2, t, immediate(count - 16));
                emit(Mop::Mov, 2, m, left ? immediate(0) : t);
                emit(Mop::Mov, 2, further(m, 2), left ? t : immediate(0));
                return {};
            }
            if (const auto done = changed_where_it_is(e)) return *done;
            Node load, made, store;
            load.op = Op::Load;
            made.op = e.binary;
            store.op = Op::Assign;
            load.type = made.type = store.type = e.type;
            load.a = store.a = e.a;
            load.is_volatile = store.is_volatile = e.is_volatile;
            made.a = &load;
            made.b = e.b;
            store.b = &made;
            return change_pair(store, wanted);
        }
        if (far) {
            if (!number) v.low = size_of(e.b->type) == 4 ? fresh_pair(*e.b).low : in_a_register(*e.b);
        } else if (!number) v = fresh_pair(*e.b);
        const auto halves = pair_at(*e.a);
        const Operand m = halves ? Operand{} : place(*e.a, e.is_volatile);
        const Pair p = halves ? *halves : Pair{m, further(m, 2)};
        if (wanted && e.is_volatile) throw NotYet("the value of a volatile one changed");
        Pair old = {};
        if (wanted && e.old_value) {
            old = {in(temp(kWords, AX)), in(temp(kWords, DX))};
            emit(Mop::Mov, 2, old.low, p.low);
            emit(Mop::Mov, 2, old.high, p.high);
        }
        if (far) {
            if (e.binary != Op::Add && e.binary != Op::Sub) throw NotYet("a change of a far pointer");
            if (number) step_variable(p.low, e.binary == Op::Add ? e.b->value : -e.b->value, 2);
            else emit(e.binary == Op::Add ? Mop::Add : Mop::Sub, 2, p.low, v.low);
        } else if (shifts) {
            if (e.binary == Op::Shl) {
                emit(Mop::Shl, 2, p.low, immediate(1));
                emit(Mop::Rcl, 2, p.high, immediate(1));
            } else {
                emit(is_signed(e.type) ? Mop::Sar : Mop::Shr, 2, p.high, immediate(1));
                emit(Mop::Rcr, 2, p.low, immediate(1));
            }
        } else combine(e.binary, p, number ? pair(*e.b) : v);
        return wanted && e.old_value ? old : p;
    }

    // --- calls ---
    // The word whose high half was made 0 to give this value of 4 bytes.
    static const Node* widened(const Node& e) {
        if (e.op == Op::MakeFar) return is_zero(*e.a) ? &without_cast(*e.b) : nullptr;
        if (e.op != Op::Cast) return nullptr;
        if (size_of(e.a->type) == 4) return widened(*e.a);
        return size_of(e.a->type) == 2 && !is_signed(e.a->type) ? &without_cast(*e.a) : nullptr;
    }
    static const Node& without_cast(const Node& e) { return e.op == Op::Cast && size_of(e.type) == 2 && size_of(e.a->type) == 2 ? without_cast(*e.a) : e; }
    // One of the values a variable of the C has one after the other: in a register, or just given by a call.
    bool holds_several(const Node& e) const {
        const Node& r = without_cast(e);
        if (r.op == Op::Call) return r.of_variable && f_.saves_si_di;
        if (r.op != Op::Load || !register_at(*r.a)) return false;
        const auto local = static_cast<std::size_t>(r.a->local);
        if (f_.locals[local].parameter) return false;
        return f_.locals[local].home >= 0 || std::ranges::any_of(f_.locals, [&](const Local& l) { return l.home == static_cast<int>(local); });
    }
    // The 8086 pushes no numbers.
    Pair numbers_in_registers(const Pair& p) {
        const Operand low = in(temp(kWords, AX));
        if (p.low.is_constant() && p.high.is_constant()) {
            if (p.low.value == 0 && p.high.value == 0) {
                emit(Mop::Sub, 2, low, low);
                return {low, low};
            }
            if (p.high.value == (static_cast<std::int16_t>(p.low.value) < 0 ? -1 : 0)) {
                emit(Mop::Mov, 2, in(AX), p.low);
                emit(Mop::Cwd, 2);
                return {in(AX), in(DX)};
            }
        }
        const auto load = [&](const Operand& to, const Operand& from) {
            if (from.is_constant() && from.value == 0) emit(Mop::Xor, 2, to, to);
            else emit(Mop::Mov, 2, to, from);
            return to;
        };
        Pair out = p;
        if (p.low.is_immediate()) out.low = load(low, p.low);
        if (p.high.is_immediate()) out.high = load(in(temp(kWords, DX)), p.high);
        return out;
    }
    int push(const Node& e) {
        if (e.op == Op::Record) return push_record(e);
        if (e.op == Op::MakeArgument) return make_argument(e);
        if (is_pair(e.type)) {
            Pair p;
            if (e.op == Op::Cast && size_of(e.a->type) == 2 && !is_signed(e.a->type)) {
                const Operand low = value(*e.a);
                emit(Mop::Push, 2, immediate(0));
                emit(Mop::Push, 2, low);
                return 4;
            }
            if (e.op == Op::MakeFar && e.a->op == Op::SegmentRegister) {
                const Operand low = value(*e.b);
                p = {low, in(static_cast<Reg>(e.a->value))};
            } else if (const Node* word = widened(e); word && holds_several(*word)) {
                const Operand low = word->op == Op::Call ? fresh(*word, SI, static_cast<RegSet>(bit(SI) | bit(DI))) : value(*word);
                const Operand high = in(temp(kWords, AX));
                emit(Mop::Sub, 2, high, high);
                p = {low, high};
            } else if (word && word->op == Op::Load && register_at(*word->a)) {
                const Operand high = in(temp(kWords, CX));
                emit(Mop::Sub, 2, high, high);
                p = {value(*word), high};
            } else p = pair(e);
            if (f_.processor < 1 && (p.low.is_immediate() || p.high.is_immediate())) p = numbers_in_registers(p);

            emit(Mop::Push, 2, p.high);
            emit(Mop::Push, 2, p.low);
            return 4;
        }
        if (size_of(e.type) == 1) {   // (a byte is pushed in a word whose other half says nothing)
            Operand b = in_a_register(e);
            if (b.part == Operand::Part::High) b = fresh(e);
            emit(Mop::Push, 2, in(b.reg));
            return 2;
        }
        if (size_of(e.type) != 2) throw NotYet("a record as an argument");
        const Node& word = without_cast(e);
        emit(Mop::Push, 2, word.op == Op::SegmentRegister ? in(static_cast<Reg>(word.value)) : value(e));
        return 2;
    }

    // An argument that is read where the registers are loaded: that changes no register but the one it goes to.
    static bool loads_at_once(const Node& e) {
        switch (e.op) {
        case Op::Constant: case Op::SegmentOf: case Op::LocalAddress: return true;
        case Op::GlobalAddress: case Op::CodeAddress: return e.type != Type::Far;
        case Op::Load: return e.a->op == Op::LocalAddress || (e.a->op == Op::GlobalAddress && e.a->type != Type::Far);
        case Op::Cast: return size_of(e.type) == size_of(e.a->type) && loads_at_once(*e.a);
        default: return false;
        }
    }
    // The registers of a _fastcall call. Arguments that take work are worked out first, those with calls before the others (two from the
    // first, more from the last one back); what is only read is read after them. All are values of their own until every one is there:
    // then they go to their registers, which each of them would best have from the start.
    struct Loaded {
        std::vector<std::optional<Pair>> values;   // (of 1 or 2 bytes: in `low`)
        std::optional<std::size_t> last_call;      // the argument whose call was made last: what it gave is still in AX
    };
    Loaded work_out_registers(const Node& e) {
        Loaded loaded{std::vector<std::optional<Pair>>(e.arguments.size()), {}};
        const auto worked = [&](std::size_t i) {
            const Node& a = *e.arguments[i];
            if (is_pair(a.type)) {
                loaded.values[i] = fresh_pair(a);
                return;
            }
            const Operand v = fresh(a);
            if (v.part != Operand::Part::High) of(v.reg).like = static_cast<Reg>(e.registers[i]);
            if (a.op == Op::Call) out_.code.back().lazy = true;   // (put aside after what is pushed for the next call)
            loaded.values[i] = Pair{v, {}};
        };
        std::vector<std::size_t> calls;
        for (std::size_t i = 0; i < e.registers.size(); ++i)
            if (e.registers[i] >= 0 && work(*e.arguments[i]) == Work::Calls) calls.push_back(i);
        const auto in_registers = std::count_if(e.registers.begin(), e.registers.end(), [](std::int8_t r) { return r >= 0; });
        if (in_registers != 2) std::reverse(calls.begin(), calls.end());
        for (const std::size_t i : calls) worked(i);
        if (!calls.empty()) loaded.last_call = calls.back();
        for (std::size_t i = 0; i < e.registers.size(); ++i)
            if (e.registers[i] >= 0 && !loaded.values[i] && !loads_at_once(*e.arguments[i])) worked(i);
        return loaded;
    }
    RegSet load_registers(const Node& e, const Loaded& loaded) {
        // first what a call has just given, then what else was worked out (the last one first), then what is only read
        std::vector<std::size_t> order;
        if (loaded.last_call) order.push_back(*loaded.last_call);
        for (std::size_t i = e.registers.size(); i-- > 0;)
            if (loaded.values[i] && i != loaded.last_call) order.push_back(i);
        for (std::size_t i = 0; i < e.registers.size(); ++i)
            if (e.registers[i] >= 0 && !loaded.values[i]) order.push_back(i);
        RegSet takes = 0;
        for (const std::size_t i : order) {
            const Node& a = *e.arguments[i];
            const auto to = static_cast<Reg>(e.registers[i]);
            takes |= bit(to);
            if (is_pair(a.type)) {
                const Pair p = loaded.values[i] ? *loaded.values[i] : pair(a);
                emit(Mop::Mov, 2, in(to), p.low);
                emit(Mop::Mov, 2, in(DX), p.high);
                takes |= bit(DX);
                continue;
            }
            const int size = size_of(a.type);
            if (!loaded.values[i] && is_zero(a)) emit(Mop::Xor, size, sized(to, size), sized(to, size)).whole = size == 1;
            else if (!loaded.values[i] && a.op == Op::LocalAddress) emit(Mop::Lea, 2, in(to), local(a.local, a.value));
            else if (!loaded.values[i] && a.op == Op::GlobalAddress && a.type == Type::U16) {   // (a near pointer is a `lea` here, a number made of one is not)
                Operand at;
                at.kind = Operand::Kind::Memory;
                at.symbol = a.symbol;
                at.value = a.value;
                emit(Mop::Lea, 2, in(to), at);
            } else {
                const Operand v = loaded.values[i] ? loaded.values[i]->low : value(a);
                emit(Mop::Mov, size, sized(to, size), v).whole = size == 1;
            }
        }
        return takes;
    }

    void call(const Node& e) {
        if (e.library != Library::None) {
            library_in_place(e);
            return;
        }
        const auto keep = [&](Mop op, Reg r) {   // (what the one called loses and is needed here)
            if (e.loses & bit(r)) emit(op, 2, in(r));
        };
        keep(Mop::Push, BP);
        keep(Mop::Push, DS);
        int bytes = 0;
        for (std::size_t n = 0; n < e.arguments.size(); ++n) {
            const std::size_t i = e.pascal ? n : e.arguments.size() - 1 - n;
            if (e.registers.empty() || e.registers[i] < 0) bytes += push(*e.arguments[i]);
        }
        const Loaded loaded = e.by_stack ? Loaded{} : work_out_registers(e);
        const auto take = [&]() -> RegSet {
            if (!e.by_stack) return load_registers(e, loaded);
            RegSet takes = 0;
            for (std::size_t i = 0; i < e.registers.size(); ++i)
                if (e.registers[i] >= 0) push(*e.arguments[i]);
            for (std::size_t i = e.registers.size(); i-- > 0;) {
                if (e.registers[i] < 0) continue;
                const auto r = static_cast<Reg>(e.registers[i]);
                emit(Mop::Pop, 2, in(r));
                takes |= bit(r);
            }
            return takes;
        };
        const Node& target = *e.a;
        if (target.op == Op::CodeAddress) {
            const RegSet takes = take();
            if (e.pushes_flags) emit(Mop::Push, 2, in(FLAGS));
            Ins& ins = emit(Mop::Call, 0);
            ins.code = e.code;
            ins.symbol = target.symbol;
            ins.far_call = target.type == Type::Far;
            ins.push_cs = ins.far_call && e.same_segment;
            ins.takes = takes;
        } else {
            const bool far = target.type == Type::Far;
            Operand where = {};
            if (!far) where = value(target);
            else if (!e.b) {
                const Node& memory = target.op == Op::Cast ? *target.a : target;
                if (const auto home = pair_at(*memory.a)) {   // (its offset is in a register: it goes beside its segment, for the call reads both from the frame)
                    where = local(memory.a->local, 0);
                    emit(Mop::Mov, 2, where, home->low);
                } else where = place(*memory.a, memory.is_volatile);
            } else {   // (after the arguments, and the high word first)
                Pair p = pair(target);
                if (!p.high.is_register()) p.high = kept_word(p.high, DX);
                if (!p.low.is_register()) p.low = kept_word(p.low, AX);
                where = local(e.b->local, 0);
                emit(Mop::Mov, 2, further(where, 2), p.high);
                emit(Mop::Mov, 2, where, p.low);
            }
            const RegSet takes = take();
            if (e.pushes_flags) emit(Mop::Push, 2, in(FLAGS));
            Ins& ins = emit(Mop::CallThrough, 2, where);
            ins.far_call = far;
            ins.takes = takes;
        }
        out_.code.back().loses = static_cast<RegSet>(e.loses & (bit(SI) | bit(DI)));
        if (e.pushes_flags) out_.code.back().pops = 2;
        if (e.callee_pops) out_.code.back().pops += bytes;
        else if (bytes) {
            if (bytes == 2 && f_.favour_size && e.gives_low < 0) emit(Mop::Pop, 2, in(BX));
            else emit(Mop::Add, 2, in(SP), immediate(bytes));
        }
        keep(Mop::Pop, DS);
        keep(Mop::Pop, BP);
        if (e.gives_high >= 0) {
            emit(Mop::Push, 2, in(static_cast<Reg>(e.gives_high)));
            emit(Mop::Push, 2, in(static_cast<Reg>(e.gives_low)));
            emit(Mop::Pop, 2, in(AX));
            emit(Mop::Pop, 2, in(DX));
        } else if (e.gives_low >= 0 && static_cast<Reg>(e.gives_low) != AX) emit(Mop::Mov, 2, in(AX), in(static_cast<Reg>(e.gives_low)));
    }

    // --- records ---
    // How the address of one end of a copy is had, as Microsoft C 8 tells them apart.
    struct End {
        enum class Kind : std::uint8_t {
            Number,      // a near name and a number
            Argument,    // a pointer that is read from the frame: the one written to is loaded last
            Pointer,     // a pointer read from elsewhere, or from a register
            Worked,      // a near address that is worked out: an element, a member, a place in the frame
            FarPlace,    // far: a far pointer's member, a far name
        };
        Kind kind = Kind::Worked;
        bool far = false;        // through a segment register of its own
        bool in_stack = false;   // near, in the frame
        Parts parts;
    };
    static bool steps_old(const Node& e) { return e.op == Op::Update && e.old_value; }
    End end_of(const Node& address) const {
        End end;
        take_apart(address, end.parts);
        const Parts& p = end.parts;
        end.far = address.type == Type::Far;
        end.in_stack = !end.far && p.local >= 0;
        const Node* pointer = nullptr;
        if (end.far && address.op == Op::Load) pointer = &address;
        if (!end.far && p.local < 0 && p.symbol == 0 && p.value == 0 && p.terms.size() == 1 && (p.terms[0]->op == Op::Load || steps_old(*p.terms[0]))) pointer = p.terms[0];
        if (pointer) {
            const bool framed = pointer->op == Op::Load && pointer->a->op == Op::LocalAddress && !register_at(*pointer->a) && !pointer->is_volatile;
            end.kind = framed ? End::Kind::Argument : End::Kind::Pointer;
        } else if (end.far) end.kind = End::Kind::FarPlace;
        else if (p.local < 0 && p.terms.empty()) end.kind = End::Kind::Number;
        return end;
    }
    void move_word(Reg to, const Operand& from) { emit(Mop::Mov, 2, in(to), from); }
    // A word on its way to SI, DI or a segment register.
    Operand kept_word(const Operand& from, Reg like) {
        const Reg t = temp(kBytes, like);
        move_word(t, from);
        return in(t);
    }
    void push_pop(Reg from, Reg to) {
        emit(Mop::Push, 2, in(from));
        emit(Mop::Pop, 2, in(to));
    }
    // A far address as its two words, when it is a far name and a number.
    static std::optional<Pair> far_name(const End& end) {
        const Parts& p = end.parts;
        if (!p.far_base || p.far_base->op != Op::GlobalAddress || p.local >= 0 || p.symbol || !p.terms.empty()) return std::nullopt;
        return Pair{address_of(p.far_base->symbol, p.far_base->value + p.value), segment_of(p.far_base->symbol)};
    }
    bool writes_es(std::size_t from) const {
        for (std::size_t i = from; i < out_.code.size(); ++i) {
            const Registers written = effects_of(out_.code[i]).writes;
            if (std::find(written.begin(), written.end(), ES) != written.end()) return true;
        }
        return false;
    }

    // Whether ES was given this segment register already, in a straight run of instructions up to here.
    bool es_holds(Reg segment) const {
        const std::vector<Ins>& code = out_.code;
        for (std::size_t i = code.size(); i-- > 1;) {
            const Ins& x = code[i];
            if (x.op == Mop::Label || x.op == Mop::Jump || x.op == Mop::JumpIf || x.op == Mop::JumpTable || x.op == Mop::Call || x.op == Mop::CallThrough) return false;
            const Registers written = effects_of(x).writes;
            if (segment == DS && std::find(written.begin(), written.end(), DS) != written.end()) return false;
            if (std::find(written.begin(), written.end(), ES) == written.end()) continue;
            const Ins& before = code[i - 1];
            if (x.op == Mop::Pop) return before.op == Mop::Push && before.a == in(segment);
            return x.op == Mop::Mov && before.op == Mop::Mov && before.a == x.b && before.b == in(segment);
        }
        return false;
    }
    // The registers of the end read from, before SI and DS are given them.
    struct Source {
        Operand si, ds;         // a word each
        Operand read;           // or the place whose address SI is to have
        bool through_ax = false;
    };
    Source source(const Node& from, const End& s, bool ax_is_taken, bool ax_has_address) {
        Source r = {};
        const std::size_t start = out_.code.size();
        if (s.far) {
            if (const auto name = far_name(s)) {
                r.ds = kept_word(name->high, ax_has_address ? DX : AX);
                r.si = name->low;
            } else {
                const Pair p = fresh_pair(from);
                r.si = p.low;
                r.ds = p.high;
                for (const Operand& half : {r.si, r.ds}) of(half.reg).allowed &= kBytes;
                if (ax_is_taken) {   // (it has the address written to)
                    of(r.si.reg).like = DX;
                    of(r.ds.reg).like = BX;
                }
                for (std::size_t i = start; i < out_.code.size(); ++i)
                    if (out_.code[i].op == Mop::Add) out_.code[i].at_once = !f_.favour_size;
            }
            r.through_ax = true;
        } else if (s.kind == End::Kind::Number) r.si = address_of(s.parts.symbol, s.parts.value);
        else if (s.kind == End::Kind::Argument || s.kind == End::Kind::Pointer) {
            r.si = value(*s.parts.terms[0]);
            if (!r.si.is_register()) {
                r.si = kept_word(r.si, ax_is_taken ? DX : AX);
                r.through_ax = true;
            }
        } else r.read = place(from);
        return r;
    }
    void load_source(const Source& r) {
        if (r.read.is_memory()) {
            Operand at = r.read;
            at.segment = kNoReg;
            emit(Mop::Lea, 2, in(SI), at);
        } else move_word(SI, r.si);
    }
    // `size` bytes from DS:SI to ES:DI.
    void move_string(int size) {
        const int words = size / 2;
        if (words >= 5) {
            move_word(CX, immediate(words));
            emit(Mop::RepMovs, 2);
        } else
            for (int i = 0; i < words; ++i) emit(Mop::Movs, 2);
        if (size & 1) emit(Mop::Movs, 1);
    }

    // A record pushed as an argument, in whole words: one of odd size takes the byte after it along.
    int push_record(const Node& e) {
        if (e.a->op == Op::Comma) {
            evaluate(*e.a->a);
            Node rest = e;
            rest.a = e.a->b;
            return push_record(rest);
        }
        const Node& from = *e.a;
        const int bytes = (e.value + 1) & ~1;
        if (bytes <= 10) {   // a word at a time, the last one first
            const Operand m = place(from, e.is_volatile);
            for (int at = bytes - 2; at >= 0; at -= 2) emit(Mop::Push, 2, at ? further(m, at) : m);
            return bytes;
        }
        const End s = end_of(from);
        const bool stack_source = s.in_stack && f_.floating_stack;
        const bool other_segment = s.far || stack_source;
        const Source r = source(from, s, false, false);
        emit(Mop::Sub, 2, in(SP), immediate(bytes));
        if (other_segment) emit(Mop::Push, 2, in(DS));
        load_source(r);
        move_word(DI, in(SP));
        if (other_segment) emit(Mop::Add, 2, in(DI), immediate(2)).at_once = !f_.favour_size;
        if (!es_holds(SS)) push_pop(SS, ES);
        if (s.far) move_word(DS, r.ds);
        else if (stack_source) push_pop(SS, DS);
        move_string(bytes);
        if (other_segment) emit(Mop::Pop, 2, in(DS));
        return bytes;
    }

    int make_argument(const Node& e) {
        const int bytes = (e.value + 1) & ~1;
        emit(Mop::Sub, 2, in(SP), immediate(bytes));
        emit(Mop::Mov, 2, place(*e.a), in(SP));
        evaluate(*e.b);
        return bytes;
    }

    void copy_record(const Node& e) {
        const Node &to = *e.a, &from = *e.b;
        const int size = e.value;
        if (has_call(to) || has_call(from)) throw NotYet("a call in the address of a record");
        const End d = end_of(to), s = end_of(from);
        // what is read is not in DS: a far record, or one in a stack that is not the data's segment
        const bool stack_source = s.in_stack && f_.floating_stack;
        const bool other_segment = s.far || stack_source;
        // the address written to comes first, unless it is loaded last
        const bool late = d.kind == End::Kind::Argument && !(other_segment && !d.far);
        Operand di = {}, es = {}, written = {};
        if (!late) {
            switch (d.kind) {
            case End::Kind::Number: di = kept_word(address_of(d.parts.symbol, d.parts.value), AX); break;
            case End::Kind::Argument:
            case End::Kind::Pointer:
                if (d.far) {
                    const Pair p = fresh_pair(to);
                    di = p.low;
                    es = p.high;
                } else {
                    di = value(*d.parts.terms[0]);
                    if (!di.is_register()) di = kept_word(di, AX);
                }
                break;
            case End::Kind::Worked: written = place(to); break;
            case End::Kind::FarPlace:
                written = place(to);
                // (a segment that is in a register anyway: `place` leaves out the one its address has by itself)
                if (written.segment != ES) es = in(written.segment != kNoReg ? written.segment : written.local >= 0 ? SS : DS);
                break;
            }
        }
        const std::size_t after_destination = out_.code.size();
        // then the one read from
        const Source r = source(from, s, di.kind != Operand::Kind::None, d.kind == End::Kind::Number);
        if (written.is_memory() && written.segment == ES && writes_es(after_destination)) throw NotYet("two far records reached through memory");
        // the registers
        if (other_segment) emit(Mop::Push, 2, in(DS));
        if (!late) {
            if (written.is_memory()) {
                written.segment = kNoReg;
                if (d.kind == End::Kind::FarPlace && written.base == kNoReg && written.index == kNoReg && written.local < 0)
                    move_word(DI, address_of(written.symbol, written.value));
                else if (d.kind == End::Kind::FarPlace && written.index == kNoReg && written.local < 0 && written.symbol == 0 && written.value == 0)
                    move_word(DI, in(written.base));
                else emit(Mop::Lea, 2, in(DI), written);
            } else move_word(DI, di);
        }
        load_source(r);
        bool stack_is_set = false;
        if (!d.far) {
            const Reg segment = d.in_stack ? SS : DS;
            if (es_holds(segment) && !(stack_source && segment == SS)) {
                // (nothing to do)
            } else if (d.kind != End::Kind::Worked || r.through_ax || f_.favour_size) push_pop(segment, ES);
            else {
                const Operand t = kept_word(in(segment), AX);
                move_word(ES, t);
                if (stack_source && segment == SS) {
                    move_word(DS, t);
                    stack_is_set = true;
                }
            }
        } else if (es.is_register() && is_segment(es.reg)) {
            if (!es_holds(es.reg)) push_pop(es.reg, ES);
        } else if (es.kind != Operand::Kind::None) move_word(ES, es);
        if (s.far) move_word(DS, r.ds);
        else if (stack_source && !stack_is_set) push_pop(SS, DS);
        if (late && d.far) emit(Mop::Les, 2, in(DI), place(*to.a));   // (the pointer is in the frame: SS reaches it whatever DS is)
        if (late && !d.far) move_word(DI, value(*d.parts.terms[0]));
        move_string(size);
        if (other_segment) emit(Mop::Pop, 2, in(DS));
    }

    // --- arrays filled and copied ---
    // CX: how many words. True: the count is one of bytes that is not known, and is halved where the words are written.
    bool words_in_cx(const Node& count, bool bytes) {
        if (count.op == Op::Constant) {
            const std::int32_t words = (count.value & 0xFFFF) / (bytes ? 2 : 1);
            if (words == 0) emit(Mop::Xor, 2, in(CX), in(CX));
            else move_word(CX, immediate(low_word(words)));
            return false;
        }
        move_word(CX, work(count) == Work::None ? value(count) : fresh(count, CX));
        return bytes;
    }
    // `rep`, and the odd byte.
    void repeat(Mop many, Mop one, const Node& count, bool bytes, bool halved) {
        if (halved) emit(Mop::Shr, 2, in(CX), immediate(1));
        emit(many, 2);
        if (halved) {
            const int even = new_label();
            jump_if(Condition::AboveEqual, even);
            emit(one, 1);
            put_label(even);
        } else if (bytes && (count.value & 1)) emit(one, 1);
    }
    void near_segment(bool in_stack) {
        if (!es_holds(in_stack ? SS : DS)) push_pop(in_stack ? SS : DS, ES);
    }
    // A word of a far address made of two. What is not in a register or the frame is fetched now: DS may change.
    Operand half(const Node& w, bool is_segment) {
        if (w.op == Op::Cast && size_of(w.type) == 2 && w.a->op == Op::SegmentRegister) return in(static_cast<Reg>(w.a->value));
        if (w.op == Op::SegmentRegister) return in(static_cast<Reg>(w.value));
        const Operand v = work(w) == Work::None ? value(w) : fresh(w);
        return (v.is_memory() && v.local < 0) || (is_segment && v.is_immediate()) ? kept_word(v, AX) : v;
    }
    void load_segment(Reg to, const Operand& from) {
        const bool of_segment = from.is_register() && is_segment(from.reg);
        if (from == in(to) || (of_segment && to == ES && es_holds(from.reg))) return;
        if (of_segment) push_pop(from.reg, to);
        else move_word(to, from);
    }
    // CX: what is left of the count.
    void scan(const Node& e) {
        const Operand es = half(*e.a->a, true), di = half(*e.a->b, false);
        words_in_cx(*e.c, false);
        emit(Mop::Xor, 2, in(AX), in(AX));
        move_word(DI, di);
        load_segment(ES, es);
        emit(Mop::RepneScas, 1);
    }
    // Between far addresses that are two words each: for the shortest code, whatever the order of Microsoft C 8 would be.
    void far_string(const Node& e) {
        const bool copies = e.op == Op::Move, bytes = (copies ? e.value : size_of(e.b->type)) == 1;
        const Operand es = half(*e.a->a, true), di = half(*e.a->b, false);
        Operand ds = in(DS), si;
        if (copies) {
            ds = half(*e.b->a, true);
            si = half(*e.b->b, false);
        }
        const bool changes_ds = !(ds == in(DS));
        if (!copies) {
            const bool doubles = bytes && !e.by_bytes;
            if (e.b->op == Op::Constant) {
                const std::int32_t n = doubles ? (e.b->value & 0xFF) * 0x101 : bytes ? e.b->value & 0xFF : e.b->value;
                if ((n & 0xFFFF) == 0) emit(Mop::Xor, 2, in(AX), in(AX));
                else move_word(AX, immediate(low_word(n)));
            } else {
                emit(Mop::Mov, bytes ? 1 : 2, sized(AX, bytes ? 1 : 2), work(*e.b) == Work::None ? value(*e.b) : fresh(*e.b, AX)).whole = bytes;
                if (doubles) emit(Mop::Mov, 1, in(AX, Operand::Part::High), in(AX, Operand::Part::Low));
            }
        }
        const bool halved = words_in_cx(*e.c, bytes && !e.by_bytes);
        if (changes_ds) emit(Mop::Push, 2, in(DS));
        move_word(DI, di);
        load_segment(ES, es);
        if (copies) {
            move_word(SI, si);
            load_segment(DS, ds);
        }
        const Mop many = copies ? Mop::RepMovs : Mop::RepStos, one = copies ? Mop::Movs : Mop::Stos;
        if (e.by_bytes) emit(many, 1);
        else repeat(many, one, *e.c, bytes, halved);
        if (changes_ds) emit(Mop::Pop, 2, in(DS));
    }
    void fill(const Node& e) {
        if (f_.shortest && e.a->op == Op::MakeFar) {
            far_string(e);
            return;
        }
        const Node &to = *e.a, &with = *e.b, &count = *e.c;
        const bool bytes = size_of(with.type) == 1, number = with.op == Op::Constant;
        const End d = end_of(to);
        const auto value_in_ax = [&] {
            if (number) {
                const std::int32_t n = bytes ? (with.value & 0xFF) * 0x101 : with.value;
                if ((n & 0xFFFF) == 0) emit(Mop::Xor, 2, in(AX), in(AX));
                else move_word(AX, immediate(low_word(n)));
            } else emit(Mop::Mov, bytes ? 1 : 2, sized(AX, bytes ? 1 : 2), work(with) == Work::None ? value(with) : fresh(with, AX)).whole = bytes;
        };
        const auto needs_ax = [](const auto& self, const Node& n) -> bool {
            if (n.op == Op::Mul || n.op == Op::Cast || n.op == Op::Load) return n.op == Op::Mul || size_of(n.a->type) == 1 || (n.op == Op::Load && n.a->op != Op::LocalAddress);
            return (n.a && self(self, *n.a)) || (n.b && self(self, *n.b));
        };
        bool halved = false;
        if (d.far) {
            value_in_ax();
            halved = words_in_cx(count, bytes);
            const Pair at = pair(to);
            const Reg low = temp(kWords, BX), high = temp(kWords, DX);
            move_word(low, at.low);
            move_word(high, at.high);
            move_word(DI, in(low));
            move_word(ES, in(high));
        } else {
            const bool late = needs_ax(needs_ax, to);
            if (!late) value_in_ax();
            Operand at;
            if (d.in_stack && d.parts.terms.empty()) at = place(to);
            else if (d.kind == End::Kind::Number) {
                const Reg r = temp(kWords, BX);
                move_word(r, address_of(d.parts.symbol, d.parts.value));
                at = in(r);
            } else if (d.kind == End::Kind::Argument || d.kind == End::Kind::Pointer) {
                at = value(*d.parts.terms[0]);
                if (!at.is_register()) {
                    const Reg r = temp(kWords, BX);
                    move_word(r, at);
                    at = in(r);
                }
            } else at = place(to);
            if (late) value_in_ax();
            halved = words_in_cx(count, bytes);
            if (at.is_memory()) {
                at.segment = kNoReg;
                emit(Mop::Lea, 2, in(DI), at);
            } else move_word(DI, at);
            near_segment(d.in_stack);
        }
        if (bytes && !number) emit(Mop::Mov, 1, in(AX, Operand::Part::High), in(AX, Operand::Part::Low));
        repeat(Mop::RepStos, Mop::Stos, count, bytes, halved);
    }
    void move(const Node& e) {
        if (e.a->op == Op::MakeFar) {
            far_string(e);
            return;
        }
        const Node &to = *e.a, &from = *e.b, &count = *e.c;
        const bool bytes = e.value == 1;
        const End d = end_of(to), s = end_of(from);
        if (s.kind != End::Kind::Number || (d.kind != End::Kind::Number && !d.in_stack)) throw NotYet("arrays copied that are no names");
        Operand at;
        if (d.in_stack) at = place(to);
        else at = kept_word(address_of(d.parts.symbol, d.parts.value), AX);
        const bool halved = words_in_cx(count, bytes);
        if (at.is_memory()) emit(Mop::Lea, 2, in(DI), at);
        else move_word(DI, at);
        move_word(SI, address_of(s.parts.symbol, s.parts.value));
        near_segment(d.in_stack);
        repeat(Mop::RepMovs, Mop::Movs, count, bytes, halved);
    }

    // --- the library's functions in place ---
    // One of the two addresses such a function is given.
    struct Side {
        End end;
        const Node* address = nullptr;
        bool declared_far = false;
        Reg known = kNoReg;       // the segment register that has its segment anyway
        bool late = false;        // a pointer that is read from the frame at the end, whatever DS is by then
        Operand offset, segment, worked;
    };
    Side side_of(const Node& address) const {
        Side s;
        s.address = &address;
        s.declared_far = address.type == Type::Far;
        if (address.op == Op::MakeFar && address.a->op == Op::SegmentRegister && (address.a->value == SS || address.a->value == DS)) {
            s.address = address.b;
            s.end = end_of(*address.b);
            s.known = static_cast<Reg>(address.a->value);
        } else {
            s.end = end_of(address);
            if (!s.end.far) s.known = s.end.in_stack ? SS : DS;
        }
        s.late = s.end.kind == End::Kind::Argument;
        return s;
    }
    void work_out(Side& s, Reg like = BX) {
        if (s.late) return;
        if (s.known == kNoReg) {
            Pair p;
            if (const auto name = far_name(s.end)) p = {kept_word(name->low, BX), kept_word(name->high, CX)};
            else {
                p = fresh_pair(*s.address);
                for (const Operand& half : {p.low, p.high}) of(half.reg).allowed &= kBytes;
                of(p.low.reg).like = like;
                if (like == BX) of(p.high.reg).like = CX;
            }
            s.offset = p.low;
            s.segment = p.high;
        } else if (s.end.kind == End::Kind::Number) s.offset = address_of(s.end.parts.symbol, s.end.parts.value);
        else if (s.end.kind == End::Kind::Pointer || s.end.kind == End::Kind::Argument) {
            s.offset = value(*s.end.parts.terms[0]);
            if (!s.offset.is_register()) s.offset = kept_word(s.offset, like);
        }
        else if (s.end.parts.terms.size() + (s.end.parts.local >= 0 ? 1 : 0) <= 1 && !s.end.parts.far_base) s.worked = place(*s.address);
        else s.offset = fresh(*s.address, BX, kBytes);
    }
    void load_offset(Reg to, const Side& s) {
        if (s.worked.is_memory()) {
            Operand at = s.worked;
            at.segment = kNoReg;
            emit(Mop::Lea, 2, in(to), at);
        } else move_word(to, s.late ? value(*s.end.parts.terms[0]) : s.offset);
    }
    // `to_es` in ES:DI and `to_ds` in DS:SI, as Microsoft C 8 puts them there. True when DS was pushed before.
    bool load_sides(Side& to_es, Side* to_ds, bool keeps_ds) {
        const auto same = [&](Reg a, Reg b) { return a == b || (!f_.floating_stack && a != kNoReg && b != kNoReg); };
        const bool changes = to_ds && !same(to_ds->known, DS);
        const bool pushes = changes || keeps_ds;
        bool pushed = false;
        const auto push_ds = [&] {
            if (pushes && !pushed) emit(Mop::Push, 2, in(DS));
            pushed = pushes;
        };
        const auto set_ds = [&] {
            if (!changes) return;
            if (to_ds->known != kNoReg) push_pop(to_ds->known, DS);
            else move_word(DS, to_ds->segment);
        };
        if (to_ds && !to_ds->late && changes) push_ds();
        if (!to_es.late) load_offset(DI, to_es);
        if (to_ds && !to_ds->late) load_offset(SI, *to_ds);
        if (to_es.known != kNoReg) {
            if (!es_holds(to_es.known)) push_pop(to_es.known, ES);
        } else if (!to_es.late) move_word(ES, to_es.segment);
        if (to_ds && !to_ds->late) set_ds();
        if (to_ds && !to_ds->late) push_ds();
        if (to_es.late) {
            if (to_es.known == kNoReg) emit(Mop::Les, 2, in(DI), place(*to_es.address->a));
            else load_offset(DI, to_es);
        }
        push_ds();
        if (to_ds && to_ds->late) {
            if (to_ds->known == kNoReg) emit(Mop::Lds, 2, in(SI), place(*to_ds->address->a));
            else {
                load_offset(SI, *to_ds);
                set_ds();
            }
        }
        return pushes;
    }
    void library_in_place(const Node& e) {
        const bool copies = e.library == Library::Memcpy, fills = e.library == Library::Memset, counts = copies || fills || e.library == Library::Memcmp;
        const bool one = fills || e.library == Library::Strlen;
        Side first = side_of(*e.arguments[0]), second = one ? Side{} : side_of(*e.arguments[1]);
        Ins what;
        what.op = Mop::InPlace;
        what.library = e.library;
        Operand filler, count, even;   // (even: the words of a number of bytes that are filled)
        const bool zero = fills && is_zero(*e.arguments[1]);
        if (counts && !f_.shortest) (one ? first : second).late = false;   // (Microsoft C 8 has it in a register on its way)
        if (fills) {
            const Node &with = *e.arguments[1], &bytes = *e.arguments[2];
            if (bytes.op == Op::Constant) even = immediate((bytes.value & 0xFFFF) / 2);
            if (zero) {
                filler = in(temp(kBytes, AX));
                emit(Mop::Xor, 2, filler, filler);
            } else if (with.op == Op::Constant) filler = kept_word(immediate((with.value & 0xFF) * 0x101), AX);
            else filler = fresh(with, AX, kBytes);
        }
        if (!one) work_out(second, counts ? AX : BX);
        if (fills && first.known != kNoReg) work_out(first);
        if (counts) {
            const Node& bytes = *e.arguments[2];
            if (bytes.op != Op::Constant) count = fresh(bytes, CX, kBytes);
            else {
                count = even.is_immediate() ? even : value(bytes);
                if (count.value == 0 && count.is_immediate()) {
                    count = in(temp(kBytes, CX));
                    emit(Mop::Xor, 2, count, count);
                } else if (!f_.shortest) count = kept_word(count, CX);
            }
        }
        if (!fills || first.known == kNoReg) work_out(first);
        // (one more pair of push and pop gives both strings the right segments where these are not the same)
        const auto stands_for = [&](const Side& s) { return !f_.floating_stack && s.known != kNoReg ? DS : s.known; };
        if (e.library == Library::Strcpy || e.library == Library::Strcat) {
            const bool same = stands_for(first) == stands_for(second) && first.known != kNoReg;
            what.crosses = !same || (!f_.shortest && (first.declared_far || second.declared_far));
        }
        const bool pushed = one ? load_sides(first, nullptr, false)
                            : copies ? load_sides(first, &second, false) : load_sides(second, &first, what.crosses);
        if (counts) {
            if (count.kind != Operand::Kind::None) move_word(CX, count);
        } else move_word(CX, immediate(0xFFFF));
        if (fills) {
            if (e.arguments[1]->op == Op::Constant) move_word(AX, filler);
            else emit(Mop::Mov, 1, in(AX, Operand::Part::Low), filler).whole = true;
            if (e.arguments[1]->op != Op::Constant) emit(Mop::Mov, 1, in(AX, Operand::Part::High), in(AX, Operand::Part::Low));   // (both halves of the word)
        } else if (!counts) emit(Mop::Xor, 2, in(AX), in(AX));
        if (fills) repeat(Mop::RepStos, Mop::Stos, *e.arguments[2], true, !even.is_immediate());
        else if (e.library == Library::Strlen) {
            emit(Mop::RepneScas, 1);
            emit(Mop::Not, 2, in(CX));
            emit(Mop::Dec, 2, in(CX));
        } else out_.code.push_back(what);
        if (pushed) emit(Mop::Pop, 2, in(DS));
    }

    // --- floating point ---
    void float_routine(SymbolId symbol, RegSet takes) {
        Ins& ins = emit(Mop::Call, 0);
        ins.symbol = symbol;
        ins.far_call = f_.far_routines;
        ins.takes = takes;
    }
    void float_step(const Node& e) {
        Operand at = {};
        if (e.a) at = place(*e.a);
        if (e.symbol == 0) {
            Ins& ins = emit(Mop::X87, 2, at);
            ins.x87 = e.value;
            ins.emulated = f_.floats == FloatCode::Emulated;
            return;
        }
        if (!e.a) {
            float_routine(e.symbol, {});
            return;
        }
        // (its address in BX, or in ES:BX)
        const bool in_frame = at.local >= 0 || at.base == BP;
        const Reg segment = at.segment != kNoReg ? at.segment : in_frame && f_.floating_stack ? SS : kNoReg;
        at.segment = kNoReg;
        if (at.base != kNoReg && at.index == kNoReg && at.local < 0 && at.symbol == 0 && at.value == 0) move_word(BX, in(at.base));
        else if (at.base == kNoReg && at.index == kNoReg && at.local < 0) move_word(BX, address_of(at.symbol, at.value));
        else emit(Mop::Lea, 2, in(BX), at);
        if (segment != kNoReg && segment != ES) push_pop(segment, ES);
        float_routine(segment == kNoReg ? e.symbol : e.far_symbol, segment == kNoReg ? bit(BX) : static_cast<RegSet>(bit(BX) | bit(ES)));
    }

    // --- statements ---
    void evaluate(const Node& e) {
        switch (e.op) {
        case Op::FloatStep: float_step(e); return;
        case Op::FloatStatus: fresh(e); return;
        case Op::Assign: case Op::Update:
            if (is_pair(e.type)) change_pair(e, false);
            else change(e, false);
            return;
        case Op::Call: call(e); return;
        case Op::Copy: copy_record(e); return;
        case Op::Fill: fill(e); return;
        case Op::Move: move(e); return;
        case Op::Comma:
            evaluate(*e.a);
            evaluate(*e.b);
            return;
        case Op::Choose: {
            const int no = new_label(), end = new_label();
            branch(*e.a, no, false);
            evaluate(*e.b);
            jump(end);
            put_label(no);
            evaluate(*e.c);
            put_label(end);
            return;
        }
        case Op::AndAnd: case Op::OrOr: {
            const int end = new_label();
            branch(*e.a, end, e.op == Op::OrOr);
            evaluate(*e.b);
            put_label(end);
            return;
        }
        case Op::Load:
            if (e.is_volatile) {
                if (is_pair(e.type)) fresh_pair(e);
                else fresh(e);
                return;
            }
            evaluate(*e.a);
            return;
        default:
            for (const Node* k : {e.a, e.b, e.c})
                if (k && has_effect(*k)) evaluate(*k);
        }
    }

    void give_back(const Node* e) {
        RegSet gives = 0;
        if (e) {
            const Node* what = nullptr;
            bool when_zero = false;
            const bool two_ways = (e->op == Op::Compare || e->op == Op::AndAnd || e->op == Op::OrOr || e->op == Op::Not) && !asks_zero(*e, what, when_zero);
            const bool two_values = e->op == Op::Choose && !(size_of(e->type) == 2 && e->b->op == Op::Constant && e->c->op == Op::Constant && asks_zero(*e->a, what, when_zero));
            if (two_ways || two_values) {   // a way out for each
                const int no = new_label();
                Node one, zero;
                one.type = zero.type = e->type;
                one.value = 1;
                const bool any = e->op == Op::OrOr;   // (the way out that is reached last comes first)
                branch(two_ways ? *e : *e->a, no, any);
                give_back(two_ways ? (any ? &zero : &one) : e->b);
                put_label(no);
                give_back(two_ways ? (any ? &one : &zero) : e->c);
                return;
            }
            if (e->op == Op::Constant && is_pair(e->type) && high_word(e->value) == (low_word(e->value) < 0 ? -1 : 0)) {
                if (low_word(e->value) == 0) emit(Mop::Xor, 2, in(AX), in(AX));
                else emit(Mop::Mov, 2, in(AX), immediate(low_word(e->value)));
                emit(Mop::Cwd, 2);
                gives = bit(AX) | bit(DX);
            } else if (is_pair(e->type)) {
                const Pair p = fresh_pair(*e);
                emit(Mop::Mov, 2, in(AX), p.low);
                emit(Mop::Mov, 2, in(DX), p.high);
                gives = bit(AX) | bit(DX);
            } else {
                put(AX, *e);
                gives = bit(AX);
            }
        }
        emit(Mop::Return, 0).gives = gives;
    }

    // The default's code comes where the search for the case first gives up, ahead of the rest of the search.
    void default_in_switch(std::size_t& at) {
        const Step& s = f_.body[at];
        const std::size_t rest = std::exchange(rest_from_, 0), end = out_.code.size();
        const auto is_case = [&](const Step& k) { return k.kind == Step::Kind::Label && std::ranges::any_of(s.cases, [&](const Case& c) { return c.label == k.label; }); };
        std::size_t to = at + 1;
        bool has_default = false;
        for (; to < f_.body.size() && !is_case(f_.body[to]); ++to) has_default = has_default || (f_.body[to].kind == Step::Kind::Label && f_.body[to].label == s.label && to == at + 1);
        if (!has_default || to == f_.body.size() || (f_.body[to - 1].kind != Step::Kind::Jump && f_.body[to - 1].kind != Step::Kind::Return)) return;
        while (at + 1 < to) statement(f_.body[++at]);
        const auto place = [&](std::size_t n) { return out_.code.begin() + static_cast<std::ptrdiff_t>(n); };
        std::rotate(place(rest), place(end), out_.code.end());
    }

    void choose_case(const Step& s) {
        if (size_of(s.value->type) > 2) throw NotYet("a switch on 4 bytes");
        std::vector<Search> plan = plan_switch(s.cases, s.label, is_signed(s.value->type), f_.favour_size, out_.labels);
        const Node* value = s.value;
        const bool is_byte = size_of(value->type) == 1;   // (a rebuilt one: only a table needs it as a word)
        if (is_byte && std::ranges::any_of(plan, [](const Search& k) { return k.kind == Search::Kind::Table; })) {
            Node& word = made_.emplace_back();
            word.op = Op::Cast;
            word.type = Type::U16;
            word.a = s.value;
            value = &word;
        } else if (is_byte) std::ranges::for_each(plan, [](Search& k) { k.of_byte = true; });
        const bool of_byte = std::ranges::any_of(plan, [](const Search& k) { return k.of_byte || k.kind == Search::Kind::TestBits; });
        const Operand t = fresh(*value, AX, of_byte ? kBytes : kWords);
        const Operand low = of_byte ? sized(t.reg, 1) : t;
        bool in_ax = false;   // what is left of the value after a division
        for (const Search& k : plan) {
            const Operand& it = k.of_byte ? low : t;
            const int size = k.of_byte ? 1 : 2;
            switch (k.kind) {
            case Search::Kind::Take:
                if (k.number > 2 || k.number < -2 || (size == 1 && k.number != 1 && k.number != -1) || (k.for_range && !is_signed(s.value->type))) {   // (inc and dec leave the carry be)
                    emit(Mop::Sub, size, it, immediate(low_word(k.number)));
                    break;
                }
                for (int n = std::abs(k.number); n > 0; --n) emit(k.number > 0 ? Mop::Dec : Mop::Inc, size, it);
                break;
            case Search::Kind::Compare:
                if (k.number == 0) emit(Mop::Or, size, it, it);
                else emit(Mop::Cmp, size, it, immediate(low_word(k.number)));
                break;
            case Search::Kind::TestBits:
                if (k.number <= 0xFF) emit(Mop::Test, 1, low, immediate(k.number));
                else emit(Mop::Test, 2, t, immediate(k.number));
                break;
            case Search::Kind::ShiftRight: emit(Mop::Shr, 2, t, immediate(k.number)); break;
            case Search::Kind::DivideBy: {
                emit(Mop::Mov, 2, in(AX), t);
                if (k.of_byte) {
                    emit(Mop::Mov, 1, in(BX, Operand::Part::Low), immediate(k.number)).whole = true;
                    emit(Mop::Div, 1, in(BX, Operand::Part::Low));
                    emit(Mop::Or, 1, in(AX, Operand::Part::High), in(AX, Operand::Part::High));
                } else {
                    emit(Mop::Mov, 2, in(BX), immediate(k.number));
                    emit(Mop::Xor, 2, in(DX), in(DX));
                    emit(Mop::Div, 2, in(BX));
                    emit(Mop::Or, 2, in(DX), in(DX));
                }
                in_ax = true;
                break;
            }
            case Search::Kind::JumpIf: jump_if(k.condition, k.label); break;
            case Search::Kind::Jump:
                jump(k.label);
                if (rest_from_ == 0 && &k != &plan.back()) rest_from_ = out_.code.size();
                break;
            case Search::Kind::Label: put_label(k.label); break;
            case Search::Kind::Table: {
                if (!in_ax) emit(Mop::Mov, 2, in(AX), t);
                in_ax = false;
                if (!k.scaled) emit(Mop::Add, 2, in(AX), in(AX));
                emit(Mop::Mov, 2, in(BX), in(AX)).exchanges = true;
                Operand table;
                table.kind = Operand::Kind::Memory;
                table.base = BX;
                emit(Mop::JumpTable, 2, table).targets = k.targets;
                break;
            }
            }
        }
    }

    void statement(const Step& s) {
        line_ = static_cast<std::uint16_t>(s.line);
        switch (s.kind) {
        case Step::Kind::Evaluate:
            evaluate(*s.value);
            if (s.value->op == Op::Assign && s.value->a->op == Op::LocalAddress) from_call_[static_cast<std::size_t>(s.value->a->local)] = has_call(*s.value->b);
            return;
        case Step::Kind::Label: put_label(s.label); break;
        case Step::Kind::Jump: jump(s.label).stays = s.leaves; break;
        case Step::Kind::Branch:
            at_bottom_ = s.repeats;
            branch(*s.value, s.label, s.when);
            at_bottom_ = false;
            break;
        case Step::Kind::Return: give_back(s.value); break;
        case Step::Kind::Switch: choose_case(s); break;
        }
        from_call_.assign(f_.locals.size(), false);
    }

    const Function& f_;
    std::vector<Reg> home_;
    std::deque<Node> made_;         // nodes that the function's tree has not
    bool at_bottom_ = false;        // in the test at a loop's end
    std::size_t rest_from_ = 0;     // where the search for a case goes on after it first gives up; 0: nowhere
    std::vector<bool> from_call_;   // the locals that a call gave their value in this straight piece of code
    Lowered out_;
    std::uint16_t line_ = 0;        // of the step that is being made
    const Node* held_ = nullptr;   // an address that is in registers now
    Operand held_place_;           // ... the memory there
};

}  // namespace

std::vector<bool> has_no_address(const Function& f) {
    std::vector<bool> may(f.locals.size());
    for (std::size_t i = 0; i < may.size(); ++i) may[i] = !f.locals[i].is_record && !f.locals[i].is_volatile;
    for (const Step& s : f.body)
        if (s.value) find_addresses(*s.value, f, may);
    return may;
}

std::vector<bool> can_be_in_register(const Function& f) {
    std::vector<bool> may = has_no_address(f);
    for (std::size_t i = 0; i < may.size(); ++i) may[i] = may[i] && f.locals[i].type != Type::Void && (f.locals[i].size <= 2 || f.locals[i].type == Type::Far);
    return may;
}

Lowered lower(const Function& function, const std::vector<bool>& in_register, const std::vector<RegSet>& homes) { return Lowering(function, in_register, homes).run(); }

}  // namespace cb::build::codegen16
