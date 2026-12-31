#include "build/front/warnings.hpp"

#include <format>
#include <algorithm>
#include <functional>
#include <ranges>
#include <string>

#include "build/front/cplusplus/tree_walk.hpp"
#include "build/front/mismatches.hpp"
#include "build/front/ways_out.hpp"

namespace cb::build::front {
namespace {

constexpr int kLoss = 2, kSmallLoss = 3, kFromInt = 4; // the levels of a conversion: what is lost is worse or less so

} // namespace

int number_rank(const Type* type) {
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

namespace {

const Expression* behind_own_casts(const Expression* e) {
    while (const auto* const c = as<CastExpression>(e)) {
        if (c->is_written) break;
        e = c->operand;
    }
    return e;
}

QualifiedType named_operand(const TypeTable& types, const Expression* e);

} // namespace

// The type as Microsoft names it: of an operation, that of its right operand, with the const it was written with or, a
// number, always has.
// (measured: a number with a sign that stands at the right is const and shown before it was made a long, one without a sign or a floating one is not)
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
        return c->cast == CastKind::LvalueToValue || are_same(inner.type, type.type) ||
                       (inner->is_integer() && type->is_integer() && types.size_of(inner.type) == types.size_of(type.type) &&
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

namespace {

QualifiedType named_operand(const TypeTable& types, const Expression* e) {
    if (as<FloatingExpression>(e) != nullptr || (as<IntegerExpression>(e) != nullptr && types.is_unsigned(e->type.type))) return e->type;
    if (as<IntegerExpression>(e) == nullptr) return named_type(types, e);
    QualifiedType type = types.basic(TypeKind::Int);
    type.qualifiers.is_const = true;
    return type;
}

// The type of a value before the language made it larger.
const Type* own_type(const Expression* e) { return behind_own_casts(e)->type.type; }

// The type by which it has a sign or none beside another number (measured in C and C++ with 1.52c, 2.0 and 4.0): that before the promotion, for 32 bits
// also behind a written cast to int, and in C++ two small numbers of `?:` are not made larger.
const Type* type_with_sign(const Unit& unit, const Expression* e) {
    e = behind_own_casts(e);
    if (!unit.target.is_16())
        for (const auto* c = as<CastExpression>(e); c != nullptr && c->type->kind == TypeKind::Int; c = as<CastExpression>(e)) e = behind_own_casts(c->operand);
    if (const auto* const c = as<ConditionalExpression>(e); c != nullptr && c->then_was != nullptr && unit.target.is_cpp()) {
        const Type *const a = c->then_was, *const b = c->otherwise_was;
        const int x = number_rank(a), y = number_rank(b), of_int = number_rank(unit.types.basic(TypeKind::Int));
        if (a->is_integer() && b->is_integer() && x < of_int && y < of_int) return x > y || (x == y && unit.types.is_unsigned(a)) ? a : b;
    }
    return e->type.type;
}

// Whether 1.52c works it out as a short number, for which it needs no conversion: an int is as long.
bool is_short_to_16_bits(const Expression* e) {
    if (as<IntegerExpression>(e) != nullptr) return true;
    if (number_rank(e->type.type) == 2) return true;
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
        number_rank(a) >= number_rank(b) && a->is_integer() && b->is_integer())
        return;
    if (const auto* const c = as<ConditionalExpression>(from)) {
        // (what is chosen from is as long as the longer of the two, not as an int)
        const Type *const x = own_type(c->then), *const y = own_type(c->otherwise);
        if (a->is_integer() && x->is_integer() && y->is_integer() && number_rank(x) < 3 && number_rank(y) < 3 && std::max(number_rank(x), number_rank(y)) <= number_rank(a)) return;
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
            if (a->kind != TypeKind::Float || number_rank(b) < (is_16() ? 4 : 3)) return;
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
            if (is_16() && !unit_.target.is_cpp() && is_unsigned && !unit_.types.is_unsigned(b) && value < 0)
                say.warning(from->at, 4018, kSmallLoss, std::format("'{}' : signed/unsigned mismatch", place));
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
    const int level = number_rank(b) == 3 ? kFromInt : kSmallLoss;
    if (!is_16()) {
        if (size(a) < size(b)) may_lose(level);
    } else if (number_rank(a) < number_rank(b) && !(number_rank(a) == 2 && is_short_to_16_bits(from))) {
        say.warning(from->at, 4135, level, "conversion between different integral types");
    }
}

void Warnings::of_signs(const Expression* left, const Expression* right, std::string_view sign, Position at) const {
    if (as<IntegerExpression>(left) != nullptr || as<IntegerExpression>(right) != nullptr) return;
    if (!left->type->is_integer() || !right->type->is_integer()) return;
    const auto is_unsigned = [&](const Type* t) { return unit_.types.is_unsigned(t); };
    if (is_unsigned(left->type.type) == is_unsigned(right->type.type)) return;
    const Expression* const with_sign = is_unsigned(left->type.type) ? right : left;
    if (is_unsigned(type_with_sign(unit_, with_sign))) return;
    unit_.diagnostics.warning(at, 4018, 3, std::format("'{}' : signed/unsigned mismatch", sign));
}

void Warnings::of_minus(const Expression* operand, Position at) const {
    if (operand->type->is_integer() && unit_.types.is_unsigned(operand->type.type))
        unit_.diagnostics.warning(at, 4146, 2, "unary minus operator applied to unsigned type, result still unsigned");
}

void Warnings::of_argument_size(const Expression* argument, const Type* parameter) const {
    if (!parameter->is_integer() || !argument->type->is_arithmetic()) return;
    const auto size = [&](const Type* t) { return unit_.types.size_of(t); };
    const Type* const type = argument->type.type;
    if (const auto* const n = as<IntegerExpression>(argument)) {
        if (!is_16() || size(type) <= size(parameter)) return;
        const auto value = static_cast<std::int64_t>(n->value);
        const std::int64_t half = std::int64_t{1} << (8 * size(parameter) - 1);
        if (number_rank(type) < 4 && value >= -half && value < 2 * half) return;
    } else if (as<FloatingExpression>(argument) != nullptr) {
        if (!is_16()) return;
    } else if (type->is_integer() && size(type) <= size(parameter)) {
        return;
    }
    hold(nullptr, argument->at, 4761, is_16() ? "integral size mismatch in argument : conversion supplied" : "integral size mismatch in argument; conversion supplied", 1);
}

// The warnings about statements come from Microsoft's generators: of a function that is left out nobody hears.
void Warnings::of_lost_segment(const Expression* pointer) const { hold(nullptr, pointer->at, 4759, "segment lost in conversion", 1); }

void Warnings::of_pointer_as_number(const Expression* pointer, const Type* to) const {
    if (!is_16() || unit_.target.is_cpp() || unit_.types.size_of(pointer->type.type) != 2 || pointer->type->is_function()) return;
    const std::uint32_t size = unit_.types.size_of(to);
    if (size == 4) hold(nullptr, pointer->at, 4769, "conversion of near pointer to long integer", 2);
    if (size == 1) of_lost_segment(pointer);
}

void Warnings::of_cast(const Expression* from, QualifiedType to, const Expression* made, Position at, const FunctionDeclaration* in) const {
    if (!is_16() || !from->type) return;
    QualifiedType shown = from->type;
    std::uint32_t size = 0;
    bool from_pointer = true;
    if (shown->kind == TypeKind::Array || shown->is_function()) {
        // (an array is named as one, a function as the pointer to it)
        const QualifiedType pointer(unit_.types.pointer_to(shown));
        size = unit_.types.size_of(pointer.type);
        if (shown->is_function()) shown = pointer;
    } else if (shown->is_pointer() || shown->is_integer()) {
        from_pointer = shown->is_pointer();
        size = unit_.types.size_of(shown.type);
        const QualifiedType named = shown_type(unit_, from);
        // (what is worked out is named by its right operand, where that is as long: a difference of pointers is a number)
        shown = from_pointer || (named->is_integer() && unit_.types.size_of(named.type) == size) ? named : QualifiedType(shown.type);
        if (const auto* const c = as<ConditionalExpression>(from)) shown.qualifiers.is_const |= shown_type(unit_, c->then).qualifiers.is_const;
        if (const auto* const n = as<IntegerExpression>(from); n != nullptr && !from_pointer && n->value == 0) return;
    } else {
        return;
    }
    if (from_pointer ? !to->is_integer() : !to->is_pointer()) return;
    const std::uint32_t wanted = unit_.types.size_of(to.type);
    const auto says = [&](std::string_view how) { return std::format("'cast' : {} from '{}' to '{}'", how, text_of_c(unit_, shown), text_of_c(unit_, to)); };
    if (wanted > size && !from_pointer) unit_.diagnostics.warning(at, 4306, 4, says("conversion") + " of greater size");
    if (wanted >= size) return;
    // (of an array in a far record only the generator speaks)
    const bool is_far_member = as<MemberExpression>(from) != nullptr && shown->kind == TypeKind::Array && size == 4;
    if (!is_far_member) unit_.diagnostics.warning(at, 4305, 2, says("truncation"));
    if (from_pointer && in != nullptr && as<IntegerExpression>(made) == nullptr) hold(in, at, 4759, "segment lost in conversion", 1);
}

void Warnings::hold(const FunctionDeclaration* in, Position at, int number, std::string text, int level) const {
    if (auto made = unit_.diagnostics.warning_made(at, number, level, std::move(text)))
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

void Warnings::of_end(const FunctionDeclaration& f, std::span<const LabelDeclaration* const> labels, std::span<const VariableDeclaration* const> variables, const Returns& returns) const {
    Diagnostics& say = unit_.diagnostics;
    const std::string name = f.name != nullptr ? "'" + *f.name + "'" : "";
    const Position end = f.end;
    const QualifiedType result = f.function_type()->result;
    const bool is_cpp = unit_.target.is_cpp();
    const bool gives_value = !result->is_void() && !result->is_error() && !result->is_dependent() && f.special != SpecialMember::Constructor && f.special != SpecialMember::Destructor;
    // (4.0 reads a function of a class when it is called: of the others it says nothing)
    const bool is_unread = f.of != nullptr && f.is_inline && unit_.target.version >= 1000;
    if (gives_value && !is_cpp) {
        if (is_16() ? !returns.with_value : !returns.any) say.warning(end, 4035, 3, name + " : no return value");
    } else if (gives_value && !is_unread) {
        if (!returns.with_value) {
            if (f.of == nullptr && f.name != nullptr && *f.name == "main") say.warning(end, 4508, 1, name + " : function should return a value; 'void' return type assumed");
            else if (returns.has_assembly && !is_16()) say.warning(end, 4035, 3, name + " : no return value");
            else if (!returns.any) say.error(end, 2561, name + " : function must return a value");
        } else if (comes_to_end(f.body)) {
            say.error(end, 2202, name + " : not all control paths return a value");
        }
    }
    if (say.errors() != 0) return;
    for (const LabelDeclaration* const l : labels)
        if (!l->is_used) say.warning(end, 4102, 3, "'" + *l->name + "' : unreferenced label");
    of_parameters(f, end);
    for (const VariableDeclaration* const v : variables) {
        if (v->is_used || v->initializer != nullptr || v->name == nullptr) continue;
        QualifiedType element = v->type;
        while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
        if (is_cpp && element->is_class()) continue;
        say.warning(end, 4101, 3, "'" + *v->name + "' : unreferenced local variable");
    }
}

void Warnings::of_empty_return(const FunctionDeclaration& f, Position at) const {
    const std::string name = f.name != nullptr ? "'" + *f.name + "'" : "";
    if (!unit_.target.is_cpp()) unit_.diagnostics.warning(at, 4033, 1, name + " must return a value");
    else if (!f.function_type()->result->is_dependent()) unit_.diagnostics.error(at, 2561, name + " : function must return a value");
}

void Warnings::of_empty_declaration(QualifiedType type, const Declaration* defined, Position at) const {
    if (type && (type->kind == TypeKind::Enum || type->is_error())) return;
    if (const auto* const c = as<ClassDeclaration>(defined)) {
        if (c->name == nullptr) unit_.diagnostics.warning(at, 4094, 2, std::format("untagged '{}' declared no symbols", c->key == ClassKey::Struct ? "struct" : c->key == ClassKey::Union ? "union" : "class"));
    } else if (is_16()) {
        unit_.diagnostics.warning(at, 4091, 2, "no symbols were declared");
    }
}

void Warnings::of_constant(const VariableDeclaration& v) const {
    if (v.initializer != nullptr || !v.is_defined || v.type->is_error()) return;
    QualifiedType element = v.type;
    while (const auto* const a = as<ArrayType>(element.type)) {
        if (element.qualifiers.is_const) break;
        element = a->element;
    }
    if (element.qualifiers.is_const) unit_.diagnostics.warning(v.at, 4132, 4, "'" + *v.name + "' : const object should be initialized");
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
    if (unit_.diagnostics.errors() != 0) return;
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
    // (where there are errors, no function is made)
    if (unit_.diagnostics.errors() != 0) return unit_.held_warnings.clear();
    for (HeldWarning& w : unit_.held_warnings) {
        const FunctionDeclaration* const f = w.function;
        const bool may_be_left_out = f != nullptr && (f->is_inline || f->storage == Storage::Static) && !f->is_virtual;
        if (!may_be_left_out || f->is_used) unit_.diagnostics.add(std::move(w.said));
    }
    unit_.held_warnings.clear();
}

} // namespace cb::build::front
