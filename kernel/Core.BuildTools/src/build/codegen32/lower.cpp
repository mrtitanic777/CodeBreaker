#include "build/codegen32/lower.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <set>
#include <utility>

#include "build/codegen32/in_order.hpp"
#include "build/codegen32/left_over.hpp"
#include "build/codegen32/products.hpp"
#include "build/codegen32/simplify.hpp"
#include "build/codegen32/switches.hpp"

namespace cb::build::codegen32 {

using codegen16::is_signed;
using codegen16::Local;
using codegen16::size_of;
using codegen16::Step;

namespace {

constexpr std::int32_t wrap_add(std::int32_t a, std::int32_t b) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b)); }
constexpr std::int32_t wrap_mul(std::int32_t a, std::int32_t b) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b)); }
bool is_power(std::int32_t v) { return v > 0 && std::has_single_bit(static_cast<std::uint32_t>(v)); }
int log_of(std::int32_t v) { return std::countr_zero(static_cast<std::uint32_t>(v)); }

bool has_call(const Node* n) {
    if (n == nullptr) return false;
    if (n->op == Op::Call) return true;
    return has_call(n->a) || has_call(n->b) || has_call(n->c);
}

// A sum: each term as many times as its number says, a number, and the address of one name.
struct Term {
    Node* node = nullptr;
    std::int32_t times = 1;
    int key = 0;
};
struct Sum {
    std::vector<Term> terms;
    std::int32_t number = 0;
    SymbolId symbol = 0;
    int local = -1;
    bool has_address() const { return symbol != 0 || local >= 0; }
};

class Lowering {
public:
    explicit Lowering(Function& f) : f_(f) {}

    Unit run() {
        u_.favour_size = f_.favour_size;
        u_.asks_frame = f_.keeps_frame;
        u_.labels = f_.labels;
        exit_ = new_label();
        about_the_locals();
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            if (two_stores(i)) i += 4;      // (the label after them is still to come)
            else {
                const std::size_t before = u_.code.size();
                statement(f_.body[i], i + 1 == f_.body.size());
                tell_line(u_.code, before, f_.body[i].line);
            }
        }
        Ins& label = emit(Mop::Label);
        label.label = exit_;
        Ins& ret = emit(Mop::Return);
        ret.pops = f_.pops;
        if (f_.result != Type::Void) ret.takes = bit(EAX);
        std::vector<LeftValue> left;
        for (std::size_t i = 0; i < f_.locals.size(); ++i)
            if (const Local& l = f_.locals[i]; l.left_in >= 0 && in_register_[i]) left.push_back({registers_[i], {l.left_in, l.left_by_call}});
        take_left_over(u_, left);
        return std::move(u_);
    }

private:
    int new_label() { return u_.labels++; }
    Ins& emit(Mop op, Operand a = {}, Operand b = {}, int size = 4) {
        Ins i;
        i.op = op;
        i.a = a;
        i.b = b;
        i.size = size;
        i.pushed = pushed_;
        u_.code.push_back(i);
        return u_.code.back();
    }

    // --- the variables ---
    void about_the_locals() {
        in_register_.assign(f_.locals.size(), true);
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            const Local& l = f_.locals[i];
            if (l.is_volatile || l.is_record || l.size > 4 || l.size == 3) in_register_[i] = false;
            u_.slots.push_back({l.size, l.parameter && l.passed < 0, l.offset, l.is_record});
        }
        for (const Step& s : f_.body) look(s.value);
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            const Local& l = f_.locals[i];
            const bool is_at_home = l.parameter && l.passed < 0 && !is_changed(static_cast<int>(i));
            registers_.push_back(in_register_[i] ? u_.make({.name = l.declared, .local = static_cast<int>(i), .variable = is_at_home ? -1 : static_cast<int>(i)}) : kNoReg);
        }
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            const Local& l = f_.locals[i];
            if (!l.parameter) continue;
            Operand home;
            home.kind = Operand::Kind::Memory;
            home.local = static_cast<int>(i);
            if (l.passed >= 0) emit(Mop::Mov, in_register_[i] ? in(registers_[i]) : home, in(static_cast<Reg>(l.passed)), l.size);
            else if (in_register_[i]) emit(Mop::Mov, in(registers_[i]), home, l.size);
        }
    }
    // Whether a variable that nothing has the address of is written.
    bool is_changed(int local) const { return changed_.contains(local); }
    void look(const Node* n) {
        if (n == nullptr) return;
        if (n->op == Op::Copy || n->op == Op::Record || n->op == Op::MakeFar || n->op == Op::SegmentOf || n->op == Op::SegmentRegister) throw NotYet("a record or a segment");
        const bool whole = (n->op == Op::Load || n->op == Op::Assign || n->op == Op::Update) && n->a->op == Op::LocalAddress && n->a->value == 0
                           && size_of(n->type) == f_.locals[static_cast<std::size_t>(n->a->local)].size;
        const bool direct = (n->op == Op::Load || n->op == Op::Assign || n->op == Op::Update) && n->a->op == Op::LocalAddress;
        if (direct && n->op != Op::Load) changed_.insert(n->a->local);
        if (direct && !whole) in_register_[static_cast<std::size_t>(n->a->local)] = false;
        if (n->op == Op::LocalAddress) {      // (where it goes is not followed)
            in_register_[static_cast<std::size_t>(n->local)] = false;
            u_.slots[static_cast<std::size_t>(n->local)].is_array = true;
        }
        if (!direct) look(n->a);
        look(n->b);
        look(n->c);
        for (const Node* a : n->arguments) look(a);
    }
    // The register of the variable a load, an assignment or a change is of.
    Reg variable(const Node* n) const { return n->a->op == Op::LocalAddress && n->a->value == 0 ? registers_[static_cast<std::size_t>(n->a->local)] : kNoReg; }

    // --- sums and addresses ---
    static bool is_sum(const Node* n) { return n->op == Op::Add || n->op == Op::Sub || n->op == Op::Negate; }
    void add_term(Sum& s, Node* n, std::int32_t times) {
        for (Term& t : s.terms)
            if (same_tree(t.node, n)) {
                t.times = wrap_add(t.times, times);
                return;
            }
        s.terms.push_back({n, times, 0});
    }
    void gather(Sum& s, Node* n, std::int32_t times) {
        switch (n->op) {
        case Op::Constant: s.number = wrap_add(s.number, wrap_mul(n->value, times)); return;
        case Op::Add:
            gather(s, n->a, times);
            gather(s, n->b, times);
            return;
        case Op::Sub:
            gather(s, n->a, times);
            gather(s, n->b, wrap_mul(times, -1));
            return;
        case Op::Negate: gather(s, n->a, wrap_mul(times, -1)); return;
        case Op::GlobalAddress: case Op::CodeAddress:
            if (times == 1 && !s.has_address()) {
                s.symbol = n->symbol;
                s.number = wrap_add(s.number, n->value);
                return;
            }
            break;
        case Op::LocalAddress:
            if (times == 1 && !s.has_address()) {
                s.local = n->local;
                s.number = wrap_add(s.number, n->value);
                return;
            }
            break;
        case Op::Cast: if (size_of(n->type) == 4 && size_of(n->a->type) == 4) return gather(s, n->a, times); break;
        case Op::Mul: case Op::Shl:
            if (n->b->op == Op::Constant && (n->op == Op::Mul || (n->b->value >= 0 && n->b->value < 31))) {
                const std::int32_t by = n->op == Op::Mul ? n->b->value : 1 << n->b->value;
                Sum inner;
                gather(inner, n->a, 1);
                if (!inner.has_address() && inner.terms.size() == 1) {
                    s.number = wrap_add(s.number, wrap_mul(inner.number, wrap_mul(by, times)));
                    add_term(s, inner.terms[0].node, wrap_mul(inner.terms[0].times, wrap_mul(by, times)));
                    return;
                }
                if (!inner.has_address() && inner.number != 0 && !inner.terms.empty()) {
                    s.number = wrap_add(s.number, wrap_mul(inner.number, wrap_mul(by, times)));
                    add_term(s, without_number(inner, n->a->type), wrap_mul(by, times));
                    return;
                }
                add_term(s, n->a, wrap_mul(by, times));
                return;
            }
            break;
        default: break;
        }
        add_term(s, n, times);
    }
    Node* without_number(const Sum& s, Type type) {
        Node* all = nullptr;
        for (const Term& t : s.terms) {
            Node* one = t.node;
            const std::int32_t times = t.times == std::numeric_limits<std::int32_t>::min() ? t.times : std::abs(t.times);
            const bool less = t.times < 0 && times > 0;
            if (times != 1) {
                Node* m = f_.make(Op::Mul, type);
                m->a = one;
                m->b = f_.constant(type, times);
                one = m;
            }
            if (all == nullptr && less) {
                Node* m = f_.make(Op::Negate, type);
                m->a = one;
                all = m;
            } else if (all == nullptr) all = one;
            else {
                Node* m = f_.make(less ? Op::Sub : Op::Add, type);
                m->a = all;
                m->b = one;
                all = m;
            }
        }
        return all;
    }
    void sort(Sum& s, Type type) {
        std::erase_if(s.terms, [](const Term& t) { return t.times == 0; });
        for (Term& t : s.terms) {
            put_in_order(f_, t.node);
            t.key = key_of(f_, t.node);
            if (t.times != 1 && t.times != -1) {      // (as the product it is)
                Node* m = f_.make(is_power(t.times) ? Op::Shl : Op::Mul, type);
                m->a = t.node;
                m->b = f_.constant(type, is_power(t.times) ? log_of(t.times) : t.times);
                t.key = key_of(f_, m);
            }
            if (is_less(t.times)) t.key = key_of_negated(t.key);
        }
        // Of equal ones the later goes first; not the first two of a longer sum, nor those taken away.
        if (s.terms.size() == 2) std::ranges::reverse(s.terms);
        else if (s.terms.size() > 2 && std::ranges::all_of(s.terms, [](const Term& t) { return !is_less(t.times); })) {
            std::rotate(s.terms.begin(), s.terms.begin() + 2, s.terms.end());
            std::reverse(s.terms.begin(), s.terms.end() - 2);
        }
        std::ranges::stable_sort(s.terms, [](const Term& a, const Term& b) { return a.key > b.key; });
        const auto first = std::ranges::find_if(s.terms, [](const Term& t) { return !is_less(t.times); });
        if (first != s.terms.end()) std::rotate(s.terms.begin(), first, first + 1);
    }
    // Whether a term is taken away. (-2^31 times is 2^31 times: added.)
    static bool is_less(std::int32_t times) { return times < 0 && times != std::numeric_limits<std::int32_t>::min(); }
    static bool is_scale(std::int32_t times) { return times == 1 || times == 2 || times == 4 || times == 8; }

    // A term by itself, as many times as it counts (without its sign).
    Operand term(const Term& t, int size) {
        const std::int32_t times = is_less(t.times) ? -t.times : t.times;
        if (times == 1) return value(t.node);
        const Operand v = value(t.node);
        if (v.is_immediate()) return number(wrap_mul(v.value, times));
        return times_number(v, times, size);
    }
    Operand times_number(const Operand& v, std::int32_t times, int size) {
        if (times < -1 && times != std::numeric_limits<std::int32_t>::min() && size == 4 && (!u_.favour_size || is_power(-times))) {
            const Operand positive = is_power(-times) || steps_of_product(0U - static_cast<std::uint32_t>(times)).size() != 0 ? times_number(v, -times, size) : Operand{};
            if (positive.is_register()) {
                const Reg r = u_.make();
                emit(Mop::Mov, in(r), positive);
                emit(Mop::Neg, in(r), {});
                return in(r);
            }
        }
        if (!u_.favour_size && size == 4 && times > 0 && !is_power(times))
            if (const std::optional<Operand> made = times_in_steps(v, static_cast<std::uint32_t>(times))) return *made;
        const Reg r = u_.make();
        if (is_power(times)) {
            emit(Mop::Mov, in(r), v, size);
            shift_by(r, log_of(times), size);
        } else {
            Ins& i = emit(Mop::Imul, in(r), v, std::max(size, 2));
            i.c = number(times);
        }
        return in(r);
    }
    // For speed: by steps when a few of them do.
    std::optional<Operand> times_in_steps(const Operand& v, std::uint32_t times) {
        const std::vector<ProductStep> steps = steps_of_product(times);
        if (steps.empty()) return std::nullopt;
        const Reg one = in_register(v);
        Reg so_far = one;
        const auto address = [&](Reg base, int scale) {
            so_far = lea(base, so_far, scale, 0);
        };
        const auto changed = [&](Reg first, Mop op, Reg second) {
            const Reg r = u_.make();
            emit(Mop::Mov, in(r), in(first));
            emit(op, in(r), in(second));
            so_far = r;
        };
        for (const ProductStep& s : steps) switch (s.kind) {
            case ProductStep::Kind::Times: address(so_far, s.count - 1); break;
            case ProductStep::Kind::Add: address(one, s.count); break;
            case ProductStep::Kind::PlusOne: changed(one, Mop::Add, so_far); break;
            case ProductStep::Kind::LessOne: changed(so_far, Mop::Sub, one); break;
            case ProductStep::Kind::Shift: {
                const Reg r = u_.make();
                emit(Mop::Mov, in(r), in(so_far));
                shift_by(r, s.count, 4);
                so_far = r;
                break;
            }
        }
        return in(so_far);
    }
    void shift_by(Reg r, int count, int size) {
        if (count == 1) emit(Mop::Add, in(r), in(r), size);
        else emit(Mop::Shl, in(r), number(count), size);
    }
    Reg in_register(const Operand& o, int size = 4) {
        if (o.is_register()) return o.reg;
        const Reg r = u_.make();
        emit(Mop::Mov, in(r), o, size);
        return r;
    }
    Reg copy_of(const Operand& o, int size) {
        const Reg r = u_.make();
        emit(Mop::Mov, in(r), o, size);
        return r;
    }

    // What a load, an assignment or a change is of.
    Operand memory_of(const Node* n) {
        Operand m = memory(n->a);
        m.is_volatile = n->is_volatile;
        return m;
    }
    // What an address is, as an operand of an instruction.
    Operand memory(Node* address, std::int32_t plus = 0) {
        Sum s;
        gather(s, address, 1);
        sort(s, Type::U32);
        s.number = wrap_add(s.number, plus);
        Operand m;
        m.kind = Operand::Kind::Memory;
        m.symbol = s.symbol;
        m.local = s.local;
        m.value = s.number;
        // Two registers fit in it, one of them 2, 4 or 8 times; what is more is added before.
        std::size_t index = s.terms.size();
        for (std::size_t i = 0; i < s.terms.size(); ++i)
            if (s.terms[i].times != 1 && is_scale(s.terms[i].times)) {
                index = i;
                break;
            }
        std::vector<Term> rest;
        for (std::size_t i = 0; i < s.terms.size(); ++i)
            if (i != index) rest.push_back(s.terms[i]);
        const auto put_index = [&] {
            m.scale = s.terms[index].times;
            m.index = in_register(value(s.terms[index].node));
        };
        const bool index_first = index == 0 && s.terms.size() > 1;
        if (index < s.terms.size() && (index_first || rest.empty())) put_index();
        if (rest.size() == 1 && rest[0].times == 1) m.base = in_register(value(rest[0].node));
        else if (rest.size() == 2 && rest[0].times == 1 && rest[1].times == 1 && index == s.terms.size()) {
            m.base = in_register(value(rest[0].node));
            m.index = in_register(value(rest[1].node));
        } else if (!rest.empty()) {
            Sum part;
            part.terms = rest;
            m.base = in_register(added(part, 4, false));
        }
        if (index < s.terms.size() && m.index == kNoReg) put_index();
        return m;
    }

    // The terms (in their order) and the number added up. `leads`: the sum is returned or put in a variable, where the last step may go to another register.
    Operand added(Sum s, int size, bool leads) {
        if (s.has_address()) throw NotYet("an address in a sum");
        if (s.terms.empty()) return number(s.number);
        if (is_less(s.terms[0].times)) {
            if (s.number != 0) {      // 5 - a - b
                const Reg r = copy_of(number(s.number), size);
                for (const Term& t : s.terms) emit(Mop::Sub, in(r), term(t, size), size);
                return in(r);
            }
            for (Term& t : s.terms) t.times = wrap_mul(t.times, -1);
            const Operand v = added(s, size, false);
            const Reg r = copy_of(v, size);
            emit(Mop::Neg, in(r), {}, size);
            return in(r);
        }
        const bool wide = size == 4;
        std::size_t count = s.terms.size();
        if (count == 1) {
            const Term& t = s.terms[0];
            if (wide && s.number != 0 && is_scale(t.times)) {
                const Operand v = value(t.node);
                if (v.is_immediate()) return number(wrap_add(wrap_mul(v.value, t.times), s.number));
                return in(lea(t.times == 1 ? v.reg : kNoReg, t.times == 1 ? kNoReg : v.reg, t.times, s.number));
            }
            const Operand v = term(t, size);
            if (s.number == 0) return v;
            const Reg r = copy_of(v, size);
            emit(Mop::Add, in(r), number(s.number), size);
            return in(r);
        }
        // the first two of only two, or the others and the last one
        const Term last = s.terms.back();
        const bool ends_in_lea = wide && last.times > 0 && is_scale(last.times) && (leads || count == 2);
        if (count == 2 && ends_in_lea && is_scale(s.terms[0].times) && (s.terms[0].times == 1 || last.times == 1)) {
            const Reg x = in_register(value(s.terms[0].node)), y = in_register(value(last.node));
            if (leads || s.number != 0 || s.terms[0].times != 1 || last.times != 1 || (is_leaf(s.terms[0].node) && is_leaf(last.node)))
                return in(s.terms[0].times == 1 ? lea(x, y, last.times, s.number) : lea(y, x, s.terms[0].times, s.number));
            const Reg r = copy_of(in(x), size);
            emit(Mop::Add, in(r), in(y), size);
            return in(r);
        }
        Reg r = kNoReg;
        const std::size_t before = ends_in_lea ? count - 1 : count;
        std::size_t from = 1;
        if (wide && before >= 2 && s.terms[0].times == 1 && s.terms[1].times == 1 && is_leaf(s.terms[0].node) && is_leaf(s.terms[1].node) && !ends_in_lea) {
            const Reg x = in_register(value(s.terms[0].node)), y = in_register(value(s.terms[1].node));
            r = lea(x, y, 1, 0);
            from = 2;
        } else r = copy_of(term(s.terms[0], size), size);
        for (std::size_t i = from; i < before; ++i) emit(is_less(s.terms[i].times) ? Mop::Sub : Mop::Add, in(r), term(s.terms[i], size), size);
        if (ends_in_lea) {
            const Reg z = in_register(value(last.node));
            return in(lea(r, z, last.times, s.number));
        }
        if (s.number != 0) emit(Mop::Add, in(r), number(s.number), size);
        return in(r);
    }
    Reg lea(Reg base, Reg index, int scale, std::int32_t plus) {
        const Reg r = u_.make();
        Operand m;
        m.kind = Operand::Kind::Memory;
        m.base = base;
        m.index = index;
        m.scale = scale;
        m.value = plus;
        emit(Mop::Lea, in(r), m);
        return r;
    }
    bool is_leaf(const Node* n) const { return n->op == Op::Load && (variable(n) != kNoReg || n->a->op == Op::GlobalAddress); }

    Operand sum(Node* n, bool leads) {
        const int size = size_of(n->type);
        Sum s;
        gather(s, n, 1);
        sort(s, n->type);
        if (s.has_address()) return address_value(n);
        return added(std::move(s), size, leads);
    }
    Operand address_value(Node* n) {
        const Operand m = memory(n);
        if (m.symbol != 0 && m.base == kNoReg && m.index == kNoReg) {
            Operand o = number(m.value);
            o.symbol = m.symbol;
            return o;
        }
        const Reg r = u_.make();
        if (m.symbol != 0 && m.scale == 1 && m.index == kNoReg) {
            Operand o = number(m.value);
            o.symbol = m.symbol;
            emit(Mop::Mov, in(r), in(m.base));
            emit(Mop::Add, in(r), o);
            return in(r);
        }
        emit(Mop::Lea, in(r), m);
        return in(r);
    }

    // --- values ---
    // A value: a number, a variable's own register (never to be written) or a new one.
    Operand value(Node* n, bool leads = false) {
        const int size = size_of(n->type);
        switch (n->op) {
        case Op::Constant: return number(n->value);
        case Op::GlobalAddress: case Op::CodeAddress: {
            Operand o = number(n->value);
            o.symbol = n->symbol;
            return o;
        }
        case Op::LocalAddress: return address_value(n);
        case Op::Load: {
            if (variable(n) != kNoReg) return in(variable(n));
            const Operand m = memory_of(n);
            const Reg r = u_.make({m.symbol != 0 && m.base == kNoReg && m.index == kNoReg ? f_.declared[m.symbol - 1] + m.value : -1, -1, false});
            emit(Mop::Mov, in(r), m, size);
            return in(r);
        }
        case Op::Cast: return conversion(n, leads);
        case Op::Negate: case Op::Add: case Op::Sub: return sum(n, leads);
        case Op::Complement: {
            const Reg r = copy_of(value(n->a), size);
            emit(Mop::Not, in(r), {}, size);
            return in(r);
        }
        case Op::Mul: case Op::And: case Op::Or: case Op::Xor: return binary(n);
        case Op::Shl: case Op::Shr: case Op::RotateLeft: case Op::RotateRight: return shift(n);
        case Op::Absolute: return without_sign(value(n->a));
        case Op::Div: case Op::Mod: return divide(n);
        case Op::Assign: return assign(n);
        case Op::Update: return update(n, true);
        case Op::Comma: effect(n->a); return value(n->b, leads);
        case Op::Call: return call(n, true);
        case Op::Compare: case Op::Not: case Op::AndAnd: case Op::OrOr: return truth(n);
        case Op::Choose: return choose(n);
        default: throw NotYet("an operator");
        }
    }

    Operand conversion(Node* n, bool leads) {
        const int to = size_of(n->type), from = size_of(n->a->type);
        const Operand v = value(n->a, leads && to == from);
        if (v.is_immediate()) {
            if (v.symbol != 0) {
                if (to == 4) return v;
                return in(in_register(v));
            }
            return number(fit(fit(v.value, n->a->type), n->type));
        }
        if (to <= from) return v;
        const Reg r = u_.make();
        emit(is_signed(n->a->type) ? Mop::MovSign : Mop::MovZero, in(r), v, from);
        return in(r);
    }
    static std::int32_t fit(std::int32_t v, Type t) {
        switch (t) {
        case Type::I8: return static_cast<std::int8_t>(v);
        case Type::U8: return static_cast<std::uint8_t>(v);
        case Type::I16: return static_cast<std::int16_t>(v);
        case Type::U16: return static_cast<std::uint16_t>(v);
        default: return v;
        }
    }

    static Mop plain(Op op) {
        switch (op) {
        case Op::Add: return Mop::Add;
        case Op::Sub: return Mop::Sub;
        case Op::And: return Mop::And;
        case Op::Or: return Mop::Or;
        case Op::Xor: return Mop::Xor;
        case Op::Mul: return Mop::Imul;
        case Op::Shl: return Mop::Shl;
        default: throw NotYet("a change in place of another kind");
        }
    }
    Operand binary(Node* n) {
        int size = size_of(n->type);
        if (n->op == Op::Mul && size == 1) size = 4;      // (only the low byte counts)
        if (n->op == Op::Mul && n->b->op == Op::Constant) {
            const Operand v = value(n->a);
            if (v.is_immediate()) throw NotYet("a product of numbers");
            return times_number(v, n->b->value, size);
        }
        Node* left = n->a;
        // a byte or a word made wider without need: the number takes the upper part away
        if (n->op == Op::And && n->b->op == Op::Constant && left->op == Op::Cast && size_of(left->a->type) < size && size_of(left->a->type) < 4
            && (static_cast<std::uint32_t>(n->b->value) >> (8 * size_of(left->a->type))) == 0) left = left->a;
        Reg r = kNoReg;
        Operand y;
        if (has_call(n->b) && !has_call(n->a)) {
            y = value(n->b);
            r = copy_of(value(left), std::min(size, 4));
        } else {
            r = copy_of(value(left), size);
            y = value(n->b);
        }
        if (n->op == Op::Mul && y.is_immediate()) y = in(in_register(y));
        emit(plain(n->op), in(r), y, size);
        return in(r);
    }
    Operand shift(Node* n) {
        const int size = size_of(n->type);
        const Mop op = n->op == Op::RotateLeft ? Mop::Rol : n->op == Op::RotateRight ? Mop::Ror : n->op == Op::Shl ? Mop::Shl : is_signed(n->type) ? Mop::Sar : Mop::Shr;
        if (n->b->op == Op::Constant) {
            const Reg r = copy_of(value(n->a), size);
            const int count = n->b->value & 31;
            if (op == Mop::Shl) shift_by(r, count, size);
            else if (count != 0 || (op != Mop::Rol && op != Mop::Ror)) emit(op, in(r), number(count), size);
            return in(r);
        }
        Operand count;
        Reg r = kNoReg;
        if (has_call(n->b) && !has_call(n->a)) {
            count = value(n->b);
            r = copy_of(value(n->a), size);
        } else {
            r = copy_of(value(n->a), size);
            count = value(n->b);
        }
        emit(Mop::Mov, in(ECX), count);
        emit(op, in(r), in(ECX), size);
        return in(r);
    }
    Operand divide(Node* n) {
        if (size_of(n->type) != 4) throw NotYet("a division of another size");
        const bool with_sign = is_signed(n->type), rest = n->op == Op::Mod;
        const bool simple = n->b->op == Op::Constant && with_sign && is_power(n->b->value) && n->b->value > 1;
        Operand by, v;
        if (!simple) {
            if (has_call(n->a) && !has_call(n->b)) v = value(n->a);
            by = value(n->b);
            if (by.is_immediate()) by = in(in_register(by));
        }
        if (v.kind == Operand::Kind::None) v = value(n->a);
        return divided(v, by, simple ? n->b->value : 0, with_sign, rest);
    }
    Operand divided(const Operand& v, const Operand& by, std::int32_t power, bool with_sign, bool rest) {
        emit(Mop::Mov, in(EAX), v);
        if (power != 0) {
            emit(Mop::Cdq);
            if (rest) {
                emit(Mop::Xor, in(EAX), in(EDX));
                emit(Mop::Sub, in(EAX), in(EDX));
                emit(Mop::And, in(EAX), number(power - 1));
                emit(Mop::Xor, in(EAX), in(EDX));
                emit(Mop::Sub, in(EAX), in(EDX));
            } else {
                if (power == 2) emit(Mop::Sub, in(EAX), in(EDX));
                else {
                    emit(Mop::And, in(EDX), number(power - 1));
                    emit(Mop::Add, in(EAX), in(EDX));
                }
                emit(Mop::Sar, in(EAX), number(log_of(power)));
            }
            return in(copy_of(in(EAX), 4));
        }
        emit(with_sign ? Mop::Cdq : Mop::ZeroEdx);
        emit(with_sign ? Mop::Idiv : Mop::Div, by);
        return in(copy_of(in(rest ? EDX : EAX), 4));
    }

    // --- what changes something ---
    Operand assign(Node* n) {
        const int size = size_of(n->type);
        if (const Reg r = variable(n); r != kNoReg) {
            emit(Mop::Mov, in(r), value(n->b, true), size);
            return in(r);
        }
        const bool address_first = is_leaf(n->b) || n->b->op == Op::Constant || (has_call(n->a) && !has_call(n->b));
        Operand m, v;
        if (address_first) {
            m = memory_of(n);
            v = value(n->b);
        } else {
            v = value(n->b);
            m = memory_of(n);
        }
        emit(Mop::Mov, m, v, size);
        return v;
    }
    Operand update(Node* n, bool wanted) {
        const int size = size_of(n->type);
        const bool shifts = n->binary == Op::Shl || n->binary == Op::Shr;
        const Mop shift_op = n->binary == Op::Shl ? Mop::Shl : is_signed(n->type) ? Mop::Sar : Mop::Shr;
        if (const Reg r = variable(n); r != kNoReg) {      // (only one whose old value is wanted)
            const Reg old = copy_of(in(r), size);
            changed(r, n, value(n->b), size);
            return in(old);
        }
        Operand y = value(n->b);
        const Operand m = memory_of(n);
        const bool direct = m.base == kNoReg && m.index == kNoReg;
        const bool adds = n->binary == Op::Add || n->binary == Op::Sub;
        const bool divides = n->binary == Op::Div || n->binary == Op::Mod;
        if (!wanted && !divides && n->binary != Op::Mul && (adds || !direct || n->is_volatile)) {
            if (shifts && !y.is_immediate()) {
                emit(Mop::Mov, in(ECX), y);
                y = in(ECX);
            } else if (shifts) y = number(y.value & 31);
            if (shifts && y.is_immediate() && y.value == 0) return {};
            emit(shifts ? shift_op : plain(n->binary), m, y, size);
            return {};
        }
        if (n->binary == Op::Mul && !wanted && size != 1 && !y.is_immediate()) {
            const Reg r = copy_of(y, size);
            emit(Mop::Imul, in(r), m, size);
            emit(Mop::Mov, m, in(r), size);
            return {};
        }
        const Reg r = u_.make();
        emit(Mop::Mov, in(r), m, size);
        const Reg now = n->old_value ? copy_of(in(r), size) : r;
        changed(now, n, y, size);
        emit(Mop::Mov, m, in(now), size);
        return in(r);
    }
    void changed(Reg r, const Node* n, Operand y, int size) {
        switch (n->binary) {
        case Op::Shl: case Op::Shr: {
            const Mop op = n->binary == Op::Shl ? Mop::Shl : is_signed(n->type) ? Mop::Sar : Mop::Shr;
            if (y.is_immediate()) {
                if ((y.value & 31) == 0) return;
                if (op == Mop::Shl) shift_by(r, y.value & 31, size);
                else emit(op, in(r), number(y.value & 31), size);
                return;
            }
            emit(Mop::Mov, in(ECX), y);
            emit(op, in(r), in(ECX), size);
            return;
        }
        case Op::Div: case Op::Mod: {
            if (size != 4) throw NotYet("a division of another size");
            if (y.is_immediate()) y = in(in_register(y));
            emit(Mop::Mov, in(r), divided(in(r), y, 0, is_signed(n->type), n->binary == Op::Mod));
            return;
        }
        case Op::Mul:
            if (y.is_immediate()) {
                Ins& i = emit(Mop::Imul, in(r), in(r), std::max(size, 2));
                i.c = y;
            } else emit(Mop::Imul, in(r), y, size == 1 ? 4 : size);
            return;
        default: emit(plain(n->binary), in(r), y, size);
        }
    }
    // A tree of which only what it changes is wanted.
    void effect(Node* n) {
        if (n == nullptr || !changes_something(n)) return;
        switch (n->op) {
        case Op::Assign: assign(n); return;
        case Op::Update:
            n->old_value = false;
            update(n, variable(n) != kNoReg);
            return;
        case Op::Call: call(n, false); return;
        case Op::Load:      // (a volatile one: read, and nothing done with it)
            if (n->is_volatile) emit(Mop::Test, memory_of(n), number(0), 1);
            else effect(n->a);
            return;
        case Op::AndAnd: case Op::OrOr: case Op::Choose: {
            const int no = new_label();
            if (n->op == Op::Choose) {
                const int end = new_label();
                branch(n->a, no, false);
                effect(n->b);
                jump(end);
                label(no);
                effect(n->c);
                label(end);
                return;
            }
            branch(n->a, no, n->op == Op::OrOr);
            effect(n->b);
            label(no);
            return;
        }
        default:
            effect(n->a);
            effect(n->b);
            effect(n->c);
        }
    }

    Operand call(Node* n, bool wanted) {
        u_.calls = true;
        const int before = pushed_;
        RegSet takes = 0;
        std::vector<std::pair<Reg, Operand>> given;
        for (std::size_t i = n->arguments.size(); i-- > 0;) {
            Node* a = n->arguments[i];
            Operand v = value(a);
            const int passed = n->registers.empty() ? -1 : n->registers[i];
            if (passed >= 0) {
                given.emplace_back(static_cast<Reg>(passed), v);
                continue;
            }
            if (v.is_immediate() && v.symbol == 0) v.value = fit(v.value, a->type);
            emit(Mop::Push, v);
            pushed_ += 4;
        }
        Operand to;
        SymbolId symbol = 0;
        if (n->a->op == Op::CodeAddress && n->a->value == 0) symbol = n->a->symbol;
        else to = in(in_register(value(n->a)));
        for (const auto& [r, v] : given) {
            emit(Mop::Mov, in(r), v);
            takes |= bit(r);
        }
        Ins& c = emit(symbol != 0 ? Mop::Call : Mop::CallThrough, to);
        c.symbol = symbol;
        c.takes = takes;
        const int bytes = pushed_ - before;
        c.pops = n->callee_pops ? bytes : 0;
        c.pops_unknown = n->pops_unknown && bytes != 0;
        u_.asks_frame = u_.asks_frame || c.pops_unknown;
        if (n->callee_pops) pushed_ = before;
        else if (bytes != 0) {
            emit(Mop::Add, in(ESP), number(bytes));
            pushed_ = before;
        }
        if (!wanted) return {};
        return in(copy_of(in(EAX), size_of(n->type)));
    }

    // --- conditions ---
    void label(int n) { emit(Mop::Label).label = n; }
    void jump(int to) { emit(Mop::Jump).label = to; }
    void jump_if(Condition c, int to) {
        Ins& i = emit(Mop::JumpIf);
        i.label = to;
        i.condition = c;
    }
    // Goes to `to` when the tree is not 0 (`when`) or is 0.
    // (x, y) != 0 and a truth made wider, by what decides them: Visual C++ makes 0 or 1 of them first.
    Node* decided_by(Node* n) {
        while (n->op == Op::Compare && (n->relation == Relation::Equal || n->relation == Relation::NotEqual) && n->b->op == Op::Constant && n->b->value == 0) {
            Node* a = n->a;
            while (a->op == Op::Cast && is_truth(a->a)) a = a->a;
            if (a->op == Op::Comma) {
                effect(a->a);
                a = a->b;
            } else if (a == n->a) break;
            Node* now = f_.make(Op::Compare, n->type);
            now->a = a;
            now->b = f_.constant(a->type, 0);
            now->relation = n->relation;
            n = now;
            if (is_truth(a)) break;
        }
        return n;
    }
    static bool is_truth(const Node* n) { return n->op == Op::Not || n->op == Op::Compare || n->op == Op::AndAnd || n->op == Op::OrOr; }
    void branch(Node* n, int to, bool when) {
        if (f_.shortest) n = decided_by(n);
        if (goes_deeper(n)) return branch(n->a, to, turns(n) ? !when : when);
        switch (n->op) {
        case Op::Constant:
            if ((n->value != 0) == when) jump(to);
            return;
        case Op::AndAnd: case Op::OrOr: {
            if ((n->op == Op::OrOr) == when) {
                branch(n->a, to, when);
                branch(n->b, to, when);
            } else {
                const int past = new_label();
                branch(n->a, past, !when);
                branch(n->b, to, when);
                label(past);
            }
            return;
        }
        case Op::Comma: effect(n->a); return branch(n->b, to, when);
        case Op::Compare: {
            narrow(n);
            const int size = size_of(n->a->type);
            const bool with_sign = is_signed(n->a->type);
            auto [a, b] = both(n->a, n->b);
            if (a.is_immediate()) a = in(copy_of(a, size));
            emit(Mop::Cmp, a, b, size);
            const Condition c = condition_of(n->relation, with_sign);
            jump_if(when ? c : opposite(c), to);
            return;
        }
        default: {
            n = tested(n);
            const int size = size_of(n->type);
            Operand v = value(n);
            if (v.is_immediate()) v = in(copy_of(v, 4));
            emit(Mop::Cmp, v, number(0), size);
            jump_if(when ? Condition::NotEqual : Condition::Equal, to);
        }
        }
    }

    // --- values of conditions ---
    // Of a tree of which only whether it is 0 counts: what was made wider is taken as it was before.
    Node* tested(Node* n) {
        while (n->op == Op::Cast && size_of(n->type) >= size_of(n->a->type)) n = n->a;
        if (n->op == Op::And && n->b->op == Op::Constant && n->a->op == Op::Cast) {
            Node* from = n->a->a;
            const int size = size_of(from->type);
            if (size < size_of(n->a->type) && (static_cast<std::uint32_t>(n->b->value) >> (8 * size)) == 0) {
                n->type = from->type;
                n->a = from;
                n->b = f_.constant(from->type, fit(n->b->value, from->type));
            }
        }
        return n;
    }
    // A byte or a word compared with a number it can hold is compared as it is.
    void narrow(Node* n) {
        if (n->b->op != Op::Constant || n->a->op != Op::Cast) return;
        Node* from = n->a->a;
        if (size_of(from->type) >= size_of(n->a->type) || fit(n->b->value, from->type) != n->b->value) return;
        const bool equality = n->relation == Relation::Equal || n->relation == Relation::NotEqual;
        if (!equality && is_signed(from->type) && !is_signed(n->a->type)) return;
        n->a = from;
        n->b = f_.constant(from->type, n->b->value);
    }
    std::pair<Operand, Operand> both(Node* x, Node* y) {
        if (has_call(y) && !has_call(x)) {
            const Operand b = value(y);
            const Operand a = value(x);
            return {a, b};
        }
        const Operand a = value(x);
        return {a, value(y)};
    }
    // Conditions that can be put into the carry.
    struct Carry {
        bool when = false;          // what the condition is when the carry is set
        bool of_zero = false;       // the carry says that something is 0
    };
    static bool fits_carry(const Node* n) {
        if (n->op == Op::Compare) return n->relation == Relation::Equal || n->relation == Relation::NotEqual || !is_signed(n->a->type);
        return n->op != Op::AndAnd && n->op != Op::OrOr && n->op != Op::Constant && n->op != Op::Comma && n->op != Op::Choose;
    }
    Carry carry(Node* n) {
        const auto is_zero = [&](Node* x) {
            x = tested(x);
            Operand v = value(x);
            if (v.is_immediate()) v = in(copy_of(v, 4));
            emit(Mop::Cmp, v, number(1), size_of(x->type));
        };
        if (n->op != Op::Compare) {
            is_zero(n);
            return {false, true};
        }
        if (n->relation == Relation::Equal || n->relation == Relation::NotEqual) {
            const bool equal = n->relation == Relation::Equal;
            if (n->b->op == Op::Constant && n->b->value == 0) is_zero(n->a);
            else {
                narrow(n);
                const int size = size_of(n->a->type);
                const auto [x, y] = both(n->a, n->b);
                const Reg d = copy_of(x, size);
                emit(Mop::Sub, in(d), y, size);
                emit(Mop::Cmp, in(d), number(1), size);
            }
            return {equal, true};
        }
        narrow(n);
        const int size = size_of(n->a->type);
        const bool swap = n->relation == Relation::Greater || n->relation == Relation::LessEqual;
        auto [x, y] = both(n->a, n->b);
        if (swap) std::swap(x, y);
        if (x.is_immediate()) x = in(copy_of(x, size));
        emit(Mop::Cmp, x, y, size);
        return {n->relation == Relation::Less || n->relation == Relation::Greater, false};
    }
    // !!x and (x == y) != 0 are conditions of what is in them.
    static bool goes_deeper(const Node* n) {
        if (n->op == Op::Not) return true;
        if (n->op != Op::Compare || (n->relation != Relation::Equal && n->relation != Relation::NotEqual) || n->b->op != Op::Constant || n->b->value != 0) return false;
        const Op a = n->a->op;
        return a == Op::Not || a == Op::Compare || a == Op::AndAnd || a == Op::OrOr;
    }
    static bool turns(const Node* n) { return n->op == Op::Not || n->relation == Relation::Equal; }
    // The condition that decided_by() finds in a comparison with 0; null: none.
    static const Node* condition_in(const Node* n) {
        if (n->op != Op::Compare || (n->relation != Relation::Equal && n->relation != Relation::NotEqual) || n->b->op != Op::Constant || n->b->value != 0) return nullptr;
        for (const Node* a = n->a;; a = a->b) {
            while (a->op == Op::Cast && is_truth(a->a)) a = a->a;
            if (is_truth(a)) return a;
            if (a->op != Op::Comma) return nullptr;
        }
    }
    // Whether branch() makes one comparison and one jump of it, the jump last.
    bool is_plain(const Node* n) const {
        while (true) {
            const Node* in = goes_deeper(n) ? n->a : f_.shortest ? condition_in(n) : nullptr;
            if (in == nullptr) break;
            n = in;
        }
        return n->op != Op::AndAnd && n->op != Op::OrOr && n->op != Op::Constant && n->op != Op::Comma;
    }
    // Takes back the jump that branch() has ended with.
    Ins last_jump() {
        const Ins jump = u_.code.back();
        if (jump.op != Mop::JumpIf) throw NotYet("a condition of more than one jump");
        u_.code.pop_back();
        return jump;
    }
    // A comparison and its jump with a number put in `r` between them.
    void branch_with(Node* n, int to, bool when, Reg r, std::int32_t v) {
        branch(n, to, when);
        const Ins jump = last_jump();
        emit(Mop::Mov, in(r), number(v));
        u_.code.push_back(jump);
    }
    // One of two numbers.
    Operand pick(Node* n, std::int32_t yes, std::int32_t no, bool yes_first = false) {
        if (yes == 1 && no == 0) yes_first = true;
        while (goes_deeper(n)) {
            if (turns(n)) {
                std::swap(yes, no);
                yes_first = !yes_first;
            }
            n = n->a;
        }
        if (yes == 1 && no == 0) {
            Node* bits = n->op == Op::Compare && n->relation == Relation::NotEqual && n->b->op == Op::Constant && n->b->value == 0 ? n->a : n;
            if (bits->op == Op::And && size_of(bits->type) == 4 && bits->b->op == Op::Constant && std::has_single_bit(static_cast<std::uint32_t>(bits->b->value))) {
                const Reg r = copy_of(value(bits), 4);
                const int count = std::countr_zero(static_cast<std::uint32_t>(bits->b->value));
                if (count != 0) emit(Mop::Shr, in(r), number(count));
                return in(r);
            }
        }
        const Reg r = u_.make();
        if (fits_carry(n)) {
            const Carry c = carry(n);
            const std::int32_t set = c.when ? yes : no, clear = c.when ? no : yes;
            const std::int32_t more = wrap_add(set, wrap_mul(clear, -1));
            const bool negates = c.of_zero && set == 1 && clear == 0;
            if ((more == 1 && !negates) || (set == 0 && more != -1)) {
                emit(Mop::Mov, in(r), number(set));
                emit(Mop::Adc, in(r), number(-1));
                if (more != 1) emit(Mop::And, in(r), number(clear));
                return in(r);
            }
            emit(Mop::Sbb, in(r), in(r));
            if (negates) emit(Mop::Neg, in(r));
            else if (more != -1) emit(Mop::And, in(r), number(more));
            if (clear != 0) emit(Mop::Add, in(r), number(clear));
            return in(r);
        }
        const int end = new_label();
        if ((n->op == Op::AndAnd || n->op == Op::OrOr) && is_plain(n->b)) {
            const bool all = n->op == Op::AndAnd;
            const int other = new_label();
            branch(n->a, other, !all);
            branch_with(n->b, end, all, r, all ? yes : no);
            label(other);
            emit(Mop::Mov, in(r), number(all ? no : yes));
        } else if (is_plain(n)) {
            branch_with(n, end, yes_first, r, yes_first ? yes : no);
            emit(Mop::Mov, in(r), number(yes_first ? no : yes));
        } else {
            const int other = new_label();
            branch(n, other, false);
            emit(Mop::Mov, in(r), number(yes));
            jump(end);
            label(other);
            emit(Mop::Mov, in(r), number(no));
        }
        label(end);
        return in(r);
    }
    Operand truth(Node* n) { return pick(n, 1, 0); }
    Operand choose(Node* n) {
        const int size = size_of(n->type);
        if (n->type == Type::Void) throw NotYet("a choice without a value");
        const bool yes = n->b->op == Op::Constant, no = n->c->op == Op::Constant;
        if (yes && no && n->b->value != n->c->value) return pick(n->a, n->b->value, n->c->value, n->value != 0);
        if (size == 4 && is_signed(n->type))
            if (const auto v = absolute(n)) return *v;
        if (size == 4)
            if (const auto v = smaller_or_larger(n)) return *v;
        const Reg r = u_.make();
        const int end = new_label();
        if (yes != no && is_plain(n->a)) {
            branch_with(n->a, end, yes, r, yes ? n->b->value : n->c->value);
            emit(Mop::Mov, in(r), value(yes ? n->c : n->b), size);
            label(end);
            return in(r);
        }
        const int other = new_label();
        const bool relation = n->a->op == Op::Compare && !goes_deeper(n->a) && !(n->a->b->op == Op::Constant && n->a->b->value == 0);
        branch(n->a, other, relation);      // (of two compared the second value is first)
        emit(Mop::Mov, in(r), value(relation ? n->c : n->b), size);
        jump(end);
        label(other);
        emit(Mop::Mov, in(r), value(relation ? n->b : n->c), size);
        label(end);
        return in(r);
    }
    // x < 0 ? -x : x
    std::optional<Operand> absolute(const Node* n) {
        const Node* c = n->a;
        if (c->op != Op::Compare || c->b->op != Op::Constant || c->b->value != 0 || !is_signed(c->a->type) || size_of(c->a->type) != 4 || c->relation == Relation::Equal || c->relation == Relation::NotEqual)
            return std::nullopt;
        const bool negative = c->relation == Relation::Less || c->relation == Relation::LessEqual;
        const Node *minus = negative ? n->b : n->c, *plain = negative ? n->c : n->b;
        if (minus->op != Op::Negate || !same_tree(minus->a, plain) || !same_tree(plain, c->a)) return std::nullopt;
        return without_sign(value(c->a));
    }
    Operand without_sign(const Operand& v) {
        emit(Mop::Mov, in(EAX), v);
        emit(Mop::Cdq);
        emit(Mop::Xor, in(EAX), in(EDX));
        emit(Mop::Sub, in(EAX), in(EDX));
        return in(copy_of(in(EAX), 4));
    }
    // x < y ? x : y
    std::optional<Operand> smaller_or_larger(const Node* n) {
        const Node* c = n->a;
        if (c->op != Op::Compare || !is_signed(c->a->type) || size_of(c->a->type) != 4 || c->relation == Relation::Equal || c->relation == Relation::NotEqual) return std::nullopt;
        const bool in_order = same_tree(n->b, c->a) && same_tree(n->c, c->b), other_way = same_tree(n->b, c->b) && same_tree(n->c, c->a);
        if (!in_order && !other_way) return std::nullopt;
        const bool less = c->relation == Relation::Less || c->relation == Relation::LessEqual;
        const Reg r = copy_of(value(c->a), 4);
        const Operand y = value(c->b);
        emit(Mop::Cmp, in(r), y);
        const int end = new_label();
        jump_if(less == in_order ? Condition::Less : Condition::Greater, end);
        emit(Mop::Mov, in(r), y);
        label(end);
        return in(r);
    }
    // if (c) g = 1; else g = 2;
    bool two_stores(std::size_t at) {
        if (at + 5 >= f_.body.size()) return false;
        const Step *s = &f_.body[at];
        const auto stores = [](const Step& one) {
            return one.kind == Step::Kind::Evaluate && one.value != nullptr && one.value->op == Op::Assign && one.value->a->op == Op::GlobalAddress && one.value->b->op == Op::Constant && !one.value->is_volatile;
        };
        if (s[0].kind != Step::Kind::Branch || !is_plain(s[0].value) || !stores(s[1]) || s[2].kind != Step::Kind::Jump || s[3].kind != Step::Kind::Label || s[3].label != s[0].label || !stores(s[4])
            || s[5].kind != Step::Kind::Label || s[5].label != s[2].label || !same_tree(s[1].value->a, s[4].value->a) || s[1].value->type != s[4].value->type) return false;
        int used = 0;
        for (const Step& one : f_.body) {
            used += (one.kind == Step::Kind::Branch || one.kind == Step::Kind::Jump || one.kind == Step::Kind::Switch) && one.label == s[3].label;
            for (const auto& c : one.cases) used += c.label == s[3].label;
        }
        if (used != 1) return false;
        put_in_order(f_, s[0].value);
        const int size = size_of(s[1].value->type);
        branch(s[0].value, s[5].label, !s[0].when);
        const Ins jump = last_jump();
        const Operand m = memory(s[1].value->a);
        emit(Mop::Mov, m, number(s[1].value->b->value), size);
        u_.code.push_back(jump);
        emit(Mop::Mov, m, number(s[4].value->b->value), size);
        return true;
    }

    void through_table(Reg r, const Search& k) {
        const int n = tables_++;
        if (k.number != 0) {
            r = copy_of(in(r), 4);
            emit(Mop::Sub, in(r), number(k.number));
        }
        const std::size_t places = k.places.empty() ? k.targets.size() : k.places.size();
        emit(Mop::Cmp, in(r), number(static_cast<std::int32_t>(places) - 1));
        jump_if(Condition::Above, k.label);
        Operand m;
        m.kind = Operand::Kind::Memory;
        if (!k.places.empty()) {
            m.symbol = bytes_of_table(n);
            m.base = r;
            r = u_.make();
            emit(Mop::MovZero, in(r), m, 1);
            m.base = kNoReg;
        }
        m.symbol = addresses_of_table(n);
        m.index = r;
        m.scale = 4;
        Ins& i = emit(Mop::JumpTable, m);
        i.label = n;
        i.targets = k.targets;
        i.places = k.places;
    }

    // --- statements ---
    void statement(const Step& s, bool is_last) {
        if (s.value != nullptr) put_in_order(f_, s.value);
        switch (s.kind) {
        case Step::Kind::Evaluate: effect(s.value); break;
        case Step::Kind::Label: label(s.label); break;
        case Step::Kind::Jump: jump(s.label); break;
        case Step::Kind::Branch: branch(s.value, s.label, s.when); break;
        case Step::Kind::Return:
            if (s.value != nullptr && f_.result != Type::Void) emit(Mop::Mov, in(EAX), value(s.value, true), size_of(f_.result));
            else effect(s.value);
            if (!is_last) jump(exit_);
            break;
        case Step::Kind::Switch: {
            const Reg r = copy_of(value(s.value), 4);
            if (s.cases.empty()) {
                jump(s.label >= 0 ? s.label : exit_);
                break;
            }
            for (const Search& k : plan_switch(s.cases, s.label >= 0 ? s.label : exit_, is_signed(s.value->type), u_.favour_size, u_.labels)) {
                switch (k.kind) {
                case Search::Kind::Compare: emit(Mop::Cmp, in(r), number(k.number)); break;
                case Search::Kind::JumpIf: jump_if(k.condition, k.label); break;
                case Search::Kind::Jump: jump(k.label); break;
                case Search::Kind::Label: label(k.label); break;
                case Search::Kind::Table: through_table(r, k); break;
                }
            }
            break;
        }
        }
    }

    Function& f_;
    Unit u_;
    std::vector<bool> in_register_;
    std::set<int> changed_;            // the locals that are written by their names
    std::vector<Reg> registers_;       // of each local; kNoReg: it is in memory
    int exit_ = 0;
    int pushed_ = 0;
    int tables_ = 0;
};

}  // namespace

Unit lower(Function& f) { return Lowering(f).run(); }

}  // namespace cb::build::codegen32
