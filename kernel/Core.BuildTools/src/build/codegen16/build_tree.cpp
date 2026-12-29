#include "build/codegen16/build_tree.hpp"

#include <utility>

namespace cb::build::codegen16 {

bool gives_the_same_again(const Node& e) {
    if (e.op == Op::Call || e.op == Op::Assign || e.op == Op::Update || e.is_volatile) return false;
    if (e.op == Op::Load) return e.a->op == Op::LocalAddress;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && !gives_the_same_again(*k)) return false;
    return true;
}

Node* TreeBuilder::make(Op op, Type type, Node* a, Node* b) {
    Node* n = f_.make(op, type);
    n->a = a;
    n->b = b;
    return n;
}

Node* TreeBuilder::clone(const Node* e) {
    if (!e) return nullptr;
    Node* n = f_.make(e->op, e->type);
    *n = *e;
    n->a = clone(e->a);
    n->b = clone(e->b);
    n->c = clone(e->c);
    for (Node*& a : n->arguments) a = clone(a);
    return n;
}

Node* TreeBuilder::load(Node* address, Type type, bool is_volatile) {
    Node* n = make(Op::Load, type, address);
    n->is_volatile = is_volatile;
    return n;
}
Node* TreeBuilder::store(Node* address, Type type, Node* value, bool is_volatile) {
    Node* n = make(Op::Assign, type, address, value);
    n->is_volatile = is_volatile;
    return n;
}
Node* TreeBuilder::as(Node* value, Type type) { return value->type == type ? value : make(Op::Cast, type, value); }

Node* TreeBuilder::variable(Type type) {
    if (is_float(type)) return record_variable(size_of(type));
    Local l;
    l.size = size_of(type);
    l.type = l.size == 4 && type != Type::Far ? Type::Void : type;
    f_.locals.push_back(l);
    Node* a = f_.make(Op::LocalAddress, Type::U16);
    a->local = static_cast<int>(f_.locals.size()) - 1;
    return a;
}
Node* TreeBuilder::record_variable(int size) {
    Local l;
    l.size = size;
    l.type = Type::Void;
    l.is_record = true;
    f_.locals.push_back(l);
    Node* a = f_.make(Op::LocalAddress, Type::U16);
    a->local = static_cast<int>(f_.locals.size()) - 1;
    return a;
}

Node* TreeBuilder::after(Node* first, Node* value) { return first ? make(Op::Comma, value->type, first, value) : value; }

Node* TreeBuilder::kept(Node* value, Node*& first) {
    Node* place = variable(value->type);
    first = after(first, store(place, value->type, value));
    return load(clone(place), value->type);
}
Node* TreeBuilder::steady(Node* value, Node*& first) { return gives_the_same_again(*value) ? value : kept(value, first); }

Node* TreeBuilder::without_comma(Node* address, Node*& first) {
    while (address->op == Op::Comma) {
        first = after(first, address->a);
        address = address->b;
    }
    return address;
}

namespace {

constexpr std::int32_t mask_of(const BitField& f) {
    const std::uint32_t ones = f.width >= 32 ? 0xFFFFFFFFu : (1u << f.width) - 1;
    return static_cast<std::int32_t>(ones << f.start);
}
std::int32_t in_type(std::int32_t v, Type t) {
    switch (t) {
    case Type::I8: return static_cast<std::int8_t>(v);
    case Type::U8: return static_cast<std::uint8_t>(v);
    case Type::I16: return static_cast<std::int16_t>(v);
    case Type::U16: return static_cast<std::uint16_t>(v);
    default: return v;
    }
}

}  // namespace

Node* TreeBuilder::field(Node* address, const BitField& at, bool is_volatile) {
    const bool is_long = size_of(at.unit) == 4;
    const int bits = is_long ? 32 : 16;
    const Type wide = is_long ? (at.with_sign ? Type::I32 : Type::U32) : at.with_sign ? Type::I16 : Type::U16;
    const Type plain = size_of(at.unit) == 1 ? Type::U8 : is_long ? Type::U32 : Type::U16;
    Node* v = as(load(address, plain, is_volatile), wide);
    const auto shifted = [&](Op op, int by) {
        if (by != 0) v = make(op, wide, v, f_.constant(Type::U16, by));
    };
    if (at.with_sign) {
        shifted(Op::Shl, bits - at.start - at.width);
        shifted(Op::Shr, bits - at.width);
        return v;
    }
    shifted(Op::Shr, at.start);
    if (at.start + at.width < size_of(at.unit) * 8) v = make(Op::And, wide, v, f_.constant(wide, in_type(mask_of({at.unit, 0, at.width, false}), wide)));
    return v;
}

Node* TreeBuilder::put_field(Node* address, const BitField& at, Node* value, bool is_volatile) {
    const Type unit = size_of(at.unit) == 1 ? Type::U8 : size_of(at.unit) == 2 ? Type::U16 : Type::U32;
    const std::int32_t mask = in_type(mask_of(at), unit), others = in_type(~mask, unit);
    Node* first = nullptr;
    address = steady(without_comma(address, first), first);
    const auto change = [&](Op op, Node* by) {
        Node* n = make(Op::Update, unit, clone(address), by);
        n->binary = op;
        n->is_volatile = is_volatile;
        first = after(first, n);
    };
    while (value->op == Op::Cast && size_of(value->type) <= size_of(value->a->type) && value->type != Type::Far && size_of(value->type) * 8 >= at.width) value = value->a;
    if (value->op == Op::Constant) {
        const auto bits = static_cast<std::int32_t>((static_cast<std::uint32_t>(value->value) << at.start) & static_cast<std::uint32_t>(mask));
        if (bits != mask) change(Op::And, f_.constant(unit, others));
        if (bits != 0) change(Op::Or, f_.constant(unit, in_type(bits, unit)));
    } else {
        // (what differs from the number there, in the field's bits only, turns those bits over)
        Node* v = as(value, unit);
        if (at.start != 0) v = make(Op::Shl, unit, v, f_.constant(Type::U16, at.start));
        v = make(Op::Xor, unit, v, load(clone(address), unit, is_volatile));
        change(Op::Xor, make(Op::And, unit, v, f_.constant(unit, mask)));
    }
    return after(first, field(clone(address), at, is_volatile));
}

Node* TreeBuilder::segment_of(Node* pointer) {
    if (pointer->op == Op::MakeFar) return pointer->a;
    return as(make(Op::Shr, Type::U32, as(pointer, Type::U32), f_.constant(Type::U16, 16)), Type::U16);
}
Node* TreeBuilder::offset_of(Node* pointer) { return pointer->op == Op::MakeFar ? as(pointer->b, Type::U16) : as(pointer, Type::U16); }

Node* TreeBuilder::moved_huge(Node* pointer, Node* by, SymbolId shift) {
    Node* first = nullptr;
    pointer = steady(without_comma(pointer, first), first);
    Node* sum = variable(Type::I32);
    first = after(first, store(sum, Type::I32, make(Op::Add, Type::I32, as(offset_of(clone(pointer)), Type::I32), as(by, Type::I32))));
    Node* high = clone(sum);
    high->value += 2;
    Node* times = f_.make(Op::GlobalAddress, Type::U16);
    times->symbol = shift;
    Node* steps = make(Op::Shl, Type::U16, load(high, Type::U16), times);
    Node* moved = make(Op::MakeFar, Type::Far, make(Op::Add, Type::U16, segment_of(clone(pointer)), steps), load(clone(sum), Type::U16));
    return after(first, moved);
}

std::optional<std::int32_t> TreeBuilder::small_step(const Node& by) const {
    if (f_.quick) return std::nullopt;
    const auto number = [](const auto& self, const Node& e) -> std::optional<std::int64_t> {
        if (e.op == Op::Constant && e.type != Type::Far) return e.value;
        if (e.op == Op::Cast && e.type == Type::I32 && is_signed(e.a->type)) return self(self, *e.a);
        if (e.op == Op::Negate) {
            const auto n = self(self, *e.a);
            return n ? std::optional(-*n) : std::nullopt;
        }
        if (e.op != Op::Mul) return std::nullopt;
        const auto n = self(self, *e.a), times = self(self, *e.b);
        return n && times ? std::optional(*n * *times) : std::nullopt;
    };
    const auto n = number(number, by);
    return n && *n >= -0x8000 && *n <= 0x7FFF ? std::optional(static_cast<std::int32_t>(*n)) : std::nullopt;
}

Node* TreeBuilder::stepped_huge(Node* pointer, std::int32_t by, SymbolId increment) {
    if (by == 0) return pointer;
    Node* const more = f_.make(Op::GlobalAddress, Type::U16);
    more->symbol = increment;
    Node* const n = make(Op::HugeStep, Type::Far, as(pointer, Type::Far), more);
    n->value = by;
    return n;
}

Node* TreeBuilder::step_huge_at(Node* address, Type type, std::int32_t by, SymbolId increment, bool old_value) {
    Node* first = nullptr;
    address = steady(without_comma(address, first), first);
    Node* const old = old_value ? kept(load(clone(address), type), first) : nullptr;
    Node* const moved = stepped_huge(load(clone(address), type), by, increment);
    moved->old_value = old_value && moved->op == Op::HugeStep;
    Node* const put = store(address, type, moved);
    return old == nullptr ? after(first, put) : after(after(first, put), clone(old));
}

}  // namespace cb::build::codegen16
