#include "build/codegen16/factors.hpp"

#include <bit>
#include <cstdint>
#include <limits>
#include <optional>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {
namespace {

// `of` times `by`.
struct Product {
    Node* of = nullptr;
    std::int32_t by = 1;
};

const Node* without_casts(const Node* e) {
    while (e->op == Op::Cast && size_of(e->type) == size_of(e->a->type) && e->type != Type::Far && e->a->type != Type::Far) e = e->a;
    return e;
}
bool is_constant(const Node* e) { return e->op == Op::Constant && e->type != Type::Far; }
bool is_number(Type type) { return size_of(type) >= 2 && type != Type::Far; }
std::int32_t as_signed(std::int32_t v, Type type) { return as_type(v, size_of(type) == 2 ? Type::I16 : Type::I32); }
std::int32_t times(std::int32_t a, std::int32_t b) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b)); }
bool is_power_of_two(std::int32_t v) { return v > 0 && std::has_single_bit(static_cast<std::uint32_t>(v)); }

// Whether it can be read again, or once instead of twice, and gives the same.
bool stays_the_same(const Node& e) {
    if (e.is_volatile || e.op == Op::Call || e.op == Op::Assign || e.op == Op::Update) return false;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && !stays_the_same(*k)) return false;
    return true;
}
bool same_value(const Node& a, const Node& b) { return same_tree(a, b) && stays_the_same(a); }

std::optional<Product> product_in(const Node* e) {
    e = without_casts(e);
    if (e->op == Op::Add && same_value(*e->a, *e->b)) return Product{e->a, 2};
    if ((e->op != Op::Mul && e->op != Op::Shl) || !is_constant(e->b) || e->in_place) return std::nullopt;
    const std::int32_t v = as_signed(e->b->value, e->type);
    if (e->op == Op::Mul) return v >= 2 ? std::optional(Product{e->a, v}) : std::nullopt;
    return v > 0 && v < size_of(e->type) * 8 - 1 ? std::optional(Product{e->a, std::int32_t{1} << v}) : std::nullopt;
}

class Together {
public:
    Together(Function& f, const Node& e, const MakeNode& make) : f_(f), e_(e), type_(e.type), make_(make) {}

    Node* run() {
        if (!is_number(type_)) return nullptr;
        switch (e_.op) {
        case Op::Add: case Op::Sub: return sum();
        case Op::Mul: case Op::Shl: return product();
        case Op::Div: return quotient();
        default: return nullptr;
        }
    }

private:
    Node* number(std::int32_t v) { return f_.constant(type_, as_type(v, type_)); }
    Node* multiplied(Node* of, std::int32_t by) { return by == 1 ? of : make_(Op::Mul, type_, of, number(by)); }

    Node* sum() {
        const auto a = product_in(e_.a), b = product_in(e_.b);
        if (is_constant(e_.b)) {
            const std::int32_t k = as_signed(e_.b->value, type_);
            if (k == 0 || k == std::numeric_limits<std::int32_t>::min()) return nullptr;
            const std::int32_t added = e_.op == Op::Sub ? -k : k;
            if (a) return k % a->by == 0 ? multiplied(make_(Op::Add, type_, a->of, number(added / a->by)), a->by) : nullptr;
            const Node* in = without_casts(e_.a);   // x * 6 + y + 6
            if (in->op != Op::Add || in->of_address) return nullptr;
            for (const bool first : {true, false}) {
                const auto part = product_in(first ? in->a : in->b);
                if (!part || k % part->by != 0) continue;
                Node* const whole = multiplied(make_(Op::Add, type_, part->of, number(added / part->by)), part->by);
                return first ? make_(Op::Add, type_, whole, in->b) : make_(Op::Add, type_, in->a, whole);
            }
            return nullptr;
        }
        if (is_constant(e_.a)) {
            const std::int32_t k = as_signed(e_.a->value, type_);
            return e_.op == Op::Sub && b && k != 0 && k % b->by == 0 ? multiplied(make_(Op::Sub, type_, number(k / b->by), b->of), b->by) : nullptr;
        }
        const std::int32_t sign = e_.op == Op::Sub ? -1 : 1;
        if (a && b && same_value(*without_casts(a->of), *without_casts(b->of))) return multiplied(a->of, a->by + sign * b->by);
        if (a && same_value(*without_casts(a->of), *without_casts(e_.b))) return multiplied(a->of, a->by + sign);
        if (b && same_value(*without_casts(b->of), *without_casts(e_.a))) return multiplied(b->of, 1 + sign * b->by);
        if (a && b && a->by % b->by == 0) return multiplied(make_(e_.op, type_, multiplied(a->of, a->by / b->by), b->of), b->by);
        if (a && b && b->by % a->by == 0) return multiplied(make_(e_.op, type_, a->of, multiplied(b->of, b->by / a->by)), a->by);
        if (e_.op == Op::Sub)
            if (Node* const less = turned_over(f_, *e_.b, make_)) return make_(Op::Add, type_, e_.a, less);
        return nullptr;
    }

    Node* product() {
        if (e_.in_place) return nullptr;
        if (is_constant(e_.b)) {
            const auto whole = product_in(&e_), a = product_in(e_.a);
            return whole && a && without_casts(e_.a)->op != Op::Add ? multiplied(a->of, times(whole->by, a->by)) : nullptr;
        }
        if (e_.op == Op::Shl || size_of(type_) != 2) return nullptr;
        // the number last: y * (x * 3)
        if (const auto a = product_in(e_.a)) return multiplied(make_(Op::Mul, type_, a->of, e_.b), a->by);
        if (const auto b = product_in(e_.b)) return multiplied(make_(Op::Mul, type_, e_.a, b->of), b->by);
        return nullptr;
    }

    // x * 6 / 3. (Not x * 8 / 4: Microsoft C has a shift there by then, whose upper bits are lost. Not where the product may have lost its upper bits, x * 2 being another value then: without a sign, or in the C of a rebuilt module,
    // whose machine code did just that. An int's product has all of its bits in C.)
    Node* quotient() {
        if (f_.shortest || type_ != Type::I16 || !is_constant(e_.b) || e_.b->value < 2 || e_.a->op != Op::Mul || e_.a->type != type_) return nullptr;
        const auto a = product_in(e_.a);
        return a && !is_power_of_two(a->by) && a->by % e_.b->value == 0 ? multiplied(a->of, a->by / e_.b->value) : nullptr;
    }

    Function& f_;
    const Node& e_;
    const Type type_;
    const MakeNode& make_;
};

}  // namespace

Node* put_together(Function& f, const Node& e, const MakeNode& make) { return Together(f, e, make).run(); }

Node* turned_over(Function& f, const Node& e, const MakeNode& make) {
    const Node* const x = without_casts(&e);
    if (size_of(x->type) != 2 || (x->op != Op::Mul && (x->op != Op::Div || x->type != Type::I16)) || x->in_place || !is_constant(x->b)) return nullptr;
    const std::int32_t by = as_signed(x->b->value, x->type);
    if (by <= (x->op == Op::Mul ? 15 : 2) || is_power_of_two(by)) return nullptr;
    return make(x->op, x->type, x->a, f.constant(x->type, as_type(-by, x->type)));
}

Node* taken_out(Function& f, Node* e, const MakeNode& make) {
    const Node* const x = without_casts(e);
    if (size_of(e->type) != 2) return e;
    const auto sum = [&](Node* a, Node* b) {
        Node* const n = f.make(Op::Add, Type::U16);
        n->a = a;
        n->b = b;
        n->of_address = true;
        return n;
    };
    if (x->op == Op::Add && !x->of_address) {
        Node *const a = taken_out(f, x->a, make), *const b = taken_out(f, x->b, make);
        return a == x->a && b == x->b ? e : sum(a, b);
    }
    if (x->op == Op::Add) return e;
    const auto product = product_in(x);
    if (!product) return e;
    const Node* const in = without_casts(product->of);
    if (in->op != Op::Add || !is_constant(in->b)) return e;
    // (of the type it has elsewhere, so that the same one is known again)
    Node* const rest = taken_out(f, make(Op::Cast, Type::U16, make(Op::Mul, x->type, in->a, f.constant(x->type, as_type(product->by, x->type))), nullptr), make);
    return sum(rest, f.constant(Type::U16, as_type(times(in->b->value, product->by), Type::U16)));
}

}  // namespace cb::build::codegen16
