// The names of C++: scopes, classes and namespaces, A::b, and which name is a type (see cplusplus.hpp).
#include <algorithm>
#include <array>
#include <utility>

#include "build/front/cplusplus/cplusplus.hpp"

namespace cb::build::front::cplusplus {

namespace {

Declaration* led_to(Declaration* d) {
    while (d != nullptr) {
        if (auto* const u = as<UsingDeclaration>(d))
            d = u->target;
        else if (auto* const a = as<NamespaceAliasDeclaration>(d))
            d = a->of;
        else
            break;
    }
    return d;
}

bool is_type(const Declaration* d) {
    if (const auto* const t = as<TemplateParameterDeclaration>(d)) return t->is_type;
    return d != nullptr && (d->kind == DeclarationKind::Typedef || d->kind == DeclarationKind::Class ||
                            d->kind == DeclarationKind::Enum);
}

// What a name before a < stands for. (In a class that was made of a template, the template's name is the class: List,
// and List<T> all the same.)
TemplateDeclaration* template_named(Declaration* d) {
    if (auto* const c = as<ClassDeclaration>(d)) return c->made_from;
    return as<TemplateDeclaration>(d);
}

bool is_class_template(Declaration* d) {
    const auto* const t = template_named(d);
    return t != nullptr && t->pattern != nullptr && t->pattern->kind == DeclarationKind::Class;
}

ClassDeclaration* class_named(Declaration* d) {
    if (auto* const c = as<ClassDeclaration>(d)) return c;
    const auto* const t = as<TypedefDeclaration>(d);
    return t != nullptr ? class_of(t->type) : nullptr;
}

} // namespace

Semantics& Cplusplus::means(Parser& p) {
    if (semantics_ == nullptr) {
        semantics_ = std::make_unique<Semantics>(unit_, p.expressions());
        semantics_->set_parser(&p);
        declare_new_and_delete(p);
        semantics_->complete = [this, &p](const ClassDeclaration& c) { complete(p, c); };
        semantics_->make_from_template = [this, &p](TemplateDeclaration& t, const std::vector<Expression*>& arguments,
                                                    const std::vector<TemplateArgument*>* given) {
            return make_function(p, t, arguments, given);
        };
        semantics_->functions_in_sight = [this, &p](Name name) {
            // (a member does not hide an operator outside)
            for (Scope* s = p.scope(); s != nullptr; s = s->outer()) {
                if (s->kind() == ScopeKind::Class) continue;
                Declaration* const d = find_here(s, name).declaration;
                if (d != nullptr) return std::vector<Declaration*>{d};
            }
            return std::vector<Declaration*>{};
        };
    }
    return *semantics_;
}

const ClassDeclaration* Cplusplus::class_read(const Parser& p) {
    return p.scope()->kind() == ScopeKind::Class ? as<ClassDeclaration>(p.scope()->owner()) : nullptr;
}

Scope* Cplusplus::around(const Parser& p) const {
    for (Scope* s = p.scope(); s != nullptr; s = s->outer())
        if (s->kind() == ScopeKind::Namespace || s->kind() == ScopeKind::File) return s;
    return unit_.file_scope;
}

Cplusplus::Found Cplusplus::find_here(Scope* scope, Name name) const {
    if (scope->kind() == ScopeKind::Class) {
        if (auto* const c = as<ClassDeclaration>(scope->owner())) {
            const FoundMember m = find_member(*c, name);
            if (m.declaration != nullptr) return {led_to(m.declaration), m.in, m.is_ambiguous};
            if (name == c->name) return {c, nullptr, false};
            return {};
        }
    }
    if (Declaration* const d = scope->find(name)) return {led_to(d), nullptr, false};
    for (const NamespaceDeclaration* n : scope->used())
        if (n->members != scope)
            if (const Found f = find_here(n->members, name); f.declaration != nullptr) return f;
    return {};
}

Declaration* Cplusplus::find_tag_here(Scope* scope, Name name) const {
    if (Declaration* const d = scope->find_tag(name)) return d;
    const auto* const c = scope->kind() == ScopeKind::Class ? as<ClassDeclaration>(scope->owner()) : nullptr;
    if (c == nullptr) return nullptr;
    for (const BaseClass& base : c->bases)
        if (const ClassDeclaration* const b = base.type != nullptr ? class_of({base.type, {}}) : nullptr;
            b != nullptr && b->members != nullptr)
            if (Declaration* const d = find_tag_here(b->members, name)) return d;
    return nullptr;
}

void Cplusplus::each_in_sight(const Parser& p, const std::function<bool(Scope*)>& visit) const {
    // From a class or a namespace up to where all is in sight.
    const auto from = [&](Scope* s) {
        for (; s != nullptr && s->kind() != ScopeKind::File; s = s->outer())
            if (visit(s)) return true;
        return false;
    };
    for (Scope* s = p.scope(); s != nullptr; s = s->outer()) {
        if (declared_in_ != nullptr && s == declared_from_ && from(declared_in_)) return;
        if (visit(s)) return;
        const auto* const function = s->kind() == ScopeKind::Function ? as<FunctionDeclaration>(s->owner()) : nullptr;
        if (function != nullptr && from(function->of != nullptr ? function->of->members : function->scope)) return;
    }
}

Cplusplus::Found Cplusplus::look_up(const Parser& p, Name name) const {
    Found found;
    each_in_sight(p, [&](Scope* s) {
        found = find_here(s, name);
        return found.declaration != nullptr;
    });
    return found;
}

Declaration* Cplusplus::find(const Parser& p, Name name) {
    return look_up(p, name).declaration;
}

Declaration* Cplusplus::find_tag(const Parser& p, Name name) {
    Declaration* found = nullptr;
    each_in_sight(p, [&](Scope* s) {
        found = find_tag_here(s, name);
        return found != nullptr;
    });
    return found;
}

Scope* Cplusplus::scope_of_tag(Parser& p) {
    return p.at(Mark::Scope) || leads_on(p, 0) ? read_qualifier(p).scope : nullptr;
}

Cplusplus::Found Cplusplus::look_in(const Qualifier& q, Name name) const {
    return q.scope != nullptr ? find_here(q.scope, name) : Found{};
}

std::size_t Cplusplus::behind_own_name(const Parser& p, std::size_t ahead, const ClassDeclaration* c) {
    if (c == nullptr || !p.at_name(ahead) || p.peek(ahead).text != c->name) return 0;
    std::size_t next = ahead + 1;
    if (c->made_from != nullptr && p.peek(next).is(Mark::Less)) {
        int depth = 0;
        do {
            const Token& t = p.peek(next++);
            if (t.is_end() || t.is(Mark::Semicolon) || t.is(Mark::LeftBrace)) return 0;
            if (t.is(Mark::Less) || t.is(Mark::LeftParenthesis)) ++depth;
            if (t.is(Mark::Greater) || t.is(Mark::RightParenthesis)) --depth;
        } while (depth != 0);
        if (p.peek(next + 1).is(Mark::Star)) return 0; // (a pointer to a function that gives one back)
    }
    return p.peek(next).is(Mark::LeftParenthesis) ? next : 0;
}

bool Cplusplus::leads_on(const Parser& p, std::size_t ahead) const {
    if (!p.at_name(ahead)) return false;
    if (p.peek(ahead + 1).is(Mark::Scope)) return true;
    if (!p.peek(ahead + 1).is(Mark::Less) || !is_class_template(look_up(p, p.peek(ahead).text).declaration))
        return false;
    int depth = 0;
    for (std::size_t i = ahead + 1;; ++i) {
        const Token& t = p.peek(i);
        if (t.is_end() || t.is(Mark::Semicolon) || t.is(Mark::LeftBrace)) return false;
        if (t.is(Mark::Less) || t.is(Mark::LeftParenthesis)) ++depth;
        if (t.is(Mark::Greater) || t.is(Mark::RightParenthesis)) --depth;
        if (depth == 0) return p.peek(i + 1).is(Mark::Scope);
    }
}

Cplusplus::Qualifier Cplusplus::read_qualifier(Parser& p) {
    Qualifier q;
    if (p.accept(Mark::Scope)) {
        q.is_there = true;
        q.scope = unit_.file_scope;
    }
    while (leads_on(p, 0)) {
        const Token name = p.take();
        Declaration* d = (q.is_there ? look_in(q, name.text) : look_up(p, name.text)).declaration;
        if (auto* const t = template_named(d); t != nullptr && p.accept(Mark::Less))
            d = make_class(p, *t, read_template_arguments(p), name.at);
        p.expect(Mark::Scope);
        q.is_there = true;
        q.of = nullptr;
        if (ClassDeclaration* const c = class_named(d)) {
            complete(p, *c);
            q.scope = c->members;
            q.of = c;
            if (c->members == nullptr && !p.at(Mark::Star)) {
                q.is_wrong = true;
                unit_.diagnostics.error(name.at, 2027, "use of undefined type '" + text_of_class(*c) + "'");
            }
        } else if (const Type* const hanging = d != nullptr && is_type(d) ? type_of(d).type : nullptr;
                   hanging != nullptr && hanging->is_dependent()) {
            q.scope = nullptr;
            q.hangs_on = hanging;
        } else if (auto* const n = as<NamespaceDeclaration>(d)) {
            q.scope = n->members;
        } else {
            q.scope = nullptr;
            if (!q.is_wrong)
                unit_.diagnostics.error(name.at, 2653, "'" + *name.text + "' : is not a class or namespace name");
            q.is_wrong = true;
        }
    }
    return q;
}

QualifiedType Cplusplus::type_of(Declaration* d) {
    d->is_used = true;
    if (const auto* const t = as<TypedefDeclaration>(d)) return t->type;
    if (const auto* const c = as<ClassDeclaration>(d)) return c->type;
    if (const auto* const e = as<EnumDeclaration>(d)) return e->type;
    return unit_.types.template_parameter(static_cast<const TemplateParameterDeclaration*>(d));
}

QualifiedType Cplusplus::named_type(Parser& p) {
    const std::uint32_t start = p.place();
    const bool must_be = p.accept(Word::TypeName);
    const auto none = [&]() -> QualifiedType {
        p.rewind(start);
        return {};
    };
    const Qualifier q = read_qualifier(p);
    if (q.is_wrong && p.at_name()) {
        p.take();
        return unit_.types.basic(TypeKind::Error);
    }
    if (!p.at_name()) return none();
    const Token name = p.peek();
    if (q.hangs_on != nullptr) { // T::name
        DependentType type;
        type.scope = q.hangs_on;
        type.name = p.take().text;
        return unit_.types.dependent(type);
    }
    // (a constructor's name is no type: A::A(int), and A(int) in the class)
    const ClassDeclaration* const c = q.is_there ? q.of : class_read(p);
    if (behind_own_name(p, 0, c) != 0 && (q.is_there || p.function() == nullptr || class_read(p) != nullptr))
        return none();
    Declaration* const d = (q.is_there ? look_in(q, name.text) : look_up(p, name.text)).declaration;
    if (auto* const t = template_named(d); t != nullptr && is_class_template(t) && p.peek(1).is(Mark::Less)) {
        p.take();
        p.take();
        std::vector<TemplateArgument*> arguments = read_template_arguments(p);
        const bool hangs = std::ranges::any_of(arguments, [](const TemplateArgument* a) {
            return a->type ? a->type->is_dependent() : a->value->type && a->value->type->is_dependent();
        });
        if (hangs) { // List<T> in the general form of a function's template
            DependentType type;
            type.of = t;
            type.arguments = std::move(arguments);
            return unit_.types.dependent(type);
        }
        ClassDeclaration* const made = make_class(p, *t, std::move(arguments), name.at);
        if (made == nullptr) return unit_.types.basic(TypeKind::Error);
        // (where an object is made or measured it has to be whole; a pointer to it can wait)
        const bool is_needed = p.at(Mark::RightParenthesis) || (p.function() != nullptr && class_read(p) == nullptr &&
                                                                !p.at(Mark::Star) && !p.at(Mark::Ampersand));
        if (is_needed) complete(p, *made);
        return made->type;
    }
    if (is_type(d)) {
        p.take();
        return type_of(d);
    }
    if (must_be) {
        unit_.diagnostics.error(name.at, 2065, "'" + *name.text + "' : is not a type");
        p.take();
        return unit_.types.basic(TypeKind::Error);
    }
    return none();
}

// (T(5) + 1) is no cast, and T x(T(5)); declares no function: what is behind T( cannot stand in a type.
namespace {

// A word that stands in a declarator and begins no expression: void (_cdecl *)(int)
bool is_modifier(Word w) {
    switch (w) {
    case Word::Near:
    case Word::Far:
    case Word::Huge:
    case Word::Const:
    case Word::Volatile:
    case Word::Unaligned:
    case Word::Based:
    case Word::Cdecl:
    case Word::Pascal:
    case Word::Fastcall:
    case Word::Stdcall:
    case Word::Interrupt:
    case Word::Export:
    case Word::LoadDs:
    case Word::SaveRegs:
    case Word::Declspec: return true;
    default: return false;
    }
}

} // namespace

bool Cplusplus::makes_object(const Parser& p, std::size_t ahead) const {
    if (!p.peek(ahead).is(Mark::LeftParenthesis)) return false;
    const Token& next = p.peek(ahead + 1);
    if (next.is(Mark::RightParenthesis) || next.is(Mark::Ellipsis) || p.starts_type(ahead + 1) ||
        is_modifier(p.word(ahead + 1)))
        return false;
    if (next.is(Mark::Star) || next.is(Mark::Ampersand) || next.is(Mark::LeftParenthesis) ||
        (next.kind == TokenKind::Name && leads_on(p, ahead + 1))) { // T (*)(int), T (A::*)(int), but T(*p) + 1
        int depth = 0;
        std::size_t at = ahead;
        do {
            if (p.peek(at).is_end()) return false;
            if (p.peek(at).is(Mark::LeftParenthesis)) ++depth;
            if (p.peek(at).is(Mark::RightParenthesis)) --depth;
            ++at;
        } while (depth > 0);
        const Token& behind = p.peek(at);
        return !behind.is(Mark::LeftParenthesis) && !behind.is(Mark::LeftBracket);
    }
    // (T(x)) says nothing new of x: a type only where a parameter could be declared
    if (p.at_name(ahead + 1) && p.peek(ahead + 2).is(Mark::RightParenthesis))
        return !p.peek(ahead + 3).is(Mark::RightParenthesis) && !p.peek(ahead + 3).is(Mark::Comma);
    return true;
}

bool Cplusplus::starts_type(const Parser& p, std::size_t ahead) const {
    const bool is_global = p.peek(ahead).is(Mark::Scope);
    if (!is_global && !p.at_name(ahead)) return false;
    if (!is_global && !leads_on(p, ahead)) {
        const Name name = p.peek(ahead).text;
        const ClassDeclaration* const c = ahead == 0 ? class_read(p) : nullptr;
        if (behind_own_name(p, 0, c) != 0) return false;
        Declaration* const d = look_up(p, name).declaration;
        if (is_type(d)) return ahead != 1 || !p.at(Mark::LeftParenthesis) || !makes_object(p, ahead + 1);
        return is_class_template(d) && p.peek(ahead + 1).is(Mark::Less);
    }
    // What a longer name is shows when it is read: nothing of that is kept.
    auto& parser = const_cast<Parser&>(p);
    auto& self = const_cast<Cplusplus&>(*this);
    const Diagnostics::Silence silence(unit_.diagnostics);
    const std::uint32_t start = parser.place();
    for (std::size_t i = 0; i < ahead; ++i) parser.take();
    const bool is_one = static_cast<bool>(self.named_type(parser));
    parser.rewind(start);
    return is_one;
}

const Type* Cplusplus::member_pointer_of(Parser& p) {
    if (!p.peek().is(Mark::Scope) && !leads_on(p, 0)) return nullptr;
    const std::uint32_t start = p.place();
    const Qualifier q = read_qualifier(p);
    if (!p.at(Mark::Star) || (q.of == nullptr && !q.is_wrong)) {
        p.rewind(start);
        return nullptr;
    }
    p.take();
    if (q.of == nullptr) return unit_.types.basic(TypeKind::Error);
    if (q.of->inheritance == Inheritance::Unspecified && !q.of->inheritance_is_fixed && !q.of->is_defined &&
        !q.of->is_being_defined && unit_.types.member_pointers() == MemberPointers::OfClass) {
        // (Visual C++ 4.0 takes it, and says so where it needs the size)
        const std::string text =
            "basis class '" + text_of_class(*q.of) + "' for pointer to member has not been defined";
        if (unit_.target.version < 1000)
            unit_.diagnostics.error(p.peek().at, 2644, text);
        else
            unit_.diagnostics.warning(p.peek().at, 4000, 4, text);
    }
    return q.of->type;
}

// Visual C++ 4.0 asks where it needs the size; the ones before it did when the type was written.
bool Cplusplus::has_known_form(QualifiedType type, Position at) {
    while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
    const auto* const m = as<MemberPointerType>(type.type);
    const auto* const c = m != nullptr ? as<ClassType>(m->of) : nullptr;
    if (c == nullptr) return true;
    (void)unit_.types.size_of(type); // (which settles the form with 4.0)
    if (c->declaration->inheritance != Inheritance::Unspecified || c->declaration->inheritance_is_fixed ||
        unit_.types.member_pointers() != MemberPointers::OfClass)
        return true;
    if (unit_.target.version >= 1000)
        unit_.diagnostics.error(at, 2644,
                                "basis class '" + text_of_class(*c->declaration) +
                                    "' for pointer to member has not been defined");
    return false;
}

void Cplusplus::read_operator(Parser& p, Declarator& d) {
    struct Spelled {
        Mark mark;
        Operator op;
    };
    static constexpr std::array kOperators{Spelled{Mark::Arrow, Operator::Arrow},
                                           Spelled{Mark::ArrowStar, Operator::ArrowStar},
                                           Spelled{Mark::Comma, Operator::Comma},
                                           Spelled{Mark::Plus, Operator::Plus},
                                           Spelled{Mark::Minus, Operator::Minus},
                                           Spelled{Mark::Star, Operator::Star},
                                           Spelled{Mark::Slash, Operator::Slash},
                                           Spelled{Mark::Percent, Operator::Percent},
                                           Spelled{Mark::Caret, Operator::Caret},
                                           Spelled{Mark::Ampersand, Operator::Ampersand},
                                           Spelled{Mark::Pipe, Operator::Pipe},
                                           Spelled{Mark::Tilde, Operator::Tilde},
                                           Spelled{Mark::Not, Operator::Not},
                                           Spelled{Mark::ShiftLeft, Operator::ShiftLeft},
                                           Spelled{Mark::ShiftRight, Operator::ShiftRight},
                                           Spelled{Mark::Assign, Operator::Assign},
                                           Spelled{Mark::PlusAssign, Operator::PlusAssign},
                                           Spelled{Mark::MinusAssign, Operator::MinusAssign},
                                           Spelled{Mark::StarAssign, Operator::StarAssign},
                                           Spelled{Mark::SlashAssign, Operator::SlashAssign},
                                           Spelled{Mark::PercentAssign, Operator::PercentAssign},
                                           Spelled{Mark::CaretAssign, Operator::CaretAssign},
                                           Spelled{Mark::AmpersandAssign, Operator::AmpersandAssign},
                                           Spelled{Mark::PipeAssign, Operator::PipeAssign},
                                           Spelled{Mark::ShiftLeftAssign, Operator::ShiftLeftAssign},
                                           Spelled{Mark::ShiftRightAssign, Operator::ShiftRightAssign},
                                           Spelled{Mark::Equal, Operator::Equal},
                                           Spelled{Mark::NotEqual, Operator::NotEqual},
                                           Spelled{Mark::Less, Operator::Less},
                                           Spelled{Mark::Greater, Operator::Greater},
                                           Spelled{Mark::LessEqual, Operator::LessEqual},
                                           Spelled{Mark::GreaterEqual, Operator::GreaterEqual},
                                           Spelled{Mark::AndAnd, Operator::AndAnd},
                                           Spelled{Mark::OrOr, Operator::OrOr},
                                           Spelled{Mark::Increment, Operator::Increment},
                                           Spelled{Mark::Decrement, Operator::Decrement}};
    p.take();
    d.special = SpecialMember::Operator;
    const Token t = p.peek();
    if (p.accept(Word::New)) {
        d.op = Operator::New;
    } else if (p.accept(Word::Delete)) {
        d.op = Operator::Delete;
    } else if (t.is(Mark::LeftParenthesis) && p.peek(1).is(Mark::RightParenthesis)) {
        p.take();
        p.take();
        d.op = Operator::Call;
    } else if (t.is(Mark::LeftBracket) && p.peek(1).is(Mark::RightBracket)) {
        p.take();
        p.take();
        d.op = Operator::Index;
    } else {
        for (const Spelled& s : kOperators)
            if (t.is(s.mark)) d.op = s.op;
        if (d.op != Operator::None) p.take();
    }
    if (d.op != Operator::None) {
        d.name = operator_name(unit_.arena, d.op);
        return;
    }
    // operator char const *()
    d.special = SpecialMember::Conversion;
    d.name = conversion_name(unit_.arena);
    const Specifiers s = p.parse_specifiers();
    if (!s.has_type) p.syntax_error();
    QualifiedType type = s.type;
    Modifiers m = s.modifiers;
    const auto with = [&](QualifiedType to) {
        const Modifiers more = p.parse_modifiers();
        for (const Modifiers& one : {m, more}) {
            to.qualifiers.is_const |= one.qualifiers.is_const;
            to.qualifiers.is_volatile |= one.qualifiers.is_volatile;
            if (one.qualifiers.distance != Distance::Default) to.qualifiers.distance = one.qualifiers.distance;
        }
        m = {};
        return to;
    };
    type = with(type);
    while (p.at(Mark::Star) || p.at(Mark::Ampersand)) {
        const bool is_reference = p.take().is(Mark::Ampersand);
        d.converts_to_written = true;
        type = with(is_reference ? QualifiedType(unit_.types.reference_to(type))
                                 : QualifiedType(unit_.types.pointer_to(type)));
    }
    d.converts_to = type;
}

bool Cplusplus::declarator_name(Parser& p, Declarator& d) {
    if (p.scope() == declared_from_) declared_in_ = declared_from_ = nullptr; // (int A::x, y;)
    const ClassDeclaration* c = class_read(p);
    const bool is_long = p.at(Mark::Scope) || leads_on(p, 0);
    if (is_long) {
        const Qualifier q = read_qualifier(p);
        // (a class may name itself before its own members: struct A { A::A(); })
        if (q.of == nullptr || q.of != c) {
            d.of = q.scope;
            declared_in_ = q.scope;
            declared_from_ = p.scope();
        }
        c = q.of;
    }
    if (p.at(Mark::Tilde) && c != nullptr) {
        p.take();
        const std::size_t end = behind_own_name(p, 0, c);
        if (end == 0) p.syntax_error();
        for (std::size_t i = 0; i < std::max<std::size_t>(end, p.at_name() ? 1 : 0); ++i) p.take();
        d.special = SpecialMember::Destructor;
        d.name = destructor_name(unit_.arena);
        return true;
    }
    if (p.at(Word::Operator)) {
        read_operator(p, d);
        return true;
    }
    if (!p.at_name()) return is_long;
    if (const std::size_t end = behind_own_name(p, 0, c); end != 0) {
        for (std::size_t i = 0; i < end; ++i) p.take();
        d.special = SpecialMember::Constructor;
        d.name = constructor_name(unit_.arena);
        return true;
    }
    const auto* const t =
        p.peek(1).is(Mark::Less) ? as<TemplateDeclaration>(look_up(p, p.peek().text).declaration) : nullptr;
    if (!is_long && t == nullptr) return false;
    d.name = p.take().text;
    if (t != nullptr && p.accept(Mark::Less)) d.template_arguments = read_template_arguments(p);
    return true;
}

void Cplusplus::function_suffix(Parser& p, FunctionType& type) {
    const Modifiers m = p.parse_modifiers();
    type.of_this = m.qualifiers;
    type.record_as_in_c = unit_.target.is_16() && linkage_ == Linkage::C;
    if (!p.accept(Word::Throw)) return;
    type.throws_listed = true;
    p.expect(Mark::LeftParenthesis);
    while (!p.at(Mark::RightParenthesis) && !p.peek().is_end()) {
        if (p.accept(Mark::Ellipsis))
            type.throws_listed = false;
        else
            type.throws.push_back(p.parse_type_name());
        if (!p.accept(Mark::Comma)) break;
    }
    p.expect(Mark::RightParenthesis);
}

} // namespace cb::build::front::cplusplus
