#include "build/front/warnings.hpp"

#include <format>
#include <algorithm>
#include <functional>
#include <ranges>
#include <string>

#include "build/front/cplusplus/tree_walk.hpp"

namespace cb::build::front {
namespace {

constexpr int kLoss = 2, kSmallLoss = 3, kFromInt = 4; // the levels of a conversion: what is lost is worse or less so

// char 1, short 2, int 3, long 4: a long is longer than an int to 1.52c, and to the others as long.
int rank(const Type* type) {
    switch (type->kind) {
    case TypeKind::Char:
    case TypeKind::SignedChar:
    case TypeKind::UnsignedChar: return 1;
    case TypeKind::Short:
    case TypeKind::UnsignedShort: return 2;
    case TypeKind::Long:
    case TypeKind::UnsignedLong: return 4;
    default: return 3;
    }
}

const Expression* behind_own_casts(const Expression* e) {
    while (const auto* const c = as<CastExpression>(e)) {
        if (c->is_written) break;
        e = c->operand;
    }
    return e;
}

// The type as Microsoft names it: of an operation, that of its right operand, with the const it was written with or, a
// number, always has.
// (measured: a number with a sign that stands at the right is const and shown before it was made a long, one without a sign or a floating one is not)
QualifiedType named_operand(const TypeTable& types, const Expression* e);

QualifiedType named_type(const TypeTable& types, const Expression* e) {
    QualifiedType type = e->type;
    const auto as_const = [](QualifiedType t) {
        t.qualifiers.is_const = true;
        return t;
    };
    if (as<IntegerExpression>(e) != nullptr || as<FloatingExpression>(e) != nullptr) return as_const(type);
    if (const auto* const c = as<CastExpression>(e)) {
        if (c->is_written) return type;
        const QualifiedType inner = named_type(types, c->operand);
        return c->cast == CastKind::LvalueToValue || inner.type == type.type ||
                       (inner->is_integer() && type->is_integer() && rank(inner.type) >= 3 && rank(type.type) >= 3 &&
                        types.is_unsigned(inner.type) == types.is_unsigned(type.type))
                   ? inner
                   : QualifiedType(type.type);
    }
    if (const auto* const u = as<UnaryExpression>(e)) {
        const bool keeps = u->op == UnaryOperator::Minus || u->op == UnaryOperator::Plus || u->op == UnaryOperator::Complement;
        return keeps ? named_type(types, u->operand) : type;
    }
    if (const auto* const c = as<ConditionalExpression>(e)) return named_type(types, c->otherwise);
    if (const auto* const b = as<BinaryExpression>(e)) {
        using enum BinaryOperator;
        switch (b->op) {
        case Multiply:
        case Divide:
        case Remainder:
        case Add:
        case Subtract:
        case And:
        case Xor:
        case Or: return named_operand(types, b->right);
        case Comma: return named_type(types, b->right);
        default: return QualifiedType(type.type);
        }
    }
    return type;
}

QualifiedType named_operand(const TypeTable& types, const Expression* e) {
    if (as<FloatingExpression>(e) != nullptr || (as<IntegerExpression>(e) != nullptr && types.is_unsigned(e->type.type))) return e->type;
    if (as<IntegerExpression>(e) == nullptr) return named_type(types, e);
    QualifiedType type = types.basic(TypeKind::Int);
    type.qualifiers.is_const = true;
    return type;
}

// The type of a value before the language made it larger.
const Type* own_type(const Expression* e) { return behind_own_casts(e)->type.type; }

// Whether 1.52c works it out as a short number, for which it needs no conversion: an int is as long.
bool is_short_to_16_bits(const Expression* e) {
    if (as<IntegerExpression>(e) != nullptr) return true;
    if (rank(e->type.type) == 2) return true;
    if (const auto* const c = as<CastExpression>(e)) return !c->is_written && is_short_to_16_bits(c->operand);
    if (const auto* const u = as<UnaryExpression>(e))
        return (u->op == UnaryOperator::Minus || u->op == UnaryOperator::Complement) && is_short_to_16_bits(u->operand);
    if (const auto* const b = as<BinaryExpression>(e)) {
        using enum BinaryOperator;
        const bool works = b->op <= ShiftRight || b->op == And || b->op == Xor || b->op == Or;
        return works && is_short_to_16_bits(b->left) && is_short_to_16_bits(b->right) &&
               !(as<IntegerExpression>(b->left) != nullptr && as<IntegerExpression>(b->right) != nullptr);
    }
    return false;
}

} // namespace

void Warnings::of_conversion(const Expression* from, QualifiedType to, std::string_view place) const {
    const Type *const a = to.type, *const b = from->type.type;
    if (a == b || !a->is_arithmetic() || !b->is_arithmetic()) return;
    if (a->kind == TypeKind::Bool || b->kind == TypeKind::Bool || a->kind == TypeKind::Enum) return;
    if (b->kind == TypeKind::Enum && unit_.target.is_cpp()) return;
    if (from->kind == ExpressionKind::Cast && static_cast<const CastExpression*>(from)->is_written &&
        rank(a) >= rank(b) && a->is_integer() && b->is_integer())
        return;
    if (const auto* const c = as<ConditionalExpression>(from)) {
        // (what is chosen from is as long as the longer of the two, not as an int)
        const Type *const x = own_type(c->then), *const y = own_type(c->otherwise);
        if (a->is_integer() && x->is_integer() && y->is_integer() && rank(x) < 3 && rank(y) < 3 && std::max(rank(x), rank(y)) <= rank(a)) return;
    }
    Diagnostics& say = unit_.diagnostics;
    const auto name = [&](QualifiedType t) { return text_of(t) + (unit_.target.is_cpp() ? "" : " "); };
    const auto types = [&] {
        return std::format("conversion from '{}' to '{}'", name(named_type(unit_.types, from)), name(QualifiedType(a)));
    };
    const auto may_lose = [&](int level) {
        say.warning(from->at, 4244, level, std::format("'{}' : {}, possible loss of data", place, types()));
    };
    if (a->is_floating() || b->is_floating()) {
        const bool is_with_operator = place.size() > 1 && place.ends_with('=');
        if (is_16() && unit_.target.is_cpp() && as<FloatingExpression>(from) != nullptr && !is_with_operator) return;
        if (a->is_integer()) {
            if (is_16()) return say.warning(from->at, 4051, kLoss, "type conversion; possible loss of data");
            return may_lose(kLoss);
        }
        if (b->is_integer()) {
            if (a->kind != TypeKind::Float || rank(b) < (is_16() ? 4 : 3)) return;
            if (!is_16()) return may_lose(kLoss);
            if (as<IntegerExpression>(from) == nullptr)
                say.warning(from->at, 4051, kLoss, "type conversion; possible loss of data");
            return;
        }
        const bool is_smaller = a->kind == TypeKind::Float || (a->kind == TypeKind::Double && b->kind == TypeKind::LongDouble);
        if (!is_smaller) return;
        if (is_16())
            return say.warning(from->at, 4136, kSmallLoss, "conversion between different floating-point types");
        return may_lose(a->kind == TypeKind::Float ? kSmallLoss : kFromInt);
    }
    const auto size = [&](const Type* t) { return unit_.types.size_of(t); };
    if (const auto* const n = as<IntegerExpression>(from)) {
        const auto value = static_cast<std::int64_t>(n->value);
        const bool is_unsigned = unit_.types.is_unsigned(a);
        const std::uint32_t bits = 8 * size(a);
        const std::int64_t half = std::int64_t{1} << (bits - 1);
        if (size(a) >= size(b)) {
            if (!is_16() && is_unsigned && !unit_.types.is_unsigned(b) && value < 0)
                say.warning(from->at, 4245, kSmallLoss, std::format("'{}' : {}, signed/unsigned mismatch", place, types()));
            return;
        }
        if (is_unsigned ? value >= 0 && value < 2 * half : value >= -half && value < half) return;
        if (is_unsigned && value < 0 && value >= -half) {
            if (!is_16())
                say.warning(from->at, 4245, kSmallLoss, std::format("'{}' : {}, signed/unsigned mismatch", place, types()));
            return;
        }
        if (!is_16())
            say.warning(from->at, 4305, kLoss,
                        std::format("'{}' : truncation from '{}' to '{}'", place, name(named_type(unit_.types, from)), name(QualifiedType(a))));
        if (is_16() || (unit_.target.is_cpp() && !(place.size() > 1 && place.ends_with('='))))
            say.warning(from->at, 4309, kLoss, std::format("'{}' : truncation of constant value", place));
        return;
    }
    const int level = rank(b) == 3 ? kFromInt : kSmallLoss;
    if (!is_16()) {
        if (size(a) < size(b)) may_lose(level);
    } else if (rank(a) < rank(b) && !(rank(a) == 2 && is_short_to_16_bits(from))) {
        say.warning(from->at, 4135, level, "conversion between different integral types");
    }
}

// The warnings about statements come from Microsoft's generators: of a function that is left out nobody hears.
void Warnings::hold(const FunctionDeclaration* in, Position at, int number, std::string text) const {
    if (auto made = unit_.diagnostics.warning_made(at, number, 4, std::move(text)))
        unit_.held_warnings.push_back({in, std::move(*made)});
}

void Warnings::of_condition(const Expression* test, Condition where, const FunctionDeclaration* in) const {
    if (test == nullptr || test->type->is_error()) return;
    const auto as_logical = [](const Expression* e) {
        const auto* const b = as<BinaryExpression>(e);
        return b != nullptr && (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr) ? b : nullptr;
    };
    const std::function<bool(const Expression*)> is_constant = [&](const Expression* e) {
        const auto* const b = as_logical(e);
        return as<IntegerExpression>(e) != nullptr || (b != nullptr && (is_constant(b->left) || is_constant(b->right)));
    };
    // (1.52c takes `while (1)` and `for (;1;)` for what they are)
    if ((!is_16() || where != Condition::Loop) && is_constant(test))
        unit_.diagnostics.warning(test->at, 4127, 4, "conditional expression is constant");
    if (!is_16() && where == Condition::EndOfLoop) return;
    const std::function<void(const Expression*)> look = [&](const Expression* e) {
        e = behind_own_casts(e);
        if (const auto* const b = as_logical(e)) {
            look(b->left);
            look(b->right);
        } else if (const auto* const u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::Not && is_16()) {
            look(u->operand);
        } else if (const auto* const a = as<AssignExpression>(e); a != nullptr && !a->has_operator) {
            hold(in, a->at, 4706, "assignment within conditional expression");
        }
    };
    look(test);
}

// (only 2.0 says it)
void Warnings::of_statement(const Expression* e, Position at, const FunctionDeclaration* in) const {
    if (unit_.target.version != 900 || e == nullptr || e->type->is_error() || e->type->is_dependent()) return;
    bool does_something = false;
    const std::function<void(Expression*&)> look = [&](Expression*& part) {
        switch (part->kind) {
        case ExpressionKind::Integer:
        case ExpressionKind::Floating:
        case ExpressionKind::Text:
        case ExpressionKind::Reference:
        case ExpressionKind::Member:
        case ExpressionKind::Binary:
        case ExpressionKind::Conditional:
        case ExpressionKind::Cast:
        case ExpressionKind::This: break;
        case ExpressionKind::Unary:
            does_something |= static_cast<const UnaryExpression*>(part)->op >= UnaryOperator::PreIncrement;
            break;
        default: does_something = true;
        }
        if (!does_something) cplusplus::for_each_part(*part, look);
    };
    auto* whole = const_cast<Expression*>(e);
    look(whole);
    const Expression* const named = behind_own_casts(e);
    if (does_something || (unit_.target.is_cpp() && named->type->is_function())) return;
    hold(in, at, 4705, "statement has no effect");
}

void Warnings::of_nameless_record(Position at) const {
    unit_.diagnostics.warning(at, 4201, 4, "nonstandard extension used : nameless struct/union");
}

void Warnings::of_parameters(const FunctionDeclaration& f, Position end) const {
    for (const ParameterDeclaration* const p : f.parameters | std::views::reverse)
        if (p->name != nullptr && !p->is_used && !p->is_implicit)
            unit_.diagnostics.warning(end, 4100, 4, "'" + *p->name + "' : unreferenced formal parameter");
}

void Warnings::of_unused_function(const FunctionDeclaration& f, Position end) const {
    std::string name = *f.name;
    constexpr std::string_view kOperator = "operator ";
    if (f.of != nullptr && (f.special == SpecialMember::Constructor || f.special == SpecialMember::Destructor)) {
        const std::string of = f.of->name != nullptr ? *f.of->name : "";
        name = of + (f.special == SpecialMember::Constructor ? "::" : "::~") + of;
    } else if (f.special == SpecialMember::Conversion) {
        const FunctionType whole = *f.function_type();
        std::string to = text_of(whole.result);
        if (const std::size_t star = to.find(" *"); star != std::string::npos && unit_.target.version == 900) to.erase(star, 1);
        const std::string_view with_parameters = unit_.target.version < 1000 ? "" : whole.result->is_pointer() ? "(void)" : " (void)";
        name = std::format("operator`{}{}'", to, with_parameters);
    } else if (f.op != Operator::None && name.starts_with(kOperator)) {
        name.erase(0, kOperator.size());
    }
    // (1.52c knows only the one)
    const bool is_inline = f.is_inline && !(is_16() && unit_.target.is_cpp());
    unit_.diagnostics.warning(end, is_inline ? 4514 : 4505, 4,
                              std::format("'{}' : unreferenced {} function has been removed", name, is_inline ? "inline" : "local"));
}

void Warnings::say_held() const {
    for (HeldWarning& w : unit_.held_warnings) {
        const FunctionDeclaration* const f = w.function;
        const bool may_be_left_out = f != nullptr && (f->is_inline || f->storage == Storage::Static) && !f->is_virtual;
        if (!may_be_left_out || f->is_used) unit_.diagnostics.add(std::move(w.said));
    }
    unit_.held_warnings.clear();
}

} // namespace cb::build::front
