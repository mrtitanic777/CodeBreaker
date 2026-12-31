// The expressions of C++ (see cplusplus.hpp).
#include <algorithm>
#include <format>
#include <utility>

#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front::cplusplus {

namespace {

bool is_error(const Expression* e) {
    return e->kind == ExpressionKind::Error || !e->type || e->type->is_error();
}

Operator operator_of(BinaryOperator op) {
    switch (op) {
    case BinaryOperator::Multiply: return Operator::Star;
    case BinaryOperator::Divide: return Operator::Slash;
    case BinaryOperator::Remainder: return Operator::Percent;
    case BinaryOperator::Add: return Operator::Plus;
    case BinaryOperator::Subtract: return Operator::Minus;
    case BinaryOperator::ShiftLeft: return Operator::ShiftLeft;
    case BinaryOperator::ShiftRight: return Operator::ShiftRight;
    case BinaryOperator::Less: return Operator::Less;
    case BinaryOperator::LessEqual: return Operator::LessEqual;
    case BinaryOperator::Greater: return Operator::Greater;
    case BinaryOperator::GreaterEqual: return Operator::GreaterEqual;
    case BinaryOperator::Equal: return Operator::Equal;
    case BinaryOperator::NotEqual: return Operator::NotEqual;
    case BinaryOperator::And: return Operator::Ampersand;
    case BinaryOperator::Xor: return Operator::Caret;
    case BinaryOperator::Or: return Operator::Pipe;
    case BinaryOperator::LogicalAnd: return Operator::AndAnd;
    case BinaryOperator::LogicalOr: return Operator::OrOr;
    case BinaryOperator::Comma: return Operator::Comma;
    }
    return Operator::None;
}

Operator assigning(BinaryOperator op) {
    switch (op) {
    case BinaryOperator::Multiply: return Operator::StarAssign;
    case BinaryOperator::Divide: return Operator::SlashAssign;
    case BinaryOperator::Remainder: return Operator::PercentAssign;
    case BinaryOperator::Add: return Operator::PlusAssign;
    case BinaryOperator::Subtract: return Operator::MinusAssign;
    case BinaryOperator::ShiftLeft: return Operator::ShiftLeftAssign;
    case BinaryOperator::ShiftRight: return Operator::ShiftRightAssign;
    case BinaryOperator::And: return Operator::AmpersandAssign;
    case BinaryOperator::Xor: return Operator::CaretAssign;
    default: return Operator::PipeAssign;
    }
}

bool for_objects(const Declaration* d) {
    if (d->kind == DeclarationKind::Field) return true;
    return std::ranges::any_of(functions_of(d), [](const FunctionDeclaration* f) {
        return !f->is_static_member && f->op != Operator::New && f->op != Operator::Delete;
    });
}

} // namespace

Expression* Cplusplus::wrong(Parser& p, Position at, int number, const std::string& text) {
    unit_.diagnostics.error(at, number, text);
    return p.expressions().error(at);
}

// ---- names

Expression* Cplusplus::named(Parser& p, const Found& found, Position at, bool is_qualified) {
    Declaration* const d = found.declaration;
    Semantics& means = this->means(p);
    if (found.is_ambiguous)
        return wrong(p, at, 2385, "'" + *d->name + "' : is ambiguous in '" + text_of_class(*found.in) + "'");
    if (found.in != nullptr) {
        Expression* object = for_objects(d) ? means.this_object(at) : nullptr;
        if (object != nullptr) {
            const ClassDeclaration* const c = class_of(object->type);
            if (c != found.in && !is_base(*found.in, *c)) object = nullptr;
        }
        Expression* const e = means.member(object, d, found.in, at, is_qualified);
        if (object != nullptr) by_this_.insert(e);
        if (object != nullptr && is_qualified) qualified_.insert(e);
        return e;
    }
    if (d->kind == DeclarationKind::Overloads || d->kind == DeclarationKind::Template)
        return means.member(nullptr, d, nullptr, at, false);
    if (const auto* const t = as<TemplateParameterDeclaration>(d); t != nullptr && !t->is_type) { // N, in general
        auto* const e = p.make<DependentExpression>(at);
        e->name = t->name;
        e->type = unit_.types.template_parameter(t);
        return e;
    }
    if (const auto* const field = as<FieldDeclaration>(d))
        if (VariableDeclaration* const whole = means.variable_of(field))
            return means.member(p.expressions().reference(whole, at), d, class_of(whole->type), at, false);
    if (!ValueDeclaration::is(d->kind) && d->kind != DeclarationKind::Enumerator)
        return wrong(p, at, 2275, "'" + *d->name + "' : illegal use of this type as an expression");
    Expression* const e = p.expressions().reference(d, at);
    if (const auto* const r = as<ReferenceType>(e->type.type)) {
        e->type = r->to;
        e->is_lvalue = !r->to->is_function();
    }
    return e;
}

// A member for objects where there is no object; it is there (null) only behind the & that makes a pointer to it.
// `start`: where the name began.
Expression* Cplusplus::without_object(Parser& p, const Found& found, std::uint32_t start, Position at,
                                      bool is_qualified) {
    const std::uint32_t here = p.place();
    std::uint32_t before = start;
    const auto is_behind = [&](auto what) { // (what stands before it, brackets aside)
        if (before == 0) return false;
        p.rewind(before - 1);
        const bool is_one = p.at(what);
        p.rewind(here);
        return is_one;
    };
    while (is_behind(Mark::LeftParenthesis)) --before;
    if (is_behind(Mark::Ampersand)) {
        // a & A::k is no address
        if (--before == 0) return nullptr;
        p.rewind(before - 1);
        const TokenKind kind = p.peek().kind;
        if (p.at(Mark::RightParenthesis)) { // (a type) &A::k
            int open = 0;
            for (std::uint32_t at_bracket = before - 1;; --at_bracket) {
                p.rewind(at_bracket);
                open += p.at(Mark::RightParenthesis) ? 1 : p.at(Mark::LeftParenthesis) ? -1 : 0;
                if (open == 0 || at_bracket == 0) break;
            }
            const bool is_cast = open == 0 && p.starts_type(1);
            p.rewind(here);
            if (is_cast) return nullptr;
            p.rewind(before - 1);
        }
        const bool is_operand = p.at_name() || p.at(Word::This) || p.at(Mark::RightParenthesis) ||
                                p.at(Mark::RightBracket) || kind == TokenKind::Number || kind == TokenKind::Character;
        p.rewind(here);
        if (!is_operand) return nullptr;
    }
    const std::string name = *found.declaration->name;
    if (p.scope()->kind() == ScopeKind::Prototype)
        return wrong(p, at, 2648, "'" + name + "' : use of member as default parameter requires static member");
    if (is_behind(Word::Sizeof)) return wrong(p, at, 2070, "illegal sizeof operand");
    if (p.at(Mark::LeftParenthesis)) return wrong(p, at, 2064, "term does not evaluate to a function");
    // (the class around this one: Visual C++ 4.0 looks no further than for types, statics and enumerators there)
    const FunctionDeclaration* const f = p.function();
    const ClassDeclaration* const own = f != nullptr ? f->of : nullptr;
    const bool is_inherited = own != nullptr && is_base(*found.in, *own);
    const bool is_outer = !is_qualified && own != found.in && !is_inherited;
    const std::string whole =
        "'" + (is_inherited ? text_of_class(*own) + "::" : "") + text_of_class(*found.in) + "::" + name + "'";
    if (is_outer && unit_.target.version >= 1000)
        return wrong(p, at, 2327, whole + " : member from enclosing class is not a type name, static, or enumerator");
    return wrong(p, at, 2597, whole + " : does not specify an object");
}

Expression* Cplusplus::read_name(Parser& p) {
    const Position at = p.peek().at;
    const std::uint32_t start = p.place();
    const Qualifier q = read_qualifier(p);
    Declarator d;
    if (p.at(Word::Operator)) {
        read_operator(p, d);
    } else if (p.at(Mark::Tilde) && q.of != nullptr) {
        p.take();
        if (p.at_name()) p.take();
        d.name = destructor_name(unit_.arena);
    } else if (p.at_name()) {
        d.name = p.take().text;
    } else {
        p.syntax_error();
        return p.expressions().error(at);
    }
    if (q.is_wrong) return p.expressions().error(at);
    const Found found = q.is_there ? look_in(q, d.name) : look_up(p, d.name);
    if (found.declaration == nullptr) {
        if (q.of != nullptr)
            return wrong(p, at, 2039, "'" + *d.name + "' : is not a member of '" + text_of_class(*q.of) + "'");
        return wrong(p, at, 2065, "'" + *d.name + "' : undeclared identifier");
    }
    // C::C(x) is C(x)
    if (q.of != nullptr && found.declaration == q.of && p.at(Mark::LeftParenthesis)) return read_made_of(p, q.of->type, at);
    Expression* const e = named(p, found, at, q.is_there);
    if (e->kind == ExpressionKind::PointerToMember && found.declaration->kind == DeclarationKind::Field)
        if (Expression* const said = without_object(p, found, start, at, q.is_there)) return said;
    // f<int>(x)
    if (auto* const o = as<OverloadedExpression>(e); o != nullptr && p.at(Mark::Less)) {
        const bool has_template = std::ranges::any_of(
            o->functions->functions, [](const Declaration* f) { return f->kind == DeclarationKind::Template; });
        if (has_template) {
            p.take();
            o->arguments = read_template_arguments(p);
            o->has_arguments = true;
        }
    }
    return e;
}

Expression* Cplusplus::primary(Parser& p) {
    const Token t = p.peek();
    Semantics& means = this->means(p);
    if (p.at(Mark::Scope)) {
        if (p.word(1) == Word::New || p.word(1) == Word::Delete) {
            p.take();
            return p.at(Word::New) ? read_new(p, true) : read_delete(p, true);
        }
        return p.starts_type() ? read_made(p) : read_name(p);
    }
    if (t.kind != TokenKind::Name) return nullptr;
    switch (p.word()) {
    case Word::This: {
        p.take();
        Expression* const self = means.this_object(t.at);
        if (self == nullptr) {
            const FunctionDeclaration* const f = p.function();
            if (f == nullptr)
                return wrong(p, t.at, 2355, "'this' : can only be referenced inside non-static member functions");
            const bool is_member = f->of != nullptr;
            return wrong(p, t.at, is_member ? 2671 : 2673,
                         "'" + *f->name + "' : " + (is_member ? "static member" : "global") +
                             " functions do not have 'this' pointers");
        }
        return static_cast<UnaryExpression*>(self)->operand;
    }
    case Word::True:
    case Word::False:
        return p.expressions().integer(unit_.types.basic(TypeKind::Bool), p.take().text->size() == 4 ? 1 : 0, t.at);
    case Word::New: return read_new(p, false);
    case Word::Delete: return read_delete(p, false);
    case Word::Throw: {
        p.take();
        if (unit_.target.version < 900)
            unit_.diagnostics.error(t.at, 2290, "C++ 'throw' syntax is reserved for future use");
        auto* const e = p.make<ThrowExpression>(t.at);
        e->type = unit_.types.basic(TypeKind::Void);
        if (p.at(Mark::Semicolon) || p.at(Mark::RightParenthesis) || p.at(Mark::Colon) || p.at(Mark::Comma)) return e;
        Expression* const value = p.parse_assignment();
        if (is_error(value)) return value;
        e->value = value->type->is_class() ? means.convert(value, value->type.type, Expressions::For::Initializer)
                                           : p.expressions().value(value);
        if (is_error(e->value)) return e->value;
        if (value->type->is_class()) uses_destructor(p, value->type, t.at);
        return e;
    }
    case Word::ConstCast:
    case Word::DynamicCast:
    case Word::ReinterpretCast:
    case Word::StaticCast: return read_named_cast(p);
    case Word::TypeId: {
        p.take();
        p.expect(Mark::LeftParenthesis);
        auto* const e = p.make<TypeIdExpression>(t.at);
        if (p.starts_type())
            e->of = p.parse_type_name();
        else
            e->expression = p.parse_expression();
        p.expect(Mark::RightParenthesis);
        const auto* const info = as<ClassDeclaration>(unit_.file_scope->find(unit_.arena.name("type_info")));
        if (info == nullptr)
            return wrong(p, t.at, 2065, "'type_info' : must be declared before typeid is used (typeinfo.h)");
        e->type = info->type;
        e->type.qualifiers.is_const = true;
        e->is_lvalue = true;
        if (const auto* const r = as<ReferenceType>(e->of.type)) e->of = r->to;
        if (e->expression != nullptr && is_error(e->expression)) return e->expression;
        return e;
    }
    case Word::Operator: return read_name(p);
    case Word::None: break;
    default: return p.starts_type() ? read_made(p) : nullptr; // int(x)
    }
    if (p.starts_type()) return read_made(p);
    if (leads_on(p, 0)) return read_name(p);
    // A name that is C's as well is left to C, which knows what may be done in place.
    const Found found = look_up(p, t.text);
    const Declaration* const d = found.declaration;
    const auto* const v = as<ValueDeclaration>(d);
    const bool is_plain_one = d == nullptr || d->kind == DeclarationKind::Enumerator ||
                              (v != nullptr && v->kind != DeclarationKind::Field && as<ReferenceType>(v->type.type) == nullptr);
    return found.in == nullptr && is_plain_one ? nullptr : read_name(p);
}

// T(x), int(x), T()
Expression* Cplusplus::read_made(Parser& p) {
    const Position at = p.peek().at;
    const Specifiers s = p.parse_specifiers();
    return read_made_of(p, s.type, at);
}

Expression* Cplusplus::read_made_of(Parser& p, QualifiedType type, Position at) {
    if (!p.expect(Mark::LeftParenthesis)) return p.expressions().error(at);
    std::vector<Expression*> arguments = p.parse_arguments();
    for (Expression* const a : arguments)
        if (is_error(a)) return a;
    Semantics& means = this->means(p);
    if (type->is_class() && arguments.size() != 1) {
        Expression* const e = means.construct(type, std::move(arguments), at);
        if (auto* const c = as<ConstructExpression>(e); c != nullptr && c->constructor == nullptr) c->zeroes = true;
        if (!is_error(e)) uses_destructor(p, type, at);
        return e;
    }
    if (arguments.empty())
        return type->is_void()
                   ? p.expressions().cast(type, p.expressions().integer(unit_.types.basic(TypeKind::Int), 0, at), at)
                   : means.convert(p.expressions().integer(unit_.types.basic(TypeKind::Int), 0, at), type.type,
                                   Expressions::For::Initializer);
    if (arguments.size() > 1)
        return wrong(p, at, 2440, "'type cast' : cannot convert several values to '" + text_of(type) + "'");
    Expression* const e = means.cast(type, arguments[0], at);
    if (!is_error(e) && !is_error(arguments[0])) Warnings(unit_).of_cast(arguments[0], type, e, at, p.function());
    return e;
}

Expression* Cplusplus::read_named_cast(Parser& p) {
    const Position at = p.peek().at;
    const Word which = p.word();
    p.take();
    p.expect(Mark::Less);
    const QualifiedType to = p.parse_type_name();
    p.expect(Mark::Greater);
    p.expect(Mark::LeftParenthesis);
    Expression* e = p.parse_expression();
    p.expect(Mark::RightParenthesis);
    if (is_error(e) || to->is_error()) return e;
    Semantics& means = this->means(p);
    using CastWord = Semantics::CastWord;
    if (which != Word::DynamicCast)
        return means.cast(to, e, at,
                          which == Word::StaticCast  ? CastWord::Static
                          : which == Word::ConstCast ? CastWord::Const
                                                     : CastWord::Reinterpret);
    // To a base it is what is always done; else the object is asked what it is.
    const auto* const pointer = as<PointerType>(to.type);
    const auto* const reference = as<ReferenceType>(to.type);
    const QualifiedType target = pointer != nullptr     ? pointer->to
                                 : reference != nullptr ? reference->to
                                                        : QualifiedType();
    if (!target || (class_of(target) == nullptr && !(pointer != nullptr && target->is_void())))
        return wrong(p, at, 2680, "'" + text_of(to) + "' : invalid target type for dynamic_cast");
    e = pointer != nullptr ? p.expressions().value(e) : means.as_object(e);
    if (is_error(e)) return e;
    const auto* const from_pointer = as<PointerType>(e->type.type);
    if (pointer != nullptr && from_pointer == nullptr)
        return wrong(p, at, 2681, "'" + text_of(e->type) + "' : invalid expression type for dynamic_cast");
    const ClassDeclaration* const from = class_of(pointer != nullptr ? from_pointer->to : e->type);
    const ClassDeclaration* const c = class_of(target);
    if (from == nullptr)
        return wrong(p, at, 2681, "'" + text_of(e->type) + "' : invalid expression type for dynamic_cast");
    if (c != nullptr && (c == from || is_base(*c, *from))) return means.convert(e, to, Expressions::For::Initializer);
    if (!from->has_virtual_functions)
        return wrong(p, at, 2683,
                     "'" + text_of_class(*from) + "' : invalid dynamic_cast of a class without virtual functions");
    CastExpression* const made = p.expressions().cast_node(CastKind::Dynamic, reference != nullptr ? target : to, e);
    made->is_lvalue = reference != nullptr;
    made->is_written = true;
    made->at = at;
    return made;
}

// ---- new and delete

Expression* Cplusplus::default_made(Parser& p, QualifiedType type, Position at) {
    const QualifiedType element = Semantics::innermost_object(type);
    if (!element->is_class()) return nullptr;
    Expression* const e = means(p).construct(element, {}, at);
    if (is_error(e)) return e;
    const auto* const c = as<ConstructExpression>(e);
    return c != nullptr && c->constructor == nullptr ? nullptr : e;
}

void Cplusplus::uses_destructor(Parser& p, QualifiedType type, Position at) {
    QualifiedType element = type;
    while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
    const ClassDeclaration* const c = class_of(element);
    if (c == nullptr) return;
    FunctionDeclaration* const f = destructor_of(*c);
    if (f == nullptr) return;
    f->is_used = true;
    if (!is_trivial(*f) && !means(p).reaches(*f, type))
        unit_.diagnostics.error(at, 2262, "'" + text_of_class(*c) + "' : cannot be destroyed");
    means(p).check_access(*f, c, c, at);
}

Expression* Cplusplus::read_new(Parser& p, bool is_global) {
    const Position at = p.take().at;
    Semantics& means = this->means(p);
    auto* const e = p.make<NewExpression>(at);
    QualifiedType type;
    bool in_parentheses = false;
    if (p.at(Mark::LeftParenthesis) && !p.starts_type(1)) {
        p.take();
        e->placement = p.parse_arguments();
    }
    if (p.at(Mark::LeftParenthesis) && p.starts_type(1)) {
        p.take();
        type = p.parse_type_name();
        p.expect(Mark::RightParenthesis);
        in_parentheses = true;
    } else {
        const Specifiers s = p.parse_specifiers();
        if (!s.has_type) p.syntax_error();
        type = s.type;
        Modifiers m = s.modifiers;
        const auto take_modifiers = [&] {
            const Modifiers more = p.parse_modifiers();
            for (const Modifiers& one : {m, more}) {
                type.qualifiers.is_const |= one.qualifiers.is_const;
                type.qualifiers.is_volatile |= one.qualifiers.is_volatile;
                if (one.qualifiers.distance != Distance::Default) type.qualifiers.distance = one.qualifiers.distance;
            }
            m = {};
        };
        take_modifiers();
        for (;;) {
            if (const Type* const of = member_pointer_of(p))
                type = of->is_error() ? of : unit_.types.member_pointer(of, type);
            else if (p.accept(Mark::Star))
                type = unit_.types.pointer_to(type);
            else
                break;
            take_modifiers();
        }
    }
    if (!in_parentheses && p.accept(Mark::LeftBracket)) {
        // the first count may be any number, the others are part of the type
        e->count = means.convert(p.parse_expression(), unit_.types.size_type(), Expressions::For::Argument);
        p.expect(Mark::RightBracket);
        std::vector<std::uint32_t> counts;
        while (p.accept(Mark::LeftBracket)) {
            counts.push_back(static_cast<std::uint32_t>(p.parse_constant()));
            p.expect(Mark::RightBracket);
        }
        for (auto n = counts.rbegin(); n != counts.rend(); ++n) type = unit_.types.array_of(type, *n);
    } else if (const auto* const a = as<ArrayType>(type.type)) { // new of a typedef's array
        e->count = p.expressions().integer(unit_.types.size_type(), a->count.value_or(1), at);
        type = a->element;
    }
    if (type->is_error()) return p.expressions().error(at);
    if (ClassDeclaration* const c = class_of(type)) complete(p, *c);
    if (e->count != nullptr) {
        QualifiedType element = type;
        while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
        if (ClassDeclaration* const c = class_of(element)) c->is_made_in_arrays = true;
    }
    if (unit_.types.size_of(type) == 0) return wrong(p, at, 2027, "use of undefined type '" + text_of(type) + "'");
    e->made = type;
    std::vector<Expression*> arguments;
    const bool has_arguments = p.accept(Mark::LeftParenthesis);
    if (has_arguments) arguments = p.parse_arguments();
    QualifiedType element = type;
    while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
    element.qualifiers = {};
    if (e->count != nullptr && !arguments.empty())
        return wrong(p, at, 2538, "'new' : cannot specify initializer for arrays");
    if (element->is_class()) {
        if (e->count != nullptr) {
            e->value = default_made(p, type, at);
        } else {
            Expression* const made = means.construct(Semantics::innermost_object(type), std::move(arguments), at);
            const auto* const c = as<ConstructExpression>(made);
            e->value = c != nullptr && c->constructor == nullptr ? nullptr : made;
        }
    } else if (!arguments.empty()) {
        if (arguments.size() > 1)
            return wrong(p, at, 2440, "'new' : cannot convert several values to '" + text_of(type) + "'");
        e->value = means.convert(arguments[0], element, Expressions::For::Initializer);
    } else if (has_arguments && e->count == nullptr) {
        e->value = means.convert(p.expressions().integer(unit_.types.basic(TypeKind::Int), 0, at), element,
                                 Expressions::For::Initializer);
    }
    if ((e->value != nullptr && is_error(e->value)) || (e->count != nullptr && is_error(e->count)))
        return p.expressions().error(at);
    if (e->count != nullptr) uses_destructor(p, type, at);

    // The function that gives the memory: the class's, when it is one object, or that of the whole program.
    const auto functions = [&](Operator op) -> Found {
        const Name name = operator_name(unit_.arena, op);
        const ClassDeclaration* const c = class_of(element);
        if (c != nullptr && !is_global && e->count == nullptr)
            if (const FoundMember m = find_member(*c, name); m.declaration != nullptr)
                return {m.declaration, m.in, m.is_ambiguous};
        return {unit_.file_scope->find(name), nullptr, false};
    };
    const auto one_of = [](Declaration* d) {
        const auto* const all = as<OverloadsDeclaration>(d);
        return all != nullptr ? all->functions : std::vector<Declaration*>{d};
    };
    std::vector<Expression*> given{p.expressions().integer(unit_.types.size_type(), unit_.types.size_of(type), at)};
    given.insert(given.end(), e->placement.begin(), e->placement.end());
    const Found allocate = functions(Operator::New);
    e->allocate = means.choose(one_of(allocate.declaration), nullptr, given, at);
    if (e->allocate == nullptr) return p.expressions().error(at);
    if (allocate.in != nullptr) means.check_access(*e->allocate, allocate.in, allocate.in, at);
    e->allocate->is_used = true;
    const std::vector<QualifiedType>& wanted = e->allocate->function_type()->parameters;
    for (std::size_t i = 0; i < e->placement.size(); ++i)
        e->placement[i] = i + 1 < wanted.size()
                              ? means.convert(e->placement[i], wanted[i + 1], Expressions::For::Argument)
                              : p.expressions().unprototyped(e->placement[i]);
    // What gives it back when the constructor throws: only for a new that is told nothing more.
    if (e->placement.empty() && e->value != nullptr && element->is_class()) {
        const std::vector<FunctionDeclaration*> release = functions_of(functions(Operator::Delete).declaration);
        // (before Visual C++ 4.0 the memory is not given back when the constructor throws)
        if (!release.empty() && unit_.target.version >= 1000) e->release = release.front();
        if (e->release != nullptr && unit_.target.exceptions) e->release->is_used = true;
    }
    QualifiedType to = type;
    if (const auto* const memory = as<PointerType>(e->allocate->function_type()->result.type);
        memory != nullptr && to.qualifiers.distance == Distance::Default)
        to.qualifiers.distance = memory->to.qualifiers.distance;
    e->type = unit_.types.pointer_to(to);
    return e;
}

Expression* Cplusplus::read_delete(Parser& p, bool is_global) {
    const Position at = p.take().at;
    auto* const e = p.make<DeleteExpression>(at);
    e->type = unit_.types.basic(TypeKind::Void);
    e->is_global = is_global;
    if (p.accept(Mark::LeftBracket)) {
        if (!p.at(Mark::RightBracket)) p.parse_expression(); // (delete [n] p, of old)
        p.expect(Mark::RightBracket);
        e->is_array = true;
    }
    Semantics& means = this->means(p);
    e->pointer = p.expressions().value(means.built_in_operand(p.parse_cast()));
    if (is_error(e->pointer)) return e->pointer;
    const auto* const pointer = as<PointerType>(e->pointer->type.type);
    if (pointer == nullptr) return wrong(p, at, 2541, "'delete' : cannot delete objects that are not pointers");
    const ClassDeclaration* const c = class_of(pointer->to);
    if (c != nullptr) {
        complete(p, *c);
        if (!c->is_defined)
            unit_.diagnostics.warning(at, 4150, 2,
                                      "deletion of pointer to undefined class '" + text_of_class(*c) +
                                          "'; no destructor called");
        else
            uses_destructor(p, pointer->to, at);
        if (c->is_defined) e->destructor = destructor_of(*c);
        // (with the destructor goes the memory: it would be given back as far memory)
        if (e->destructor != nullptr && !is_trivial(*e->destructor) && means.makes_far(*e->destructor, pointer->to))
            unit_.diagnostics.error(
                at, 2668, "'" + text_of_class(*c) + "::~" + *c->name + "' : ambiguous call to overloaded function");
    }
    const Name name = operator_name(unit_.arena, Operator::Delete);
    Found found{unit_.file_scope->find(name), nullptr, false};
    if (c != nullptr && c->is_defined && !is_global && !e->is_array)
        if (const FoundMember m = find_member(*c, name); m.declaration != nullptr)
            found = {m.declaration, m.in, m.is_ambiguous};
    const std::vector<FunctionDeclaration*> functions = functions_of(found.declaration);
    for (FunctionDeclaration* f : functions) {
        // (of several the one that takes such a pointer: near or far)
        const auto* const taken =
            f->function_type()->parameters.empty() ? nullptr : as<PointerType>(f->function_type()->parameters[0].type);
        const bool fits = taken != nullptr && unit_.target.of_data(taken->to.qualifiers.distance) ==
                                                  unit_.target.of_data(pointer->to.qualifiers.distance);
        if (e->release == nullptr || fits) e->release = f;
    }
    if (e->release != nullptr) {
        e->release->is_used = true;
        if (found.in != nullptr) means.check_access(*e->release, found.in, c, at);
    }
    return e;
}

// ---- operators

Expression* Cplusplus::member(Parser& p, Expression* object, bool through_pointer) {
    if (is_error(object)) {
        if (p.at(Mark::Tilde) || p.at(Word::Operator)) p.take();
        read_qualifier(p);
        if (p.at_name()) p.take();
        return object;
    }
    const Position at = p.peek().at;
    Semantics& means = this->means(p);
    if (through_pointer) {
        // (an object with an operator -> of its own is asked until it gives a pointer)
        for (int i = 0; object->type->is_class() && i < 32; ++i) {
            Expression* const next = means.operation(Operator::Arrow, {object}, at);
            if (next == nullptr)
                return wrong(p, at, 2819,
                             "type '" + text_of(object->type) + "' does not have an overloaded member 'operator ->'");
            if (is_error(next)) return next;
            object = next;
        }
        object = p.expressions().value(object);
        const auto* const pointer = as<PointerType>(object->type.type);
        if (pointer == nullptr || !pointer->to->is_class()) {
            if (p.at(Mark::Tilde)) { // p->~T() of a number: nothing
                while (!p.at(Mark::LeftParenthesis) && !p.peek().is_end()) p.take();
                p.skip_brackets();
                return p.expressions().cast(unit_.types.basic(TypeKind::Void), object, at);
            }
            return nullptr;
        }
        object = p.expressions().unary(UnaryOperator::Dereference, object, at);
    } else if (!object->type->is_class()) {
        return nullptr;
    }
    const ClassDeclaration* const c = class_of(object->type);
    complete(p, *c);
    if (!c->is_defined) {
        if (p.at_name()) p.take();
        return wrong(p, at, 2027, "use of undefined type '" + text_of_class(*c) + "'");
    }
    const Qualifier q = read_qualifier(p);
    if (q.is_wrong) return p.expressions().error(at);
    Declarator d;
    if (p.accept(Mark::Tilde)) {
        if (p.at_name()) p.take();
        d.name = destructor_name(unit_.arena);
        if (destructor_of(*c) == nullptr) { // (it has none: only the object is worked out)
            p.expect(Mark::LeftParenthesis);
            p.expect(Mark::RightParenthesis);
            return p.expressions().cast(unit_.types.basic(TypeKind::Void),
                                        p.expressions().unary(UnaryOperator::AddressOf, means.as_object(object), at),
                                        at);
        }
    } else if (p.at(Word::Operator)) {
        read_operator(p, d);
    } else if (p.at_name()) {
        d.name = p.take().text;
    } else {
        p.syntax_error();
        return p.expressions().error(at);
    }
    Found found = q.is_there ? look_in(q, d.name) : find_here(c->members, d.name);
    if (found.declaration == nullptr || (found.in == nullptr && !q.is_there))
        return wrong(p, at, 2039, "'" + *d.name + "' : is not a member of '" + text_of_class(*c) + "'");
    if (found.is_ambiguous)
        return wrong(p, at, 2385, "'" + *d.name + "' : is ambiguous in '" + text_of_class(*c) + "'");
    if (found.in != nullptr && found.in != c && !is_base(*found.in, *c))
        return wrong(p, at, 2039, "'" + *d.name + "' : is not a member of '" + text_of_class(*c) + "'");
    const DeclarationKind kind = found.declaration->kind;
    if (!ValueDeclaration::is(kind) && kind != DeclarationKind::Enumerator && kind != DeclarationKind::Overloads && kind != DeclarationKind::Template) {
        // p->C::C(...)
        if (q.of != nullptr && found.declaration == q.of && p.accept(Mark::LeftParenthesis)) {
            std::vector<Expression*> arguments = p.parse_arguments();
            for (Expression* const a : arguments)
                if (is_error(a)) return a;
            if (q.of != c) object = means.to_base(object, *q.of);
            return means.construct_again(object, std::move(arguments), at);
        }
        return wrong(p, at, through_pointer ? 2273 : 2274,
                     "'" + *d.name + "' : illegal as right side of '" + (through_pointer ? "->" : ".") + "' operator");
    }
    if (d.special == SpecialMember::Conversion) {
        for (FunctionDeclaration* f : functions_of(found.declaration))
            if (means.same(f->function_type()->result, d.converts_to))
                return means.member(object, f, found.in, at, q.is_there);
    }
    return means.member(object, found.declaration, found.in, at, q.is_there);
}

Expression* Cplusplus::member_of_pointer(Parser& p, Expression* object, Expression* pointer, bool through_pointer,
                                         Position at) {
    if (is_error(object)) return object;
    if (is_error(pointer)) return pointer;
    Semantics& means = this->means(p);
    if (through_pointer && object->type->is_class()) {
        if (Expression* const e = means.operation(Operator::ArrowStar, {object, pointer}, at)) return e;
        return wrong(p, at, 2647, "'->*' : cannot dereference a '" + text_of(object->type) + "'");
    }
    if (through_pointer) object = p.expressions().unary(UnaryOperator::Dereference, object, at);
    object = means.as_object(object);
    pointer = p.expressions().value(pointer);
    if (is_error(object) || is_error(pointer)) return p.expressions().error(at);
    const auto* const type = as<MemberPointerType>(pointer->type.type);
    const ClassDeclaration* const c = class_of(object->type);
    const ClassDeclaration* const of = type != nullptr ? class_of(type->of) : nullptr;
    if (of == nullptr || c == nullptr || (c != of && !is_base(*of, *c)))
        return wrong(p, at, 2647,
                     "'.*' : cannot dereference a '" + text_of(pointer->type) + "' on a '" + text_of(object->type) +
                         "'");
    if (c != of) object = means.to_base(object, *of);
    auto* const e = p.make<MemberOfPointerExpression>(at);
    e->object = object;
    e->pointer = pointer;
    e->type = type->to;
    e->is_lvalue = !type->to->is_function();
    if (e->is_lvalue) {
        Qualifiers& q = e->type.qualifiers;
        q.is_const |= object->type.qualifiers.is_const;
        q.is_volatile |= object->type.qualifiers.is_volatile;
        q.distance = object->type.qualifiers.distance;
        q.based = object->type.qualifiers.based;
        if (const auto* const r = as<ReferenceType>(e->type.type)) e->type = r->to;
    }
    return e;
}

Expression* Cplusplus::call(Parser& p, Expression* function, std::vector<Expression*>& arguments, Position at) {
    if (is_error(function)) return function;
    for (Expression* const a : arguments)
        if (is_error(a)) return a;
    Semantics& means = this->means(p);
    const auto chosen = [&](std::span<Declaration* const> functions, Expression* object,
                            const std::vector<TemplateArgument*>* given, bool is_direct) -> Expression* {
        FunctionDeclaration* const f = means.choose(functions, object, arguments, at, given);
        if (f == nullptr) return p.expressions().error(at);
        // (of a single function without an object the name was looked at when it was read)
        if (f->of != nullptr && function->kind != ExpressionKind::Reference)
            means.check_access(*f, f->of, object != nullptr ? class_of(object->type) : nullptr, at);
        return means.call(f, object, std::move(arguments), at, is_direct);
    };
    if (auto* const o = as<OverloadedExpression>(function))
        return chosen(o->functions->functions, o->object, o->has_arguments ? &o->arguments : nullptr,
                      means.is_direct(o));
    if (auto* const m = as<MemberExpression>(function); m != nullptr && m->member->kind == DeclarationKind::Function) {
        Declaration* const one[]{m->member};
        return chosen(one, m->object, nullptr, m->is_qualified);
    }
    if (auto* const r = as<ReferenceExpression>(function);
        r != nullptr && r->declaration->kind == DeclarationKind::Function) {
        Declaration* const one[]{r->declaration};
        const bool in_place = r->in_place;
        Expression* const made = chosen(one, nullptr, nullptr, false);
        if (auto* const c = as<CallExpression>(made))
            if (auto* const f = as<ReferenceExpression>(c->function)) f->in_place = in_place;
        return made;
    }
    if (auto* const m = as<MemberOfPointerExpression>(function); m != nullptr && m->type->is_function())
        return means.call_member_pointer(m, std::move(arguments), at);
    if (function->kind == ExpressionKind::PointerToMember)
        return wrong(p, at, 2352, "illegal call of nonstatic member function");
    if (function->type->is_class()) {
        std::vector<Expression*> all{function};
        all.insert(all.end(), arguments.begin(), arguments.end());
        if (Expression* const e = means.operation(Operator::Call, std::move(all), at)) return e;
        return wrong(p, at, 2064, "term does not evaluate to a function");
    }
    return means.call_pointer(function, std::move(arguments), at);
}

Expression* Cplusplus::index(Parser& p, Expression* object, Expression* index, Position at) {
    if (is_error(object)) return object;
    if (is_error(index)) return index;
    if (!object->type->is_class() && !index->type->is_class()) return nullptr;
    Semantics& means = this->means(p);
    if (object->type->is_class())
        if (Expression* const e = means.operation(Operator::Index, {object, index}, at)) return e;
    return p.expressions().index(means.built_in_operand(object, object->type->is_class() && index->type->is_pointer() ? Semantics::Takes::Integer : Semantics::Takes::Address),
                                 means.built_in_operand(index, Semantics::Takes::Integer), at);
}

Expression* Cplusplus::unary(Parser& p, UnaryOperator op, Expression* operand, Position at) {
    if (is_error(operand)) return operand;
    Semantics& means = this->means(p);
    Expressions& make = p.expressions();
    const bool is_object = operand->type->is_class();
    const auto overloaded = [&](Operator o, bool behind = false) -> Expression* {
        std::vector<Expression*> operands{operand};
        if (behind) operands.push_back(make.integer(unit_.types.basic(TypeKind::Int), 0, at));
        return means.operation(o, std::move(operands), at);
    };
    Expression* e = nullptr;
    switch (op) {
    case UnaryOperator::AddressOf: {
        if (operand->kind == ExpressionKind::Overloaded || operand->kind == ExpressionKind::PointerToMember)
            return operand;
        // &A::m in a member function: a pointer to the member, unless it is &(A::m)
        const auto* const m = as<MemberExpression>(operand);
        const bool is_function = m != nullptr && m->type->is_function();
        if (m != nullptr && !operand->in_parentheses && qualified_.contains(operand)) {
            const ClassDeclaration* const of = is_function ? static_cast<const FunctionDeclaration*>(m->member)->of
                                                           : static_cast<const FieldDeclaration*>(m->member)->of;
            return means.member(nullptr, m->member, of, at, true);
        }
        if (is_function) return wrong(p, at, 2276, "'&' : illegal operation on bound member function expression");
        if (is_object) e = overloaded(Operator::Ampersand);
        if (e != nullptr) return e;
        return make.unary(op, is_object ? means.as_object(operand) : means.as_lvalue(operand), at);
    }
    case UnaryOperator::Dereference: e = overloaded(Operator::Star); break;
    case UnaryOperator::Plus: e = overloaded(Operator::Plus); break;
    case UnaryOperator::Minus: e = overloaded(Operator::Minus); break;
    case UnaryOperator::Complement: e = overloaded(Operator::Tilde); break;
    case UnaryOperator::Not:
        e = overloaded(Operator::Not);
        return e != nullptr ? e : make.unary(op, means.test(operand, Semantics::Takes::Any), at);
    case UnaryOperator::PreIncrement: e = overloaded(Operator::Increment); break;
    case UnaryOperator::PreDecrement: e = overloaded(Operator::Decrement); break;
    case UnaryOperator::PostIncrement: e = overloaded(Operator::Increment, true); break;
    case UnaryOperator::PostDecrement: e = overloaded(Operator::Decrement, true); break;
    }
    if (e == nullptr && is_object && (op == UnaryOperator::PostIncrement || op == UnaryOperator::PostDecrement)) {
        const bool adds = op == UnaryOperator::PostIncrement;
        e = overloaded(adds ? Operator::Increment : Operator::Decrement);
        if (e != nullptr && !is_error(e))
            unit_.diagnostics.warning(at, adds ? 4620 : 4621, 1,
                                      std::string("no postfix form of 'operator ") + (adds ? "++" : "--") +
                                          "' found for type '" + text_of(operand->type) + "', using prefix form");
    }
    if (e != nullptr) return e;
    if (op >= UnaryOperator::PreIncrement) {
        if (is_object)
            return wrong(p, at, 2675,
                         "unary operator : '" + text_of(operand->type) + "' does not define this operator");
        return make.unary(op, means.as_lvalue(operand), at);
    }
    return is_object ? make.unary(op, means.built_in_operand(operand, op == UnaryOperator::Dereference ? Semantics::Takes::Address : Semantics::Takes::Number), at) : nullptr;
}

Expression* Cplusplus::binary(Parser& p, BinaryOperator op, Expression* left, Expression* right, Position at) {
    if (is_error(left)) return left;
    if (is_error(right)) return right;
    Semantics& means = this->means(p);
    Expressions& make = p.expressions();
    if (Expression* const e = means.operation(operator_of(op), {left, right}, at)) return e;
    const bool has_object = left->type->is_class() || right->type->is_class();
    if (op == BinaryOperator::Comma) {
        if (!has_object && !right->is_lvalue) return nullptr;
        auto* const both = p.make<BinaryExpression>(at);
        both->op = op;
        both->left = left;
        both->right = right;
        both->type = right->type;
        both->is_lvalue = right->is_lvalue;
        return both;
    }
    if (op == BinaryOperator::LogicalAnd || op == BinaryOperator::LogicalOr)
        return has_object ? make.binary(op, means.test(left, Semantics::Takes::Logical), means.test(right, Semantics::Takes::Logical), at) : nullptr;
    if (has_object) {
        Expression* const before = left;
        left = means.operand_beside(left, op, right, true);
        right = means.operand_beside(right, op, before, false);
        if (is_error(left)) return left;
        if (is_error(right)) return right;
        if (left->type->is_class() || right->type->is_class())
            return wrong(p, at, 2676,
                         "binary operator : '" + text_of((left->type->is_class() ? left : right)->type) +
                             "' does not define this operator or a conversion to a type acceptable to it");
        return binary_of_c(p, op, left, right, at);
    }
    return binary_of_c(p, op, left, right, at);
}

// What C's rules do not know: pointers to members, and pointers to classes one of which is a base of the other.
Expression* Cplusplus::binary_of_c(Parser& p, BinaryOperator op, Expression* left, Expression* right, Position at) {
    Semantics& means = this->means(p);
    Expressions& make = p.expressions();
    const bool compares = op >= BinaryOperator::Less && op <= BinaryOperator::NotEqual;
    const bool of_members = left->type->kind == TypeKind::MemberPointer ||
                            right->type->kind == TypeKind::MemberPointer || left->kind == ExpressionKind::Overloaded ||
                            right->kind == ExpressionKind::Overloaded;
    if (of_members && (op == BinaryOperator::Equal || op == BinaryOperator::NotEqual)) {
        const Type* to = left->type->kind == TypeKind::MemberPointer || right->kind == ExpressionKind::Overloaded
                             ? left->type.type
                             : right->type.type;
        if (left->type->kind == TypeKind::MemberPointer && right->type->kind == TypeKind::MemberPointer &&
            !means.way(right, to).is_possible())
            to = right->type.type;
        left = means.convert(left, to, Expressions::For::Argument);
        right = means.convert(right, to, Expressions::For::Argument);
        if (is_error(left)) return left;
        if (is_error(right)) return right;
        if (to->is_pointer()) return make.binary(op, left, right, at);
        auto* const e = p.make<BinaryExpression>(at);
        e->op = op;
        e->left = left;
        e->right = right;
        e->type = unit_.types.basic(TypeKind::Int);
        return e;
    }
    if (compares || op == BinaryOperator::Subtract) {
        left = make.value(left);
        right = make.value(right);
        const auto *const a = as<PointerType>(left->type.type), *const b = as<PointerType>(right->type.type);
        const ClassDeclaration *const x = a != nullptr ? class_of(a->to) : nullptr, *const y = b != nullptr
                                                                                                   ? class_of(b->to)
                                                                                                   : nullptr;
        if (x != nullptr && y != nullptr && x != y) {
            if (is_base(*x, *y))
                right = means.to_base(right, *x);
            else if (is_base(*y, *x))
                left = means.to_base(left, *y);
            if (is_error(left)) return left;
            if (is_error(right)) return right;
        }
    }
    return make.binary(op, left, right, at);
}

Expression* Cplusplus::assign(Parser& p, std::optional<BinaryOperator> op, Expression* to, Expression* value,
                              Position at) {
    if (is_error(to)) return to;
    if (is_error(value)) return value;
    Semantics& means = this->means(p);
    if (Expression* const e = means.operation(op ? assigning(*op) : Operator::Assign, {to, value}, at)) return e;
    to = means.as_lvalue(to);
    if (to->type->is_class())
        return wrong(p, at, 2679,
                     "binary '=' : no operator defined which takes a right-hand operand of type '" +
                         text_of(value->type) + "'");
    if (op) return p.expressions().assign_with(*op, to, means.built_in_operand(value, Semantics::Takes::Number), at);
    value = means.convert(value, to->type.type, Expressions::For::Assignment);
    return is_error(value) ? value : p.expressions().assign(to, value, at);
}

Expression* Cplusplus::conditional(Parser& p, Expression* test, Expression* then, Expression* otherwise, Position at) {
    Semantics& means = this->means(p);
    test = means.test(test, Semantics::Takes::Condition);
    for (const Expression* const e : {test, then, otherwise})
        if (is_error(e)) return p.expressions().error(at);
    const auto made = [&](QualifiedType type, Expression* a, Expression* b) {
        auto* const e = p.make<ConditionalExpression>(at);
        e->test = test;
        e->then = a;
        e->otherwise = b;
        e->type = type;
        return e;
    };
    // (a throw has the other's type)
    if (then->kind == ExpressionKind::Throw || otherwise->kind == ExpressionKind::Throw) {
        Expression*& other = then->kind == ExpressionKind::Throw ? otherwise : then;
        if (!other->type->is_void())
            other = other->type->is_class() ? means.convert(other, other->type.type, Expressions::For::Initializer)
                                            : p.expressions().value(other);
        return made(other->type.type, then, otherwise);
    }
    if (then->type->is_class() || otherwise->type->is_class()) {
        const ClassDeclaration *const a = class_of(then->type), *const b = class_of(otherwise->type);
        if (a == b && then->is_lvalue && otherwise->is_lvalue) { // the place of one of them
            Expression* const x = p.expressions().unary(UnaryOperator::AddressOf, then, at);
            Expression* const y = p.expressions().unary(UnaryOperator::AddressOf, otherwise, at);
            QualifiedType both = then->type;
            both.qualifiers.is_const |= otherwise->type.qualifiers.is_const;
            both.qualifiers.is_volatile |= otherwise->type.qualifiers.is_volatile;
            const Type* const pointer = unit_.types.pointer_to(both);
            return p.expressions().unary(UnaryOperator::Dereference,
                                         made(pointer, means.convert(x, pointer, Expressions::For::Argument),
                                              means.convert(y, pointer, Expressions::For::Argument)),
                                         at);
        }
        const bool to_first = a != nullptr && means.way(otherwise, then->type.type).is_possible();
        const bool to_second = b != nullptr && means.way(then, otherwise->type.type).is_possible();
        if (a != b && to_first == to_second && a != nullptr && b != nullptr)
            return wrong(p, at, 2446,
                         "':' : no conversion between '" + text_of(then->type) + "' and '" + text_of(otherwise->type) +
                             "'");
        const Type* type = to_first       ? then->type.type
                           : to_second    ? otherwise->type.type
                           : a == nullptr ? then->type.type
                                          : otherwise->type.type;
        if (!type->is_class())
            return p.expressions().conditional(test, means.built_in_operand(then), means.built_in_operand(otherwise),
                                               at);
        then = means.convert(then, type, Expressions::For::Initializer);
        otherwise = means.convert(otherwise, type, Expressions::For::Initializer);
        if (is_error(then) || is_error(otherwise)) return p.expressions().error(at);
        return made(type, then, otherwise);
    }
    const bool of_members =
        then->type->kind == TypeKind::MemberPointer || otherwise->type->kind == TypeKind::MemberPointer;
    then = p.expressions().value(then);
    otherwise = p.expressions().value(otherwise);
    if (of_members) {
        const Type* const type = then->type->kind == TypeKind::MemberPointer ? then->type.type : otherwise->type.type;
        return made(type, means.convert(then, type, Expressions::For::Argument),
                    means.convert(otherwise, type, Expressions::For::Argument));
    }
    if (then->type->kind == TypeKind::Enum && then->type.type == otherwise->type.type)
        return made(then->type.type, then, otherwise);
    const auto *const a = as<PointerType>(then->type.type), *const b = as<PointerType>(otherwise->type.type);
    const ClassDeclaration *const x = a != nullptr ? class_of(a->to) : nullptr, *const y = b != nullptr
                                                                                               ? class_of(b->to)
                                                                                               : nullptr;
    if (x != nullptr && y != nullptr && x != y) {
        if (is_base(*x, *y))
            otherwise = means.convert(otherwise, then->type, Expressions::For::Argument);
        else if (is_base(*y, *x))
            then = means.convert(then, otherwise->type, Expressions::For::Argument);
    }
    return p.expressions().conditional(test, then, otherwise, at);
}

Expression* Cplusplus::cast(Parser& p, QualifiedType to, Expression* e, Position at) {
    return means(p).cast(to, e, at);
}
Expression* Cplusplus::convert(Parser& p, Expression* e, QualifiedType to, Expressions::For why) {
    // In the list of a static variable an address stands for a number of the type it leads to, and the other way round.
    if (why == Expressions::For::Initializer && in_static_list_ && !is_error(e) && !e->type->is_class()) {
        Expression* const value = p.expressions().value(e);
        const auto *const from = as<PointerType>(value->type.type), *const wanted = as<PointerType>(to.type);
        const auto one = [&](const PointerType& pointer, const Type* number) {
            const Type* to_what = pointer.to.type;
            while (const auto* const a = as<ArrayType>(to_what)) to_what = a->element.type;
            return to_what == number && number->is_integer() && number->kind != TypeKind::Enum;
        };
        if ((from != nullptr) != (wanted != nullptr) && value->type->is_scalar() && to->is_scalar() &&
            !means(p).is_null(value)) {
            if (from != nullptr ? one(*from, to.type) : one(*wanted, value->type.type))
                return p.expressions().cast(to, value, e->at);
            return wrong(p, e->at, 2230, "'initializing' : indirection to different types");
        }
    }
    return means(p).convert(e, to, why);
}
Expression* Cplusplus::test(Parser& p, Expression* e) {
    return means(p).built_in_operand(e, Semantics::Takes::Condition);
}
Expression* Cplusplus::switched(Parser& p, Expression* e) {
    return means(p).built_in_operand(e, Semantics::Takes::Switched);
}

Expression* Cplusplus::full(Parser& p, Expression* e) {
    if (e == nullptr || is_error(e)) return e;
    std::vector<TemporaryExpression*> made;
    const std::function<void(Expression*&)> look = [&](Expression*& part) {
        if (part->kind == ExpressionKind::WithTemporaries) return; // (whole already)
        for_each_part(*part, look);
        if (auto* const t = as<TemporaryExpression>(part)) made.push_back(t);
    };
    look(e);
    if (made.empty()) return e;
    auto* const whole = p.make<WithTemporariesExpression>(e->at);
    whole->value = e;
    whole->type = e->type;
    whole->is_lvalue = e->is_lvalue;
    whole->temporaries = std::move(made);
    return whole;
}

} // namespace cb::build::front::cplusplus
