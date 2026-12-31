#include "build/front/expressions.hpp"
#include "build/front/known_value.hpp"
#include "build/front/mismatches.hpp"
#include "build/front/warnings.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <utility>

namespace cb::build::front {
namespace {

const char* text_of(BinaryOperator op) {
    switch (op) {
    case BinaryOperator::Multiply: return "*";
    case BinaryOperator::Divide: return "/";
    case BinaryOperator::Remainder: return "%";
    case BinaryOperator::Add: return "+";
    case BinaryOperator::Subtract: return "-";
    case BinaryOperator::ShiftLeft: return "<<";
    case BinaryOperator::ShiftRight: return ">>";
    case BinaryOperator::Less: return "<";
    case BinaryOperator::LessEqual: return "<=";
    case BinaryOperator::Greater: return ">";
    case BinaryOperator::GreaterEqual: return ">=";
    case BinaryOperator::Equal: return "==";
    case BinaryOperator::NotEqual: return "!=";
    case BinaryOperator::And: return "&";
    case BinaryOperator::Xor: return "^";
    case BinaryOperator::Or: return "|";
    case BinaryOperator::LogicalAnd: return "&&";
    case BinaryOperator::LogicalOr: return "||";
    case BinaryOperator::Comma: return ",";
    }
    return "";
}

bool is_error(const Expression* e) { return e->kind == ExpressionKind::Error || !e->type || e->type->is_error(); }

QualifiedType pointed_to(const Expression* e) { return static_cast<const PointerType*>(e->type.type)->to; }
bool is_pointer(const Expression* e) { return e->type->is_pointer(); }

// The variable an lvalue is a part of has an address that is known elsewhere.
void take_address(const Expression* e) {
    for (;;) {
        if (const auto* m = as<MemberExpression>(e); m != nullptr && !m->through_pointer) {
            e = m->object;
        } else if (const auto* r = as<ReferenceExpression>(e)) {
            if (auto* v = as<VariableDeclaration>(r->declaration)) v->has_address_taken = true;
            return;
        } else {
            return;
        }
    }
}

std::string_view word_of_class(const Expression* e) { return static_cast<const ClassType*>(e->type.type)->declaration->key == ClassKey::Union ? "union" : "struct"; }

// What a call names in its source; null: it goes through a pointer that has no name.
const Declaration* named_in_call(const Expression* e) {
    for (;;) {
        if (const auto* r = as<ReferenceExpression>(e)) return r->declaration;
        if (const auto* m = as<MemberExpression>(e); m != nullptr && !m->through_pointer) e = m->object;
        else if (const auto* u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::Dereference) e = u->operand;
        else if (const auto* b = as<BinaryExpression>(e); b != nullptr && b->op == BinaryOperator::Add) e = b->left;
        else if (const auto* f = as<CallExpression>(e)) e = f->function;
        else if (const auto* c = as<CastExpression>(e); c != nullptr && !c->is_written) e = c->operand;
        else return nullptr;
    }
}

FieldDeclaration* find_field(const ClassDeclaration* record, Name name, std::vector<FieldDeclaration*>& way) {
    if (record->members == nullptr) return nullptr;
    if (auto* f = as<FieldDeclaration>(record->members->find(name))) return f;
    for (Declaration* d : record->in_order) {
        auto* f = as<FieldDeclaration>(d);
        if (f == nullptr || !f->is_unnamed_record) continue;
        way.push_back(f);
        if (auto* found = find_field(static_cast<const ClassType*>(f->type.type)->declaration, name, way)) return found;
        way.pop_back();
    }
    return nullptr;
}

}  // namespace

namespace {

// To Microsoft C a cast of a variable is a place too, when it is no larger than the variable: ((char *)p)++, (char)i = 5, &(int)l.
Expression* seen_through_cast(Unit& unit, Expressions& make, Expression* e) {
    auto* c = as<CastExpression>(e);
    if (c == nullptr || !unit.target.extensions) return e;
    if (c->cast == CastKind::LvalueToValue) return c->operand;       // (a cast to the type it has)
    if (c->cast != CastKind::Pointer && c->cast != CastKind::PointerDistance && c->cast != CastKind::Integer && c->cast != CastKind::PointerToInteger && c->cast != CastKind::IntegerToPointer) return e;
    auto* held = as<CastExpression>(c->operand);
    if (held == nullptr || held->cast != CastKind::LvalueToValue || unit.types.size_of(held->type) < unit.types.size_of(c->type)) return e;
    Expression* const lvalue = held->operand;
    QualifiedType as_type = c->type;
    as_type.qualifiers.distance = lvalue->type.qualifiers.distance;
    as_type.qualifiers.based = lvalue->type.qualifiers.based;
    Expression* const address = make.unary(UnaryOperator::AddressOf, lvalue, e->at);
    return make.unary(UnaryOperator::Dereference, make.cast(unit.types.pointer_to(as_type), address, e->at), e->at);
}

}  // namespace

Expression* Expressions::error(Position at) {
    auto* e = unit_.arena.make<Expression>(ExpressionKind::Error);
    e->type = unit_.types.basic(TypeKind::Error);
    e->at = at;
    return e;
}

IntegerExpression* Expressions::integer(const Type* type, std::uint64_t value, Position at) {
    auto* e = unit_.arena.make<IntegerExpression>();
    e->type = type;
    e->at = at;
    const std::uint32_t bits = unit_.types.size_of(type) * 8;
    if (bits != 0 && bits < 64) {
        const std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
        value &= mask;
        if (type->is_integer() && !unit_.types.is_unsigned(type) && (value >> (bits - 1)) != 0) value |= ~mask;
    }
    e->value = value;
    return e;
}

FloatingExpression* Expressions::floating(const Type* type, const Real& value, Position at) {
    auto* e = unit_.arena.make<FloatingExpression>();
    e->type = type;
    e->at = at;
    e->value = value;
    return e;
}

Expression* Expressions::text(std::string bytes, bool is_wide, Position at) {
    bytes.append(is_wide ? 2 : 1, '\0');
    auto* e = unit_.arena.make<TextExpression>();
    e->at = at;
    e->is_wide = is_wide;
    e->is_lvalue = true;
    const Type* const element = unit_.types.basic(is_wide ? TypeKind::UnsignedShort : TypeKind::Char);
    e->type = unit_.types.array_of(element, static_cast<std::uint32_t>(bytes.size() / (is_wide ? 2 : 1)));
    e->bytes = std::move(bytes);
    return e;
}

Expression* Expressions::reference(Declaration* declaration, Position at) {
    const auto* const measured = only_measures_ ? as<VariableDeclaration>(declaration) : nullptr;
    const bool is_own = measured != nullptr && measured->is_local && measured->storage != Storage::Static;
    if (!only_measures_ || !(is_own || FunctionDeclaration::is(declaration->kind) || ParameterDeclaration::is(declaration->kind))) declaration->is_used = true;
    if (const auto* e = as<EnumeratorDeclaration>(declaration)) return integer(unit_.target.is_cpp() ? static_cast<const Type*>(e->of->type) : unit_.types.basic(TypeKind::Int), static_cast<std::uint64_t>(e->value), at);
    const auto* v = as<ValueDeclaration>(declaration);
    if (v == nullptr) return error(at);
    auto* e = unit_.arena.make<ReferenceExpression>();
    e->declaration = declaration;
    e->type = v->type;
    e->is_lvalue = !v->type->is_function();
    e->at = at;
    return e;
}

CastExpression* Expressions::cast_node(CastKind kind, QualifiedType to, Expression* operand) {
    auto* e = unit_.arena.make<CastExpression>();
    e->cast = kind;
    e->type = to;
    e->operand = operand;
    e->at = operand->at;
    return e;
}

const Type* Expressions::pointer_to(const Expression* e) { return unit_.types.pointer_to(e->type); }

// In C++ `const int n = 5;` is a name for 5 where its value is read.
const IntegerExpression* Expressions::constant_of(const Expression* e) const {
    if (!unit_.target.is_cpp() || !e->type || !e->type.qualifiers.is_const || e->type.qualifiers.is_volatile || !e->type->is_integer()) return nullptr;
    const auto* r = as<ReferenceExpression>(e);
    const auto* v = r != nullptr ? as<VariableDeclaration>(r->declaration) : nullptr;
    if (v == nullptr || v->initializer == nullptr || v->initializer->kind != Initializer::Kind::Value) return nullptr;
    return as<IntegerExpression>(v->initializer->value);
}

Expression* Expressions::value(Expression* e) {
    if (is_error(e)) return e;
    if (const auto* a = as<ArrayType>(e->type.type)) {
        take_address(e);
        QualifiedType element = a->element;
        element.qualifiers.is_const |= e->type.qualifiers.is_const;
        element.qualifiers.is_volatile |= e->type.qualifiers.is_volatile;
        element.qualifiers.is_unaligned |= e->type.qualifiers.is_unaligned;
        if (e->type.qualifiers.distance != Distance::Default) element.qualifiers.distance = e->type.qualifiers.distance;
        if (e->type.qualifiers.based != nullptr) element.qualifiers.based = e->type.qualifiers.based;
        return cast_node(CastKind::ArrayToPointer, unit_.types.pointer_to(element), e);
    }
    if (e->type->is_function()) return cast_node(CastKind::FunctionToPointer, unit_.types.pointer_to(e->type), e);
    if (const IntegerExpression* const known = constant_of(e)) return integer(e->type.type, known->value, e->at);
    if (e->is_lvalue) return cast_node(CastKind::LvalueToValue, e->type.type, e);
    return e;
}

Expression* Expressions::promoted(Expression* e) {
    e = value(e);
    if (is_error(e)) return e;
    const Type* const to = e->type->is_integer() || e->type->kind == TypeKind::Segment ? unit_.types.promoted(e->type.type) : e->type.type;
    return to == e->type.type ? e : folded(cast_node(CastKind::Integer, to, e));
}

// Measured with 1.52c and 2.0: a constant of the type float is rounded to it when it is assigned or given away as a double. A written cast, an
// operator and the first value of a static variable take it with all its digits, so the conversion stays in the tree for whoever makes code.
Expression* Expressions::converted_number(const Type* to, Expression* e) {
    if (as<FloatingExpression>(e) != nullptr && e->type->kind == TypeKind::Float && to->is_floating() && to->kind != TypeKind::Float) return cast_node(CastKind::Floating, to, e);
    return cast(to, e, e->at);
}

Expression* Expressions::unprototyped(Expression* e) {
    e = promoted(e);
    if (is_error(e)) return e;
    if (e->type->kind == TypeKind::Float) return converted_number(unit_.types.basic(TypeKind::Double), e);
    // (measured with 1.52c: where data is far, a near pointer goes as a far one; one to a function or with a base goes as it is)
    if (unit_.target.is_16() && is_pointer(e) && !pointed_to(e)->is_function() && pointed_to(e).qualifiers.based == nullptr) {
        QualifiedType to = pointed_to(e);
        const bool is_near = unit_.target.of_data(to.qualifiers.distance) == Distance::Near;
        to.qualifiers.distance = Distance::Default;
        if (is_near && unit_.target.of_data(Distance::Default) != Distance::Near) return cast(unit_.types.pointer_to(to), e, e->at);
    }
    return e;
}

bool Expressions::is_null(const Expression* e) const {
    const auto* i = as<IntegerExpression>(e);
    return i != nullptr && i->value == 0 && (i->type->is_integer() || (is_pointer(i) && pointed_to(i)->is_void()));
}

std::optional<std::int64_t> Expressions::constant(const Expression* e) const {
    const IntegerExpression* i = constant_of(e);
    if (i == nullptr) i = as<IntegerExpression>(e);
    if (i == nullptr || !(i->type->is_integer() || i->type->kind == TypeKind::Segment)) return std::nullopt;
    return static_cast<std::int64_t>(i->value);
}

bool Expressions::same(QualifiedType a, QualifiedType b, bool with_qualifiers) const {
    if (with_qualifiers && (a.qualifiers.is_const != b.qualifiers.is_const || a.qualifiers.is_volatile != b.qualifiers.is_volatile)) return false;
    if (are_same(a.type, b.type)) return are_written_the_same(a.type, b.type);
    if (a->kind != b->kind) {
        // (an enum is the integer it is kept as)
        const auto number = [&](const Type* t) { return as<EnumType>(t) != nullptr ? static_cast<const EnumType*>(t)->declaration->number : t; };
        return !unit_.target.is_cpp() && a->is_integer() && b->is_integer() && number(a.type) == number(b.type);
    }
    const auto near_or_far = [&](const Qualifiers& q) { return unit_.target.of_data(q.distance); };
    switch (a->kind) {
    case TypeKind::Pointer: case TypeKind::Reference: {
        const QualifiedType x = a->is_pointer() ? static_cast<const PointerType*>(a.type)->to : static_cast<const ReferenceType*>(a.type)->to;
        const QualifiedType y = b->is_pointer() ? static_cast<const PointerType*>(b.type)->to : static_cast<const ReferenceType*>(b.type)->to;
        if (!x->is_function() && near_or_far(x.qualifiers) != near_or_far(y.qualifiers)) return false;
        return x.qualifiers.based == y.qualifiers.based && same(x, y);
    }
    case TypeKind::Array: {
        const auto *x = static_cast<const ArrayType*>(a.type), *y = static_cast<const ArrayType*>(b.type);
        return (!x->count || !y->count || *x->count == *y->count) && same(x->element, y->element);
    }
    case TypeKind::Function: {
        const auto *x = static_cast<const FunctionType*>(a.type), *y = static_cast<const FunctionType*>(b.type);
        const auto how = [&](Convention c) { return c == Convention::Default ? unit_.target.convention : c; };
        if (!same(x->result, y->result) || how(x->convention) != how(y->convention) || unit_.target.of_code(x->distance) != unit_.target.of_code(y->distance)) return false;
        if (!x->has_prototype || !y->has_prototype) return true;
        return x->variadic == y->variadic && take_the_same(*x, *y) && std::ranges::equal(x->parameters, y->parameters, [&](const QualifiedType& p, const QualifiedType& q) { return same(p, q, false); });
    }
    default: return false;
    }
}

bool Expressions::same_to_4(QualifiedType a, QualifiedType b) const {
    if (unit_.target.version < 1000 || !are_same(a.type, b.type)) return false;
    return !a->is_function() || take_the_same(static_cast<const FunctionType&>(*a.type), static_cast<const FunctionType&>(*b.type));
}

Expressions::Likeness Expressions::likeness(QualifiedType before, QualifiedType now) const {
    const Qualifiers &a = before.qualifiers, &b = now.qualifiers;
    const bool one_kind = before->kind == now->kind;
    // (measured with 1.52c and 2.0: a pointer's own const is not looked at)
    const bool one_way = (one_kind && before->is_pointer()) || (a.is_const == b.is_const && a.is_volatile == b.is_volatile);
    Likeness inside = Likeness::Same;
    if (are_same(before.type, now.type)) {
        // nothing more to look at
    } else if (!one_kind) {
        // In C integers of one size go together; in 32 bits those with and without a sign do as well.
        const bool one_size = !unit_.target.is_cpp() && before->is_integer() && now->is_integer() && unit_.types.size_of(before.type) == unit_.types.size_of(now.type) &&
                              (!unit_.target.is_16() || unit_.types.is_unsigned(before.type) == unit_.types.is_unsigned(now.type));
        if (!one_size) return Likeness::OtherType;
    } else if (const auto* const p = as<PointerType>(before.type)) {
        const QualifiedType x = p->to, y = static_cast<const PointerType*>(now.type)->to;
        inside = likeness(x, y);
        const bool one_distance = x->is_function() || unit_.target.of_data(x.qualifiers.distance) == unit_.target.of_data(y.qualifiers.distance);
        if (inside == Likeness::Same && (!one_distance || x.qualifiers.based != y.qualifiers.based)) inside = Likeness::OtherModifiers;
    } else if (const auto* const r = as<ArrayType>(before.type)) {
        const auto* const other = static_cast<const ArrayType*>(now.type);
        if (r->count && other->count && *r->count != *other->count) return Likeness::OtherType;
        inside = likeness(r->element, other->element);
    } else if (const auto* const f = as<FunctionType>(before.type)) {
        const auto* const other = static_cast<const FunctionType*>(now.type);
        inside = likeness(f->result, other->result);
        if (inside != Likeness::OtherType && !same(before, now, false)) {
            FunctionType alike = *other;        // (is it only how it is called?)
            alike.result = f->result;
            alike.convention = f->convention;
            alike.distance = f->distance;
            if (!same(before, QualifiedType(&alike), false)) return Likeness::OtherType;
            const auto how = [&](Convention c) { return c == Convention::Default ? unit_.target.convention : c; };
            if (how(f->convention) != how(other->convention) || unit_.target.of_code(f->distance) != unit_.target.of_code(other->distance)) inside = Likeness::OtherModifiers;
        }
    } else if (!same(before, now, false)) {
        return Likeness::OtherType;
    }
    return inside == Likeness::Same && !one_way ? Likeness::OtherModifiers : inside;
}

QualifiedType Expressions::merged(QualifiedType a, QualifiedType b) {
    if (are_same(a.type, b.type) || a->kind != b->kind) return a;
    if (const auto* x = as<ArrayType>(a.type)) {
        const auto* y = static_cast<const ArrayType*>(b.type);
        return {unit_.types.array_of(merged(x->element, y->element), x->count ? x->count : y->count), a.qualifiers};
    }
    if (const auto* x = as<FunctionType>(a.type)) {
        const auto* y = static_cast<const FunctionType*>(b.type);
        if (!x->has_prototype && y->has_prototype) return b;
    }
    return a;
}

Expression* Expressions::convert(Expression* e, QualifiedType to, For why) {
    auto added = Mismatches::Added::Nothing;
    return convert(e, to, why, added);
}

Expression* Expressions::convert(Expression* e, QualifiedType to, For why, Mismatches::Added& added) {
    using enum Mismatches::Added;
    e = value(e);
    const Type* const type = to.type;
    if (is_error(e) || type->is_error() || are_same(e->type.type, type)) return e;
    Diagnostics& say = unit_.diagnostics;
    const char* const place = why == For::Argument ? (unit_.target.is_cpp() || unit_.target.version >= 1000 ? "function" : "argument") : why == For::Return ? "return" : why == For::Initializer ? "initializing" : "=";
    const Type* const from = e->type.type;
    if (type->is_arithmetic() && from->is_arithmetic()) {
        Warnings(unit_).of_conversion(e, to, place);
        return converted_number(type, e);
    }
    if (type->is_pointer() && from->is_pointer()) {
        if (!is_null(e)) {
            added = Mismatches(unit_).of_pointers(type, shown_type(unit_, e), place, e->at, Mismatches::Use::Converted);
            if (unit_.types.size_of(type) < unit_.types.size_of(from) && !pointed_to(e)->is_function()) Warnings(unit_).of_lost_segment(e);
        }
        return cast(type, e, e->at);
    }
    if (type->is_pointer() && (from->is_integer() || from->kind == TypeKind::Segment)) {
        if (!is_null(e) && from->kind != TypeKind::Segment) {
            Mismatches(unit_).of_levels(type, shown_type(unit_, e), place, e->at);
            added = DifferentTypes;
        }
        return cast(type, e, e->at);
    }
    if (from->is_pointer() && (type->is_integer() || type->kind == TypeKind::Segment)) {
        if (type->kind != TypeKind::Segment) {
            Warnings(unit_).of_pointer_as_number(e, type);
            Mismatches(unit_).of_levels(type, shown_type(unit_, e), place, e->at);
            added = DifferentTypes;
        }
        return cast(type, e, e->at);
    }
    if ((type->kind == TypeKind::Segment && from->is_integer()) || (from->kind == TypeKind::Segment && type->is_integer())) return cast(type, e, e->at);
    if (from->is_void()) {
        say.error(e->at, 2120, "'void' illegal with all types");
    } else {
        say.error(e->at, 2115, std::format("'{}' : incompatible types", place));
        added = DifferentTypes;
    }
    return error(e->at);
}

Expression* Expressions::cast(QualifiedType to, Expression* e, Position at) {
    const Type* const type = to.type;
    if (type->is_void()) {
        if (is_error(e)) return e;
        return cast_node(CastKind::ToVoid, type, e->is_lvalue || !e->type->is_function() ? value(e) : e);
    }
    e = value(e);
    if (is_error(e) || type->is_error()) return error(at);
    const Type* const from = e->type.type;
    if (from == type) return e;
    const auto made = [&](CastKind kind) {
        CastExpression* const c = cast_node(kind, type, e);
        c->at = at;
        return folded(c);
    };
    const bool from_number = from->is_integer() || from->kind == TypeKind::Segment, to_number = type->is_integer() || type->kind == TypeKind::Segment;
    if (from_number && type->kind == TypeKind::Bool) return made(CastKind::ToBoolean);
    if (from_number && to_number) return made(CastKind::Integer);
    if (from_number && type->is_floating()) return made(CastKind::IntegerToFloating);
    if (from->is_floating() && to_number) return made(CastKind::FloatingToInteger);
    if (from->is_floating() && type->is_floating()) return made(CastKind::Floating);
    if (type->is_pointer() && from_number) return made(is_null(e) ? CastKind::NullPointer : CastKind::IntegerToPointer);
    if (from->is_pointer() && to_number) {
        Expression* const number = made(type->kind == TypeKind::Bool ? CastKind::ToBoolean : CastKind::PointerToInteger);
        if (type->kind == TypeKind::Segment || as<IntegerExpression>(number) != nullptr) return number;
        // (where a member is in a record at 0: offsetof)
        const auto known = known_value(unit_, number);
        return known && known->of == KnownValue::Of::Number ? integer(type, static_cast<std::uint64_t>(known->number), at) : number;
    }
    if (from->is_pointer() && type->is_pointer()) {
        if (is_null(e)) return made(CastKind::NullPointer);
        const QualifiedType a = static_cast<const PointerType*>(type)->to, b = pointed_to(e);
        if (a.qualifiers.based != b.qualifiers.based) return made(CastKind::PointerBased);
        const auto distance = [&](QualifiedType t) {
            const auto* f = as<FunctionType>(t.type);
            return f != nullptr ? unit_.target.of_code(f->distance != Distance::Default ? f->distance : t.qualifiers.distance) : unit_.target.of_data(t.qualifiers.distance);
        };
        return made(unit_.target.is_16() && distance(a) != distance(b) ? CastKind::PointerDistance : CastKind::Pointer);
    }
    if (type->is_class() && same(type, from, false)) return e;
    if (unit_.target.is_cpp()) unit_.diagnostics.error(at, 2440, std::format("'type cast' : cannot convert from '{}' to '{}'", front::text_of(from), front::text_of(type)));
    else if (from->is_void()) unit_.diagnostics.error(at, 2069, "cast of 'void' term to non-'void'");
    else unit_.diagnostics.error(at, 2440, std::format("'cast' : cannot convert from '{}' to '{}'", text_of_c(unit_, shown_type(unit_, e)), text_of_c(unit_, type)));
    return error(at);
}

Expression* Expressions::folded(CastExpression* e) {
    if (const auto* i = as<IntegerExpression>(e->operand)) {
        switch (e->cast) {
        case CastKind::Integer: case CastKind::NullPointer: case CastKind::Pointer: return integer(e->type.type, i->value, e->at);
        case CastKind::IntegerToPointer:
            if (i->type->kind == TypeKind::Segment) return e;
            return integer(e->type.type, i->value, e->at);
        case CastKind::PointerToInteger:
            if (e->type->kind == TypeKind::Segment) return e;
            return integer(e->type.type, i->value, e->at);
        case CastKind::ToBoolean: return integer(e->type.type, i->value != 0 ? 1 : 0, e->at);
        case CastKind::IntegerToFloating:
            return floating(e->type.type, real_of(i->value, unit_.types.is_unsigned(i->type.type)), e->at);
        default: return e;
        }
    }
    if (const auto* f = as<FloatingExpression>(e->operand)) {
        if (e->cast == CastKind::Floating) {
            if (e->type->kind == TypeKind::Float && !f->value.is_infinite() && Real(static_cast<double>(f->value.to_float())).is_infinite())
                unit_.diagnostics.warning(e->at, 4056, 2, "overflow in floating-point constant arithmetic");
            return floating(e->type.type, f->value, e->at);
        }
        if (e->cast == CastKind::FloatingToInteger)
            if (const auto whole = f->value.to_whole()) return integer(e->type.type, *whole, e->at);
    }
    return e;
}

Expression* Expressions::wrong_operand(std::string_view sign, const Expression* operand, Position at) {
    const bool is_class = operand->type->is_class();
    if (operand->type->is_void()) unit_.diagnostics.error(at, 2120, "'void' illegal with all types");
    else if (is_class && unit_.target.is_cpp()) unit_.diagnostics.error(at, 2675, std::format("unary '{}' : '{}' does not define this operator or a conversion to a type acceptable to the predefined operator", sign, front::text_of(operand->type.type)));
    else if (is_class) unit_.diagnostics.error(at, 2088, std::format("'{}' : illegal for {}", sign, word_of_class(operand)));
    else unit_.diagnostics.error(at, 2171, std::format("'{}' : illegal operand", sign == "-" && !unit_.target.is_cpp() ? "unary minus" : sign));
    return error(at);
}

Expression* Expressions::wrong_operands(std::string_view sign, const Expression* left, const Expression* right, Position at, bool only_whole) {
    Diagnostics& say = unit_.diagnostics;
    const auto fits = [&](const Expression* e) { return only_whole ? e->type->is_integer() : e->type->is_arithmetic(); };
    if (left->type->is_void() || right->type->is_void()) {
        say.error(at, 2120, "'void' illegal with all types");
    } else if (left->type->is_class() || right->type->is_class()) {
        const Expression* const c = left->type->is_class() ? left : right;
        if (unit_.target.is_cpp()) say.error(at, 2676, std::format("binary '{}' : '{}' does not define this operator or a conversion to a type acceptable to the predefined operator", sign, front::text_of(left->type.type)));
        else say.error(at, 2088, std::format("'{}' : illegal for {}", sign, word_of_class(c)));
    } else if (!fits(left)) {
        say.error(at, unit_.target.is_16() ? 2121 : 2296, std::format("'{}' : bad left operand", sign));
    } else {
        say.error(at, unit_.target.is_16() ? 2121 : 2297, std::format("'{}' : bad right operand", sign));
    }
    return error(at);
}

Expression* Expressions::test(Expression* e) {
    e = value(e);
    if (is_error(e) || e->type->is_scalar()) return e;
    if (e->type->is_void()) unit_.diagnostics.error(e->at, 2120, "'void' illegal with all types");
    else if (unit_.target.is_cpp()) unit_.diagnostics.error(e->at, 2451, "conditional expression of type '" + front::text_of(e->type) + "' is illegal");
    else unit_.diagnostics.error(e->at, 2083, "struct comparison illegal");
    return error(e->at);
}

bool Expressions::is_changeable(const Expression* e, std::string_view sign, Position at) {
    if (!e->is_lvalue || e->type->kind == TypeKind::Array) {
        if (sign == "++" || sign == "--") unit_.diagnostics.error(at, 2105, "'" + std::string(sign) + "' needs l-value");
        else unit_.diagnostics.error(at, 2106, "'" + std::string(sign) + "' : left operand must be l-value");
        return false;
    }
    if (e->type.qualifiers.is_const) {
        unit_.diagnostics.error(at, 2166, "l-value specifies const object");
        return false;
    }
    return true;
}

Expression* Expressions::unary(UnaryOperator op, Expression* operand, Position at) {
    if (is_error(operand)) return operand;
    const auto made = [&](QualifiedType type, Expression* of, bool is_lvalue = false) {
        auto* e = unit_.arena.make<UnaryExpression>();
        e->op = op;
        e->operand = of;
        e->type = type;
        e->is_lvalue = is_lvalue;
        e->at = at;
        return e;
    };
    switch (op) {
    case UnaryOperator::Plus: case UnaryOperator::Minus: {
        Expression* const e = promoted(operand);
        if (!e->type->is_arithmetic()) return wrong_operand(op == UnaryOperator::Plus ? "+" : "-", e, at);
        if (op == UnaryOperator::Minus) Warnings(unit_).of_minus(e, at);
        return op == UnaryOperator::Plus ? e : folded(made(e->type.type, e));
    }
    case UnaryOperator::Complement: {
        Expression* const e = promoted(operand);
        return e->type->is_integer() ? folded(made(e->type.type, e)) : wrong_operand("~", e, at);
    }
    case UnaryOperator::Not: {
        if (operand->type->is_class()) return wrong_operand("!", operand, at);
        Expression* const e = test(operand);
        return is_error(e) ? e : folded(made(unit_.types.basic(TypeKind::Int), e));
    }
    case UnaryOperator::AddressOf: {
        operand = seen_through_cast(unit_, *this, operand);
        if (auto* u = as<UnaryExpression>(operand); u != nullptr && u->op == UnaryOperator::Dereference) return u->operand;
        if (!operand->is_lvalue && !operand->type->is_function()) {
            unit_.diagnostics.error(at, 2102, "'&' requires l-value");
            return error(at);
        }
        if (const auto* m = as<MemberExpression>(operand); m != nullptr && as<FieldDeclaration>(m->member) != nullptr && static_cast<const FieldDeclaration*>(m->member)->is_bit_field) {
            unit_.diagnostics.error(at, 2104, "'&' on bit field ignored");
            return error(at);
        }
        take_address(operand);
        return made(pointer_to(operand), operand);
    }
    case UnaryOperator::Dereference: {
        Expression* const e = value(operand);
        if (!is_pointer(e) || pointed_to(e)->is_void()) {
            unit_.diagnostics.error(at, 2100, "illegal indirection");
            return error(at);
        }
        if (auto* u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::AddressOf && u->operand->type == pointed_to(e)) return u->operand;
        return made(pointed_to(e), e, !pointed_to(e)->is_function());
    }
    default: {
        operand = seen_through_cast(unit_, *this, operand);
        const char* const sign = op == UnaryOperator::PreIncrement || op == UnaryOperator::PostIncrement ? "++" : "--";
        if (!is_changeable(operand, sign, at)) return error(at);
        const Type* const type = operand->type.type;
        if (!type->is_arithmetic() && !type->is_pointer()) return wrong_operand(sign, operand, at);
        return made(type, operand);
    }
    }
}

Expression* Expressions::folded(UnaryExpression* e) {
    if (const auto* i = as<IntegerExpression>(e->operand)) {
        switch (e->op) {
        case UnaryOperator::Minus: return integer(e->type.type, 0 - i->value, e->at);
        case UnaryOperator::Complement: return integer(e->type.type, ~i->value, e->at);
        case UnaryOperator::Not: return integer(e->type.type, i->value == 0 ? 1 : 0, e->at);
        default: return e;
        }
    }
    if (const auto* f = as<FloatingExpression>(e->operand)) {
        if (e->op == UnaryOperator::Minus) return floating(e->type.type, -f->value, e->at);
        if (e->op == UnaryOperator::Not) return integer(e->type.type, f->value.is_zero() ? 1 : 0, e->at);
    }
    return e;
}

Expression* Expressions::node(BinaryOperator op, const Type* type, Expression* left, Expression* right, Position at) {
    auto* e = unit_.arena.make<BinaryExpression>();
    e->op = op;
    e->type = type;
    e->left = left;
    e->right = right;
    e->at = at;
    return folded(e);
}

Expression* Expressions::binary(BinaryOperator op, Expression* left, Expression* right, Position at) {
    if (is_error(left)) return left;
    if (is_error(right)) return right;
    const Type* const integer_type = unit_.types.basic(TypeKind::Int);
    switch (op) {
    case BinaryOperator::Comma: {
        right = value(right);
        auto* e = unit_.arena.make<BinaryExpression>();
        e->op = op;
        e->type = right->type;
        e->left = value(left);
        e->right = right;
        e->at = at;
        return e;
    }
    case BinaryOperator::LogicalAnd: case BinaryOperator::LogicalOr:
        if (left->type->is_class() || right->type->is_class()) return wrong_operands(text_of(op), left, right, at, false);
        left = test(left);
        right = test(right);
        if (is_error(left) || is_error(right)) return error(at);
        return node(op, integer_type, left, right, at);
    case BinaryOperator::Add: case BinaryOperator::Subtract: return add(op, left, right, at);
    case BinaryOperator::Less: case BinaryOperator::LessEqual: case BinaryOperator::Greater: case BinaryOperator::GreaterEqual: case BinaryOperator::Equal: case BinaryOperator::NotEqual:
        return compare(op, left, right, at);
    default: break;
    }
    left = promoted(left);
    right = promoted(right);
    const bool whole = op != BinaryOperator::Multiply && op != BinaryOperator::Divide;
    if (whole ? !left->type->is_integer() || !right->type->is_integer() : !left->type->is_arithmetic() || !right->type->is_arithmetic()) return wrong_operands(text_of(op), left, right, at, whole);
    if (op == BinaryOperator::ShiftLeft || op == BinaryOperator::ShiftRight) return node(op, left->type.type, left, right, at);
    const Type* const type = unit_.types.common(left->type.type, right->type.type);
    return node(op, type, cast(type, left, left->at), cast(type, right, right->at), at);
}

Expression* Expressions::add(BinaryOperator op, Expression* left, Expression* right, Position at) {
    left = promoted(left);
    right = promoted(right);
    if (left->type->is_arithmetic() && right->type->is_arithmetic()) {
        const Type* const type = unit_.types.common(left->type.type, right->type.type);
        return node(op, type, cast(type, left, left->at), cast(type, right, right->at), at);
    }
    if (op == BinaryOperator::Add && is_pointer(right)) std::swap(left, right);
    if (!is_pointer(left)) {
        if (!is_pointer(right) || !left->type->is_arithmetic()) return wrong_operands(text_of(op), left, right, at, false);
        unit_.diagnostics.error(at, 2113, "pointer can only be subtracted from another pointer");
        return error(at);
    }
    const QualifiedType to = pointed_to(left);
    if (unit_.types.size_of(to) == 0) {
        unit_.diagnostics.error(at, to->is_void() ? 2036 : 2027, std::format("'{}' : unknown size", front::text_of(to)));
        return error(at);
    }
    if (is_pointer(right)) {
        if (op == BinaryOperator::Add) {
            unit_.diagnostics.error(at, 2110, "cannot add two pointers");
            return error(at);
        }
        const QualifiedType other = pointed_to(right);
        const bool is_alike = same(to, other, false);
        if (!is_alike && !other->is_void()) {
            if (unit_.target.is_cpp()) {
                unit_.diagnostics.error(at, 2230, std::format("'{}' : indirection to different types", text_of(op)));
                return error(at);
            }
            Mismatches(unit_).of_pointers(shown_type(unit_, left), shown_type(unit_, right), text_of(op), at, Mismatches::Use::Compared);
        }
        // (the farther of the two, as they are compared; what the left one leads to is counted)
        const Type* common = left->type.type;
        if (unit_.types.size_of(right->type) > unit_.types.size_of(left->type)) {
            QualifiedType far_one = to;
            far_one.qualifiers.distance = other.qualifiers.distance;
            far_one.qualifiers.based = other.qualifiers.based;
            common = is_alike ? right->type.type : unit_.types.pointer_to(far_one);
        }
        return node(op, unit_.types.difference_type(static_cast<const PointerType*>(common)->to), cast(common, left, left->at), cast(common, right, right->at), at);
    }
    if (!right->type->is_integer()) {
        if (!right->type->is_arithmetic()) return wrong_operands(text_of(op), right, right, at, true);
        unit_.diagnostics.error(at, 2111, "pointer addition requires integral operand");
        return error(at);
    }
    const Distance distance = unit_.target.of_data(to.qualifiers.distance);
    const bool is_long = unit_.target.is_16() && to.qualifiers.based == nullptr && (distance == Distance::Huge || distance == Distance::Near32);
    const auto wanted = static_cast<std::uint32_t>(is_long ? 4 : unit_.target.int_size());
    if (unit_.types.size_of(right->type) != wanted) right = cast(unit_.types.basic(is_long ? TypeKind::Long : TypeKind::Int), right, right->at);
    return node(op, left->type.type, left, right, at);
}

Expression* Expressions::compare(BinaryOperator op, Expression* left, Expression* right, Position at) {
    left = promoted(left);
    right = promoted(right);
    const Type* type = nullptr;
    const bool is_ordered = op != BinaryOperator::Equal && op != BinaryOperator::NotEqual;
    const auto no_conversion = [&] {
        unit_.diagnostics.error(at, 2446, std::format("'{}' : no conversion from '{}' to '{}'", text_of(op), front::text_of(is_pointer(left) ? right->type : left->type), front::text_of(is_pointer(left) ? left->type : right->type)));
        return error(at);
    };
    if (left->type->is_arithmetic() && right->type->is_arithmetic()) {
        Warnings(unit_).of_signs(left, right, text_of(op), at);
        type = unit_.types.common(left->type.type, right->type.type);
    } else if (is_pointer(left) && is_pointer(right)) {
        const std::uint32_t a = unit_.types.size_of(left->type), b = unit_.types.size_of(right->type);
        type = is_null(left) || (b > a && !is_null(right)) ? right->type.type : left->type.type;
        const QualifiedType x = pointed_to(left), y = pointed_to(right);
        if (unit_.target.is_cpp()) {
            if (!x->is_void() && !y->is_void() && !is_null(left) && !is_null(right) && !same(x, y, false)) return no_conversion();
        } else if (!is_null(left) && !is_null(right)) {
            Mismatches(unit_).of_pointers(shown_type(unit_, left), shown_type(unit_, right), text_of(op), at, is_ordered ? Mismatches::Use::Ordered : Mismatches::Use::Compared);
        }
    } else if ((is_pointer(left) && right->type->is_integer()) || (is_pointer(right) && left->type->is_integer())) {
        type = is_pointer(left) ? left->type.type : right->type.type;
        if (!is_null(is_pointer(left) ? right : left)) {
            if (unit_.target.is_cpp()) return no_conversion();
            Mismatches(unit_).of_levels(shown_type(unit_, left), shown_type(unit_, right), text_of(op), at);
        }
    } else {
        return wrong_operands(text_of(op), left, right, at, false);
    }
    return node(op, unit_.types.basic(TypeKind::Int), cast(type, left, left->at), cast(type, right, right->at), at);
}

Expression* Expressions::folded(BinaryExpression* e) {
    const auto *x = as<IntegerExpression>(e->left), *y = as<IntegerExpression>(e->right);
    const Type* const type = e->type.type;
    const auto truth = [&](bool on) { return integer(type, on ? 1 : 0, e->at); };
    // (the right side is not looked at when the left decides)
    if (e->op == BinaryOperator::LogicalAnd && x != nullptr && x->value == 0) return truth(false);
    if (e->op == BinaryOperator::LogicalOr && x != nullptr && x->value != 0) return truth(true);
    if (x != nullptr && y != nullptr) {
        if (is_pointer(e)) return e;
        const Type* const of = x->type.type;
        const bool is_unsigned = unit_.types.is_unsigned(of) || of->is_pointer();
        const std::uint64_t a = x->value, b = y->value;
        const auto sa = static_cast<std::int64_t>(a), sb = static_cast<std::int64_t>(b);
        switch (e->op) {
        case BinaryOperator::Multiply: return integer(type, a * b, e->at);
        case BinaryOperator::Add: return integer(type, a + b, e->at);
        case BinaryOperator::Subtract: return of->is_pointer() ? static_cast<Expression*>(e) : integer(type, a - b, e->at);
        case BinaryOperator::And: return integer(type, a & b, e->at);
        case BinaryOperator::Xor: return integer(type, a ^ b, e->at);
        case BinaryOperator::Or: return integer(type, a | b, e->at);
        case BinaryOperator::Divide: case BinaryOperator::Remainder: {
            if (b == 0) {
                unit_.diagnostics.error(e->at, 2124, "divide or mod by zero");
                return error(e->at);
            }
            const bool divides = e->op == BinaryOperator::Divide;
            if (is_unsigned) return integer(type, divides ? a / b : a % b, e->at);
            if (sb == -1) return integer(type, divides ? 0 - a : 0, e->at);
            return integer(type, static_cast<std::uint64_t>(divides ? sa / sb : sa % sb), e->at);
        }
        case BinaryOperator::ShiftLeft: case BinaryOperator::ShiftRight: {
            const std::uint32_t bits = unit_.types.size_of(of) * 8;
            if (b >= bits) {        // (measured: Visual C++ 1.52c takes the count of a long by its lowest five bits)
                if (bits == 64) return e;
                if (unit_.target.is_16() && (b & 31) < bits) return integer(type, e->op == BinaryOperator::ShiftLeft ? a << (b & 31) : is_unsigned ? a >> (b & 31) : static_cast<std::uint64_t>(sa >> (b & 31)), e->at);
                return integer(type, e->op == BinaryOperator::ShiftRight && !is_unsigned && sa < 0 ? ~std::uint64_t{0} : 0, e->at);
            }
            if (e->op == BinaryOperator::ShiftLeft) return integer(type, a << b, e->at);
            return integer(type, is_unsigned ? a >> b : static_cast<std::uint64_t>(sa >> b), e->at);
        }
        case BinaryOperator::Less: return truth(is_unsigned ? a < b : sa < sb);
        case BinaryOperator::LessEqual: return truth(is_unsigned ? a <= b : sa <= sb);
        case BinaryOperator::Greater: return truth(is_unsigned ? a > b : sa > sb);
        case BinaryOperator::GreaterEqual: return truth(is_unsigned ? a >= b : sa >= sb);
        case BinaryOperator::Equal: return truth(a == b);
        case BinaryOperator::NotEqual: return truth(a != b);
        case BinaryOperator::LogicalAnd: return truth(a != 0 && b != 0);
        case BinaryOperator::LogicalOr: return truth(a != 0 || b != 0);
        case BinaryOperator::Comma: return e;
        }
    }
    const auto *f = as<FloatingExpression>(e->left), *g = as<FloatingExpression>(e->right);
    if (f == nullptr || g == nullptr) return e;
    const Real &a = f->value, &b = g->value;
    const Real::Digits digits = digits_of(unit_.target);
    const auto made = [&](const Real& v) {
        if (Real(v.to_double()).is_infinite() && unit_.types.size_of(type) <= 8) unit_.diagnostics.warning(e->at, 4056, 2, "overflow in floating-point constant arithmetic");
        return floating(type, v, e->at);
    };
    switch (e->op) {
    case BinaryOperator::Multiply: return made(Real::product(a, b, digits));
    case BinaryOperator::Divide: return b.is_zero() ? static_cast<Expression*>(e) : made(Real::quotient(a, b, digits));
    case BinaryOperator::Add: return made(Real::sum(a, b, digits));
    case BinaryOperator::Subtract: return made(Real::sum(a, -b, digits));
    case BinaryOperator::Less: return truth(a < b);
    case BinaryOperator::LessEqual: return truth(a <= b);
    case BinaryOperator::Greater: return truth(a > b);
    case BinaryOperator::GreaterEqual: return truth(a >= b);
    case BinaryOperator::Equal: return truth(a == b);
    case BinaryOperator::NotEqual: return truth(a != b);
    default: return e;
    }
}

Expression* Expressions::assign(Expression* to, Expression* from, Position at) {
    if (is_error(to)) return to;
    if (is_error(from)) return from;
    to = seen_through_cast(unit_, *this, to);
    if (!is_changeable(to, "=", at)) return error(at);
    Expression* const converted = convert(from, to->type, For::Assignment);
    if (is_error(converted)) return converted;
    auto* e = unit_.arena.make<AssignExpression>();
    e->to = to;
    e->value = converted;
    e->type = to->type.type;
    e->at = at;
    return e;
}

Expression* Expressions::assign_with(BinaryOperator op, Expression* to, Expression* from, Position at) {
    if (is_error(to)) return to;
    to = seen_through_cast(unit_, *this, to);
    if (!is_changeable(to, std::string(text_of(op)) + "=", at)) return error(at);
    const std::string sign = std::string(text_of(op)) + "=";
    const Expression *const x = value(to), *const y = value(from);
    if (is_error(y)) return error(at);
    if (is_pointer(x) && !y->type->is_integer() && (op == BinaryOperator::Add || op == BinaryOperator::Subtract)) {
        if (y->type->is_class() || y->type->is_void()) return wrong_operands(sign, y, y, at, true);
        if (unit_.target.is_cpp()) unit_.diagnostics.error(at, 2114, std::format("'{}' : pointer on left; needs integral value on right", sign));
        else unit_.diagnostics.error(at, unit_.target.is_16() ? 2121 : 2297, std::format("'{}' : bad right operand", sign));
        return error(at);
    }
    if (!x->type->is_arithmetic() && !is_pointer(x)) return wrong_operands(sign, x, y, at, false);
    if ((is_pointer(x) && op != BinaryOperator::Add && op != BinaryOperator::Subtract) || (is_pointer(y) && !is_pointer(x))) return wrong_operands(sign, x, y, at, false);
    // What the operation itself would be says how both sides are made ready.
    Expression* const worked_out = binary(op, to, from, at);
    if (is_error(worked_out)) return worked_out;
    auto* const b = as<BinaryExpression>(worked_out);
    if (b == nullptr || b->left->kind == ExpressionKind::Integer || (to->type->is_pointer() != b->type->is_pointer())) return wrong_operands(sign, x, y, at, false);
    // (what only works on bits is not warned of)
    if (op <= BinaryOperator::Subtract) Warnings(unit_).of_conversion(value(from), to->type, std::string(text_of(op)) + "=");
    auto* e = unit_.arena.make<AssignExpression>();
    e->to = to;
    // (measured: an operator takes all digits of a float constant, but for the quick generator of 1.52c)
    const bool is_rounded = unit_.target.is_16() && !unit_.target.optimizes && as<FloatingExpression>(y) != nullptr && y->type->kind == TypeKind::Float;
    e->value = is_rounded ? converted_number(b->right->type.type, value(from)) : b->right;
    e->has_operator = true;
    e->op = op;
    e->worked_out_as = b->type.type;
    e->type = to->type.type;
    e->at = at;
    return e;
}

Expression* Expressions::conditional(Expression* tested, Expression* then, Expression* otherwise, Position at) {
    tested = test(tested);
    then = value(then);
    otherwise = value(otherwise);
    if (is_error(tested) || is_error(then) || is_error(otherwise)) return error(at);
    const Type *a = then->type.type, *b = otherwise->type.type, *type = nullptr;
    if (a->is_arithmetic() && b->is_arithmetic()) type = unit_.types.common(a, b);
    else if (a->is_void() || b->is_void()) {
        if (a != b && !unit_.target.is_cpp()) unit_.diagnostics.warning(at, 4053, 1, "one void operand for '?:'");
        type = unit_.types.basic(TypeKind::Void);
    } else if (same(a, b, false) || (a->is_pointer() && b->is_pointer() && same_to_4(pointed_to(then), pointed_to(otherwise)))) {
        type = a;
        // (what either leads to and is const stays so)
        if (!unit_.target.is_cpp() && a->is_pointer()) {
            QualifiedType to = pointed_to(then);
            const Qualifiers& other = pointed_to(otherwise).qualifiers;
            if (other.is_const > to.qualifiers.is_const || other.is_volatile > to.qualifiers.is_volatile) {
                to.qualifiers.is_const |= other.is_const;
                to.qualifiers.is_volatile |= other.is_volatile;
                type = unit_.types.pointer_to(to);
            }
        }
    }
    else if (a->is_pointer() && is_null(otherwise)) type = a;
    else if (b->is_pointer() && is_null(then)) type = b;
    else if (a->is_pointer() && b->is_pointer()) {
        if (!unit_.target.is_cpp()) Mismatches(unit_).of_pointers(shown_type(unit_, then), shown_type(unit_, otherwise), ":", at, Mismatches::Use::Compared);
        // To void when one is; else the first; the farther of the two in any case.
        QualifiedType to = pointed_to(then)->is_void() ? pointed_to(then) : pointed_to(otherwise)->is_void() ? pointed_to(otherwise) : pointed_to(then);
        const QualifiedType far = unit_.types.size_of(b) > unit_.types.size_of(a) ? pointed_to(otherwise) : pointed_to(then);
        to.qualifiers.distance = far.qualifiers.distance;
        to.qualifiers.based = far.qualifiers.based;
        if (!unit_.target.is_cpp()) {
            to.qualifiers.is_const = pointed_to(then).qualifiers.is_const || pointed_to(otherwise).qualifiers.is_const;
            to.qualifiers.is_volatile = pointed_to(then).qualifiers.is_volatile || pointed_to(otherwise).qualifiers.is_volatile;
        }
        type = unit_.types.pointer_to(to);
    } else if (a->is_pointer() != b->is_pointer() && (a->is_integer() || b->is_integer())) {
        if (unit_.target.is_cpp()) unit_.diagnostics.warning(at, 4047, 1, "':' : different levels of indirection");
        else Mismatches(unit_).of_levels(shown_type(unit_, then), shown_type(unit_, otherwise), ":", at);
        type = a->is_pointer() ? a : b;
    } else if (!unit_.target.is_cpp()) {
        unit_.diagnostics.error(at, 2115, "':' : incompatible types");
        return error(at);
    } else {
        unit_.diagnostics.error(at, 2446, std::format("':' : no conversion between '{}' and '{}'", front::text_of(a), front::text_of(b)));
        return error(at);
    }
    then = cast(type, then, then->at);
    otherwise = cast(type, otherwise, otherwise->at);
    if (const auto* i = as<IntegerExpression>(tested)) return i->value != 0 ? then : otherwise;
    auto* e = unit_.arena.make<ConditionalExpression>();
    e->test = tested;
    e->then = then;
    e->otherwise = otherwise;
    e->then_was = a;
    e->otherwise_was = b;
    e->type = type;
    e->at = at;
    return e;
}

Expression* Expressions::call(Expression* function, std::vector<Expression*> arguments, Position at) {
    if (is_error(function)) return function;
    const FunctionType* type = as<FunctionType>(function->type.type);
    if (type == nullptr) {
        function = value(function);
        if (is_pointer(function)) type = as<FunctionType>(pointed_to(function).type);
    }
    const Declaration* const named = named_in_call(function);
    // (*p)(x) is p(x)
    if (auto* u = as<UnaryExpression>(function); u != nullptr && u->op == UnaryOperator::Dereference) function = u->operand;
    if (type == nullptr) {
        if (named != nullptr && named->name != nullptr && !unit_.target.is_cpp()) unit_.diagnostics.error(at, 2063, "'" + *named->name + "' : not a function");
        else unit_.diagnostics.error(at, 2064, "term does not evaluate to a function");
        return error(at);
    }
    const std::string name = named != nullptr && named->name != nullptr ? *named->name : unit_.target.is_16() ? "function through ptr" : "function through pointer";
    const std::size_t known = type->has_prototype ? type->parameters.size() : 0;
    if (type->has_prototype && arguments.size() < known) {
        unit_.diagnostics.error(at, 2198, "'" + name + "' : too few actual parameters");
        return error(at);
    }
    // (a function that is made with nothing between its parentheses takes nothing)
    const auto* const f = as<FunctionDeclaration>(named);
    const bool takes_none = known == 0 && !type->variadic && (type->has_prototype || (f != nullptr && f->parameters.empty() && f->is_defined));
    const bool are_too_many = type->has_prototype && arguments.size() > known && !type->variadic;
    bool is_wrong = false;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const bool was_wrong = is_error(arguments[i]);
        auto added = Mismatches::Added::Nothing;
        if (i < known) {
            Expression* const given = value(arguments[i]);
            arguments[i] = convert(given, type->parameters[i], For::Argument, added);
            if (!is_error(given) && !is_error(arguments[i])) Warnings(unit_).of_argument_size(given, type->parameters[i].type);
        } else {
            arguments[i] = unprototyped(arguments[i]);
            if (type->variadic && is_pointer(arguments[i]) && pointed_to(arguments[i]).qualifiers.based != nullptr)
                unit_.diagnostics.warning(arguments[i]->at, 4025, 1, std::format("'{}' : based pointer passed to function with variable arguments: parameter {}", name, i + 1));
        }
        const Position place = arguments[i]->at;
        if (added == Mismatches::Added::DifferentTypes) unit_.diagnostics.warning(place, 4024, 1, std::format("'{}' : different types for formal and actual parameter {}", name, i + 1));
        if (added == Mismatches::Added::PointerMismatch) unit_.diagnostics.warning(place, 4022, 1, std::format("'{}' : pointer mismatch for actual parameter {}", name, i + 1));
        if (was_wrong) return arguments[i];
        is_wrong |= is_error(arguments[i]);
        if (arguments[i]->type->is_void()) {
            unit_.diagnostics.error(arguments[i]->at, 2037, "an argument has no value");
            return error(at);
        }
    }
    if (is_wrong) return error(at);
    if (takes_none && !arguments.empty()) unit_.diagnostics.warning(at, 4087, 1, "'" + name + "' : declared with 'void' parameter list");
    else if (are_too_many) unit_.diagnostics.warning(at, 4020, 1, "'" + name + "' : too many actual parameters");
    auto* e = unit_.arena.make<CallExpression>();
    e->function = function;
    e->arguments = std::move(arguments);
    e->type = type->result.type;
    e->at = at;
    return e;
}

Expression* Expressions::index(Expression* array, Expression* index, Position at) {
    Expression* const sum = add(BinaryOperator::Add, array, index, at);
    if (is_error(sum)) return sum;
    if (!is_pointer(sum)) {
        unit_.diagnostics.error(at, 2109, "subscript requires array or pointer type");
        return error(at);
    }
    return unary(UnaryOperator::Dereference, sum, at);
}

Expression* Expressions::member(Expression* object, bool through_pointer, Name name, Position at) {
    if (is_error(object)) return object;
    if (through_pointer) object = value(object);
    const QualifiedType of = through_pointer ? (is_pointer(object) ? pointed_to(object) : QualifiedType()) : object->type;
    const auto* type = of ? as<ClassType>(of.type) : nullptr;
    if (type == nullptr) {
        if (through_pointer) unit_.diagnostics.error(at, 2223, "left of '->" + *name + "' must point to struct/union");
        else unit_.diagnostics.error(at, 2224, "left of '." + *name + "' must have struct/union type");
        return error(at);
    }
    if (!type->declaration->is_defined && !type->declaration->is_being_defined) {
        unit_.diagnostics.error(at, 2037, "left of '" + *name + "' specifies undefined struct/union '" + (type->declaration->name != nullptr ? *type->declaration->name : "") + "'");
        return error(at);
    }
    std::vector<FieldDeclaration*> way;
    FieldDeclaration* const field = find_field(type->declaration, name, way);
    if (field == nullptr) {
        unit_.diagnostics.error(at, 2039, "'" + *name + "' : is not a member of '" + (type->declaration->name != nullptr ? *type->declaration->name : "<unnamed>") + "'");
        return error(at);
    }
    way.push_back(field);
    Qualifiers outer = of.qualifiers;
    for (FieldDeclaration* f : way) {
        auto* m = unit_.arena.make<MemberExpression>();
        m->object = object;
        m->through_pointer = through_pointer;
        m->member = f;
        m->is_lvalue = through_pointer || object->is_lvalue;
        m->at = at;
        m->type = f->type;
        // The member is where the whole is.
        Qualifiers& q = m->type.qualifiers;
        q.is_const |= outer.is_const;
        q.is_volatile |= outer.is_volatile;
        q.is_unaligned |= outer.is_unaligned;
        q.distance = outer.distance;
        q.based = outer.based;
        outer = q;
        object = m;
        through_pointer = false;
    }
    return object;
}

Expression* Expressions::size_of(QualifiedType type, Position at) {
    if (const auto* r = as<ReferenceType>(type.type)) type = r->to;     // (what it refers to)
    const std::uint32_t size = unit_.types.size_of(type);
    if (size == 0 && !type->is_error()) {
        if (type->is_void() || type->is_function()) {
            unit_.diagnostics.warning(at, 4034, 1, "sizeof returns 0");
        } else if (const auto* a = as<ArrayType>(type.type); a != nullptr && !a->count) {
            if (unit_.target.is_cpp()) {
                unit_.diagnostics.error(at, 2070, "illegal sizeof operand");
                return error(at);
            }
            unit_.diagnostics.warning(at, 4034, 1, "sizeof returns 0");
        } else {
            unit_.diagnostics.error(at, 2027, "use of undefined type '" + front::text_of(type) + "'");
            return error(at);
        }
    }
    return integer(unit_.types.size_type(), size, at);
}

Expression* Expressions::segment_offset(Expression* segment, Expression* offset, Position at) {
    segment = value(segment);
    offset = value(offset);
    if (is_error(segment) || is_error(offset)) return error(at);
    segment = cast(unit_.types.basic(TypeKind::Segment), segment, at);
    if (is_error(segment)) return segment;
    QualifiedType to = unit_.types.basic(TypeKind::Void);
    if (is_pointer(offset)) to = pointed_to(offset);
    else if (offset->type->is_integer()) offset = cast(unit_.types.basic(TypeKind::UnsignedInt), offset, at);
    else return wrong_operands(":>", offset, offset, at, true);
    to.qualifiers.based = nullptr;
    to.qualifiers.distance = Distance::Far;
    auto* e = unit_.arena.make<SegmentOffsetExpression>();
    e->segment = segment;
    e->offset = offset;
    e->type = unit_.types.pointer_to(to);
    e->at = at;
    return e;
}

}  // namespace cb::build::front
