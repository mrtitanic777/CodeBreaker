#include "build/codegen16/rebuilt_longs.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace cb::build::codegen16 {

namespace {

// What it is but for conversions between words, which change no bit.
const Node& bare(const Node& e) { return e.op == Op::Cast && size_of(e.type) == 2 && size_of(e.a->type) == 2 ? bare(*e.a) : e; }
bool is_word(const Node& e) { return size_of(e.type) == 2; }

// The two are worked out alike and give the same bits, however often that is done.
bool same_value(const Node& x, const Node& y) {
    const Node &a = bare(x), &b = bare(y);
    if (a.op != b.op || size_of(a.type) != size_of(b.type) || a.value != b.value || a.local != b.local || a.symbol != b.symbol || a.is_volatile || b.is_volatile) return false;
    switch (a.op) {
    case Op::Constant: case Op::LocalAddress: case Op::GlobalAddress: case Op::SegmentOf: case Op::SegmentRegister: return true;
    case Op::Load: case Op::Negate: case Op::Complement: return same_value(*a.a, *b.a);
    case Op::Cast: return a.type == b.type && a.a->type == b.a->type && same_value(*a.a, *b.a);
    case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: case Op::Shl: case Op::MakeFar: return same_value(*a.a, *b.a) && same_value(*a.b, *b.b);
    case Op::Shr: return a.type == b.type && same_value(*a.a, *b.a) && same_value(*a.b, *b.b);
    default: return false;
    }
}

// n in `n >> 15` with its sign: the high half of n as a long.
const Node* sign_of(const Node& e) {
    const Node& s = bare(e);
    return s.op == Op::Shr && s.type == Type::I16 && s.b->op == Op::Constant && s.b->value == 15 ? s.a : nullptr;
}

// The value is 1 when x + `by` is more than a word holds, else 0.
bool is_carry(const Node& e, const Node& x, std::uint32_t by) {
    const Node* t = &e;
    while (t->op == Op::Cast) t = t->a;
    if (t->op != Op::Compare || !is_word(*t->a) || by == 0) return false;
    const bool turned = t->a->op == Op::Constant;
    const Node &value = turned ? *t->b : *t->a, &number = turned ? *t->a : *t->b;
    if (number.op != Op::Constant || !same_value(value, x)) return false;
    const std::uint32_t n = static_cast<std::uint32_t>(number.value) & 0xFFFF, least = 0x10000 - by;
    const Relation r = turned ? swapped(t->relation) : t->relation;
    if (r == Relation::Equal) return n == 0xFFFF && least == n;
    return !is_signed(t->a->type) && ((r == Relation::Greater && n + 1 == least) || (r == Relation::GreaterEqual && n == least));
}

// `x < y` without sign, whichever way round it is written.
bool is_borrow(const Node& e, const Node& x, const Node& y) {
    const Node* t = &e;
    while (t->op == Op::Cast && is_word(*t->a)) t = t->a;
    if (t->op != Op::Compare || !is_word(*t->a) || !is_word(*t->b) || is_signed(t->a->type)) return false;
    return (t->relation == Relation::Less && same_value(*t->a, x) && same_value(*t->b, y)) || (t->relation == Relation::Greater && same_value(*t->a, y) && same_value(*t->b, x));
}

class Finder {
public:
    explicit Finder(Function& f) : f_(f) {}

    void look(Node& e) {
        for (Node* k : {e.a, e.b, e.c})
            if (k) look(*k);
        for (Node* k : e.arguments) look(*k);
        difference(e);
        if (e.op != Op::Call || e.library != Library::None) return;
        for (std::size_t i = 0; i + 1 < e.arguments.size(); ++i) {
            if (!e.registers.empty() && (e.registers[i] >= 0 || e.registers[i + 1] >= 0)) continue;
            // (the last one pushed is the lowest on the stack)
            Node* const whole = long_of(*e.arguments[e.pascal ? i + 1 : i], *e.arguments[e.pascal ? i : i + 1]);
            if (!whole) continue;
            e.arguments[i] = whole;
            const auto next = static_cast<std::ptrdiff_t>(i) + 1;
            e.arguments.erase(e.arguments.begin() + next);
            if (!e.registers.empty()) e.registers.erase(e.registers.begin() + next);
        }
    }

private:
    Node* cast(Type type, Node& e) {
        Node* c = f_.make(Op::Cast, type);
        c->a = &e;
        return c;
    }
    Node* widened(Node& e) { return cast(Type::I32, *cast(Type::I16, e)); }

    // The long made of two words, as the simplifier has it.
    Node* joined(Node& high, Node& low, Type type) {
        if (const Node* n = sign_of(high); n && same_value(*n, low)) return widened(low);
        Node* const whole = f_.make(Op::MakeFar, type);
        whole->a = cast(Type::U16, high);
        whole->b = cast(Type::U16, low);
        return whole;
    }

    // MAKELONG(a - b, A - B - (a < b)): the long A:a less the long B:b.
    void difference(Node& e) {
        if (e.op != Op::MakeFar || e.type == Type::Far) return;
        const auto word = [](Node* n) {
            while (n->op == Op::Cast && is_word(*n) && is_word(*n->a)) n = n->a;
            return n;
        };
        Node *const low = word(e.b), *const high = word(e.a);
        if (low->op != Op::Sub || high->op != Op::Sub || !is_borrow(*high->b, *low->a, *low->b)) return;
        Node* const rest = word(high->a);
        if (rest->op != Op::Sub) return;
        const Type type = e.type;
        Node *const whole = joined(*rest->a, *low->a, type), *const less = joined(*rest->b, *low->b, type);
        e = *f_.make(Op::Sub, type);
        e.a = whole;
        e.b = less;
    }

    // The long whose halves they are; null when they are not seen to be one's.
    Node* long_of(Node& low, Node& high) {
        if (!is_word(low) || !is_word(high)) return nullptr;
        if (const Node* n = sign_of(high)) return same_value(*n, low) ? widened(low) : nullptr;
        // n + by, and the sign of n with the carry
        const Node &sum = bare(low), &upper = bare(high);
        if (sum.op != Op::Add || sum.b->op != Op::Constant || upper.op != Op::Add) return nullptr;
        const std::uint32_t by = static_cast<std::uint32_t>(sum.b->value) & 0xFFFF;
        for (const auto& [sign, carry] : {std::pair{upper.a, upper.b}, std::pair{upper.b, upper.a}}) {
            const Node* const n = sign_of(*sign);
            if (!n || !same_value(*n, *sum.a) || !is_carry(*carry, *sum.a, by)) continue;
            Node* const whole = f_.make(Op::Add, Type::I32);
            whole->a = widened(*sum.a);
            whole->b = f_.constant(Type::I32, static_cast<std::int32_t>(by));
            return whole;
        }
        return nullptr;
    }

    Function& f_;
};

}  // namespace

void find_rebuilt_longs(Function& f) {
    Finder finder(f);
    for (Step& s : f.body)
        if (s.value) finder.look(*s.value);
}

}  // namespace cb::build::codegen16
