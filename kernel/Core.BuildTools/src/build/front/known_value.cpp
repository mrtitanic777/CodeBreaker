#include "build/front/known_value.hpp"

namespace cb::build::front {
namespace {

using Of = KnownValue::Of;

class Knowing {
public:
    explicit Knowing(const Unit& unit) : types_(unit.types) {}

    std::optional<KnownValue> value(const Expression* e) const {
        switch (e->kind) {
        case ExpressionKind::Integer: return KnownValue{.of = Of::Number, .number = static_cast<std::int64_t>(static_cast<const IntegerExpression*>(e)->value)};
        case ExpressionKind::Floating: return KnownValue{.of = Of::Real, .real = static_cast<const FloatingExpression*>(e)->value};
        case ExpressionKind::Text: return address(e);
        case ExpressionKind::Cast: return cast(*static_cast<const CastExpression*>(e));
        case ExpressionKind::Unary: {
            const auto* u = static_cast<const UnaryExpression*>(e);
            if (u->op == UnaryOperator::AddressOf) return address(u->operand);
            auto v = value(u->operand);
            if (!v || v->is_address()) return std::nullopt;
            if (u->op == UnaryOperator::Plus) return v;
            if (u->op != UnaryOperator::Minus) return std::nullopt;
            if (v->of == Of::Real) v->real = -v->real;
            else v->number = as_type(e->type.type, 0 - static_cast<std::uint64_t>(v->number));
            return v;
        }
        case ExpressionKind::Binary: return binary(*static_cast<const BinaryExpression*>(e));
        case ExpressionKind::Conditional: {
            const auto* c = static_cast<const ConditionalExpression*>(e);
            const auto test = value(c->test);
            if (!test) return std::nullopt;
            const bool holds = test->is_address() || (test->of == Of::Real ? !test->real.is_zero() : test->number != 0);
            return value(holds ? c->then : c->otherwise);
        }
        case ExpressionKind::SegmentOffset: {
            const auto* s = static_cast<const SegmentOffsetExpression*>(e);
            const auto segment = value(s->segment), offset = value(s->offset);
            if (!segment || !offset || segment->of != Of::Number || offset->of != Of::Number) return std::nullopt;
            return KnownValue{.of = Of::Number, .number = (segment->number & 0xFFFF) << 16 | (offset->number & 0xFFFF)};
        }
        default: return std::nullopt;
        }
    }

private:
    // The number as the type holds it, extended to 64 bits.
    std::int64_t as_type(const Type* type, std::uint64_t v) const {
        const unsigned bits = 8 * types_.size_of(type);
        if (bits == 0 || bits >= 64) return static_cast<std::int64_t>(v);
        const std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
        v &= mask;
        const bool is_negative = type->is_integer() && !types_.is_unsigned(type) && (v >> (bits - 1) & 1) != 0;
        return static_cast<std::int64_t>(is_negative ? v | ~mask : v);
    }

    std::optional<KnownValue> address(const Expression* e) const {
        switch (e->kind) {
        case ExpressionKind::Reference: {
            const auto* d = static_cast<const ReferenceExpression*>(e)->declaration;
            if (!ValueDeclaration::is(d->kind)) return std::nullopt;
            if (const auto* v = as<VariableDeclaration>(d); v != nullptr && v->is_local && v->storage != Storage::Static) return std::nullopt;
            return KnownValue{.of = Of::Declaration, .declaration = static_cast<const ValueDeclaration*>(d)};
        }
        case ExpressionKind::Text: return KnownValue{.of = Of::Text, .text = static_cast<const TextExpression*>(e)};
        case ExpressionKind::Unary: {
            const auto* u = static_cast<const UnaryExpression*>(e);
            return u->op == UnaryOperator::Dereference ? value(u->operand) : std::nullopt;
        }
        case ExpressionKind::Member: {
            const auto* m = static_cast<const MemberExpression*>(e);
            const auto* f = as<FieldDeclaration>(m->member);
            if (f == nullptr || f->is_bit_field) return std::nullopt;
            auto v = m->through_pointer ? value(m->object) : address(m->object);
            if (v) v->number += f->offset;
            return v;
        }
        case ExpressionKind::Cast: {
            const auto* c = static_cast<const CastExpression*>(e);
            return c->cast == CastKind::Qualifiers ? address(c->operand) : std::nullopt;
        }
        default: return std::nullopt;
        }
    }

    // A pointer whose base is known when the program runs.
    static bool is_apart(const Type* type) {
        const auto* p = as<PointerType>(type);
        const Based* const based = p != nullptr ? p->to.qualifiers.based : nullptr;
        return based != nullptr && based->kind != Based::Kind::Segment;
    }

    std::optional<KnownValue> cast(const CastExpression& c) const {
        switch (c.cast) {
        case CastKind::ArrayToPointer: case CastKind::FunctionToPointer: return address(c.operand);
        case CastKind::LvalueToValue: case CastKind::ToVoid: return std::nullopt;
        case CastKind::PointerBased: {      // (what is in a segment with a name is there whatever its pointer is based on; a number has no segment)
            const auto v = is_apart(c.type.type) || is_apart(c.operand->type.type) ? std::nullopt : value(c.operand);
            return v && v->is_address() ? v : std::nullopt;
        }
        default: break;
        }
        auto v = value(c.operand);
        if (!v) return std::nullopt;
        const Type* const to = c.type.type;
        const std::uint32_t size = types_.size_of(to);
        if (v->is_address()) {
            if (to->kind == TypeKind::Segment) {
                v->segment_only = true;
                return v;
            }
            // (a part of an address the linker cannot give, but for the near half of a far one)
            const bool is_16 = types_.target().is_16();
            return to->is_floating() || size < (is_16 ? 2u : 4u) || (v->segment_only && size != 2) ? std::nullopt : v;
        }
        if (to->is_floating()) {
            if (v->of == Of::Number) v->real = real_of(static_cast<std::uint64_t>(v->number), types_.is_unsigned(c.operand->type.type));
            v->of = Of::Real;
            return v;
        }
        if (v->of == Of::Real) {
            const auto whole = v->real.to_whole();
            if (!whole) return std::nullopt;
            v->number = static_cast<std::int64_t>(*whole);
            v->of = Of::Number;
        }
        if (c.cast == CastKind::ToBoolean) v->number = v->number != 0;
        v->number = as_type(to, static_cast<std::uint64_t>(v->number));
        return v;
    }

    std::optional<KnownValue> binary(const BinaryExpression& b) const {
        auto left = value(b.left);
        const auto right = value(b.right);
        if (!left || !right) return std::nullopt;
        const bool adds = b.op == BinaryOperator::Add, subtracts = b.op == BinaryOperator::Subtract;
        if (const auto* p = as<PointerType>(b.type.type)) {
            if (right->of != Of::Number || left->of == Of::Real || (!adds && !subtracts)) return std::nullopt;
            const std::int64_t by = right->number * static_cast<std::int64_t>(types_.size_of(p->to));
            left->number += adds ? by : -by;
            return left;
        }
        // The segment of a far address: its upper half.
        if (left->is_address() && right->of == Of::Number && b.op == BinaryOperator::ShiftRight && right->number == 16 && types_.target().is_16()) {
            left->segment_only = true;
            return left;
        }
        if (left->is_address() && right->of == Of::Number && !left->segment_only && (adds || subtracts)) {
            left->number += adds ? right->number : -right->number;
            return left;
        }
        // Two places in one variable, or two numbers made pointers.
        const bool are_numbers = b.left->type->is_pointer() && left->of == Of::Number && right->of == Of::Number;
        if ((are_numbers || (left->is_address() && right->is_address() && left->declaration == right->declaration && left->text == right->text)) && subtracts) {
            const auto* p = as<PointerType>(b.left->type.type);
            const std::int64_t size = p != nullptr ? static_cast<std::int64_t>(types_.size_of(p->to)) : 1;
            return size == 0 ? std::nullopt : std::optional(KnownValue{.of = Of::Number, .number = (left->number - right->number) / size});
        }
        if (left->of != Of::Real || right->of != Of::Real) return std::nullopt;     // (numbers were folded when they were read)
        const Real::Digits digits = digits_of(types_.target());
        switch (b.op) {
        case BinaryOperator::Add: left->real = Real::sum(left->real, right->real, digits); return left;
        case BinaryOperator::Subtract: left->real = Real::sum(left->real, -right->real, digits); return left;
        case BinaryOperator::Multiply: left->real = Real::product(left->real, right->real, digits); return left;
        case BinaryOperator::Divide:
            if (right->real.is_zero()) return std::nullopt;
            left->real = Real::quotient(left->real, right->real, digits);
            return left;
        default: return std::nullopt;
        }
    }

    const TypeTable& types_;
};

}  // namespace

std::optional<KnownValue> known_value(const Unit& unit, const Expression* e) { return Knowing(unit).value(e); }

}  // namespace cb::build::front
