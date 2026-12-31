#include <algorithm>
#include <format>
#include <string>
#include <utility>

#include "build/front/known_value.hpp"
#include "build/front/layout.hpp"
#include "build/front/literals.hpp"
#include "build/front/mismatches.hpp"
#include "build/front/parser.hpp"
#include "build/front/placing.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front {
namespace {

void add(Attributes& to, const Attributes& more) {
    to.is_export |= more.is_export;
    to.is_import |= more.is_import;
    to.is_thread |= more.is_thread;
    to.is_naked |= more.is_naked;
    to.is_common |= more.is_common;
    to.no_return |= more.no_return;
    to.loads_ds |= more.loads_ds;
    to.saves_registers |= more.saves_registers;
    to.is_interrupt |= more.is_interrupt;
}

// The later one wins where only one can hold.
void add(Modifiers& to, const Modifiers& more) {
    Qualifiers& q = to.qualifiers;
    q.is_const |= more.qualifiers.is_const;
    q.is_volatile |= more.qualifiers.is_volatile;
    q.is_unaligned |= more.qualifiers.is_unaligned;
    if (more.qualifiers.distance != Distance::Default) q.distance = more.qualifiers.distance;
    if (more.qualifiers.based != nullptr) q.based = more.qualifiers.based;
    if (more.convention != Convention::Default) to.convention = more.convention;
    if (more.segment != nullptr) to.segment = more.segment;
    add(to.attributes, more.attributes);
    to.has_attributes |= more.has_attributes;
}

}  // namespace

bool Parser::is_type_name(const Token& t) const {
    if (t.kind != TokenKind::Name || words_.of(t) != Word::None) return false;
    const Declaration* const d = find(t.text);
    return d != nullptr && (d->kind == DeclarationKind::Typedef || d->kind == DeclarationKind::Class || d->kind == DeclarationKind::Enum || (d->kind == DeclarationKind::TemplateParameter && static_cast<const TemplateParameterDeclaration*>(d)->is_type));
}

bool Parser::starts_type(std::size_t ahead) const {
    switch (word(ahead)) {
    case Word::Auto: case Word::Register: case Word::Static: case Word::Extern: case Word::Typedef: case Word::Inline: case Word::ForceInline: case Word::Declspec:
    case Word::Const: case Word::Volatile: case Word::Unaligned:
    case Word::Void: case Word::Char: case Word::Short: case Word::Int: case Word::Long: case Word::Float: case Word::Double: case Word::Signed: case Word::Unsigned:
    case Word::Int8: case Word::Int16: case Word::Int32: case Word::Int64: case Word::Bool: case Word::SegmentType:
    case Word::Struct: case Word::Union: case Word::Class: case Word::Enum: case Word::TypeName: case Word::Packed:
        return true;
    case Word::None: return cpp_ != nullptr ? cpp_->starts_type(*this, ahead) : is_type_name(peek(ahead));
    default: return false;
    }
}

// ---- What stands before the first declarator

Specifiers Parser::parse_specifiers() {
    Specifiers s;
    s.at = peek().at;
    Qualifiers own;
    int longs = 0, shorts = 0, signs = 0, unsigns = 0;
    TypeKind base = TypeKind::Error;
    bool has_words = false, is_packed = false;
    const auto of_base = [&](TypeKind k) {
        if (base != TypeKind::Error || s.has_type) unit_.diagnostics.error(peek().at, 2628, "illegal combination of types");
        base = k;
        has_words = true;
        next();
    };
    const auto storage = [&](Storage k) {
        if (s.storage != Storage::None) unit_.diagnostics.error(peek().at, 2159, "more than one storage class specified");
        s.storage = k;
        next();
    };
    for (bool more = true; more;) {
        const Position position = peek().at;
        switch (word()) {
        case Word::Auto: storage(Storage::Auto); break;
        case Word::Register: storage(Storage::Register); break;
        case Word::Static: storage(Storage::Static); break;
        case Word::Extern: storage(Storage::Extern); break;
        case Word::Typedef: s.is_typedef = true; next(); break;
        case Word::Inline: case Word::ForceInline: s.is_inline = true; next(); break;
        case Word::Friend: s.is_friend = true; next(); break;
        case Word::Virtual: s.is_virtual = true; next(); break;
        case Word::Explicit: s.is_explicit = true; next(); break;
        case Word::Mutable: s.is_mutable = true; next(); break;
        case Word::Const: own.is_const = true; next(); break;
        case Word::Volatile: own.is_volatile = true; next(); break;
        case Word::Void: of_base(TypeKind::Void); break;
        case Word::Char: of_base(TypeKind::Char); break;
        case Word::Int: of_base(TypeKind::Int); break;
        case Word::Float: of_base(TypeKind::Float); break;
        case Word::Double: of_base(TypeKind::Double); break;
        case Word::Bool: of_base(TypeKind::Bool); break;
        case Word::SegmentType: of_base(TypeKind::Segment); break;
        case Word::Int8: of_base(TypeKind::Char); break;
        case Word::Int16: of_base(TypeKind::Short); break;
        case Word::Int32: of_base(TypeKind::Int); break;
        case Word::Int64: of_base(TypeKind::Int64); break;
        case Word::Short: ++shorts; has_words = true; next(); break;
        case Word::Long: ++longs; has_words = true; next(); break;
        case Word::Signed: ++signs; has_words = true; next(); break;
        case Word::Unsigned: ++unsigns; has_words = true; next(); break;
        case Word::Struct: case Word::Union: case Word::Class: {
            const int around = is_packed ? std::exchange(packing_, 1) : packing_;
            const ClassKey key = at(Word::Struct) ? ClassKey::Struct : at(Word::Union) ? ClassKey::Union : ClassKey::Class;
            next();
            s.type = cpp_ != nullptr ? cpp_->record(*this, key, position, s) : parse_record(key, position, s);
            if (is_packed) packing_ = around;
            s.has_type = true;
            break;
        }
        case Word::Packed: is_packed = true; next(); break;
        case Word::Enum:
            next();
            s.type = parse_enum(position, s);
            s.has_type = true;
            break;
        case Word::Near: case Word::Far: case Word::Huge: case Word::Near32: case Word::Based: case Word::Cdecl: case Word::Pascal: case Word::Fastcall: case Word::Stdcall: case Word::Interrupt: case Word::Export:
        case Word::LoadDs: case Word::SaveRegs: case Word::Declspec: case Word::Unaligned:
            // (behind the type they belong to the first declarator only)
            if (s.has_type || has_words) more = false;
            else add(s.modifiers, parse_modifiers());
            break;
        case Word::TypeName: case Word::None:
            if (s.has_type || has_words) {
                more = false;
            } else if (const QualifiedType named = cpp_ != nullptr ? cpp_->named_type(*this) : QualifiedType()) {
                s.type = named;
                s.has_type = true;
            } else if (cpp_ == nullptr && is_type_name(peek())) {
                Declaration* const d = find(take().text);
                d->is_used = true;
                if (const auto* t = as<TypedefDeclaration>(d)) s.type = t->type;
                else if (const auto* c = as<ClassDeclaration>(d)) s.type = c->type;
                else if (const auto* e = as<EnumDeclaration>(d)) s.type = e->type;
                else s.type = unit_.types.template_parameter(static_cast<const TemplateParameterDeclaration*>(d));
                s.has_type = true;
            } else {
                more = false;
            }
            break;
        default: more = false; break;
        }
    }
    if (has_words) {
        const bool is_unsigned = unsigns != 0;
        bool wrong = s.has_type || (signs != 0 && is_unsigned) || (longs != 0 && shorts != 0) || longs > 2 || (longs == 2 && base != TypeKind::Error && base != TypeKind::Int);
        TypeKind k = base;
        switch (base) {
        case TypeKind::Error: case TypeKind::Int:
            // (`long long` is not Microsoft's: __int64. With 16 bits it has neither, but the headers of rebuilt modules declare types of it)
            k = longs == 2 ? (is_unsigned ? TypeKind::UnsignedInt64 : TypeKind::Int64) : longs != 0 ? (is_unsigned ? TypeKind::UnsignedLong : TypeKind::Long) : shorts != 0 ? (is_unsigned ? TypeKind::UnsignedShort : TypeKind::Short) : is_unsigned ? TypeKind::UnsignedInt : TypeKind::Int;
            break;
        case TypeKind::Char:
            k = is_unsigned ? TypeKind::UnsignedChar : signs != 0 ? TypeKind::SignedChar : TypeKind::Char;
            wrong = wrong || longs != 0 || shorts != 0;
            break;
        case TypeKind::Short: k = is_unsigned ? TypeKind::UnsignedShort : TypeKind::Short; break;
        case TypeKind::Int64: k = is_unsigned ? TypeKind::UnsignedInt64 : TypeKind::Int64; break;
        case TypeKind::Float: case TypeKind::Double:
            if (longs != 0) k = base == TypeKind::Double ? TypeKind::LongDouble : TypeKind::Double;
            wrong = wrong || shorts != 0 || signs != 0 || is_unsigned;
            break;
        default: wrong = wrong || longs != 0 || shorts != 0 || signs != 0 || is_unsigned; break;
        }
        if (wrong) unit_.diagnostics.error(s.at, 2628, "illegal combination of types");
        s.type = unit_.types.basic(k);
        s.has_type = true;
    }
    if (!s.has_type) s.type = unit_.types.basic(TypeKind::Int);
    s.type.qualifiers.is_const |= own.is_const;
    s.type.qualifiers.is_volatile |= own.is_volatile;
    return s;
}

Modifiers Parser::parse_modifiers() {
    Modifiers m;
    const auto attribute = [&](bool Attributes::*which) {
        m.attributes.*which = true;
        m.has_attributes = true;
        next();
    };
    const auto convention = [&](Convention c) {
        if (m.convention != Convention::Default && m.convention != c) unit_.diagnostics.error(peek().at, 2187, "illegal combination of calling conventions");
        m.convention = c;
        next();
    };
    for (;;) {
        switch (word()) {
        case Word::Near: m.qualifiers.distance = Distance::Near; next(); break;
        case Word::Far: m.qualifiers.distance = Distance::Far; next(); break;
        case Word::Huge: m.qualifiers.distance = Distance::Huge; next(); break;
        case Word::Near32: m.qualifiers.distance = Distance::Near32; next(); break;
        case Word::Const: m.qualifiers.is_const = true; next(); break;
        case Word::Volatile: m.qualifiers.is_volatile = true; next(); break;
        case Word::Unaligned: m.qualifiers.is_unaligned = true; next(); break;
        case Word::Based: {
            next();
            const Based* const b = parse_based();
            // (in 32 bits every segment is reached the same way: a segment's name says only where the thing goes)
            if (b != nullptr && b->kind == Based::Kind::Segment && !unit_.target.is_16()) m.segment = b->segment;
            else m.qualifiers.based = b;
            break;
        }
        case Word::Cdecl: convention(Convention::Cdecl); break;
        case Word::Pascal: convention(unit_.target.is_16() ? Convention::Pascal : Convention::Stdcall); break;
        case Word::Fastcall: convention(Convention::Fastcall); break;
        case Word::Stdcall: convention(Convention::Stdcall); break;
        case Word::Interrupt: attribute(&Attributes::is_interrupt); break;
        case Word::Export: attribute(&Attributes::is_export); break;
        case Word::LoadDs: attribute(&Attributes::loads_ds); break;
        case Word::SaveRegs: attribute(&Attributes::saves_registers); break;
        case Word::Declspec: next(); parse_declspec(m); break;
        default: return m;
        }
    }
}

void Parser::parse_declspec(Modifiers& m) {
    if (!expect(Mark::LeftParenthesis)) return;
    m.has_attributes = true;
    while (!at(Mark::RightParenthesis) && !peek().is_end()) {
        const Token t = take();
        const std::string& name = *t.text;
        if (name == "dllexport") m.attributes.is_export = true;
        else if (name == "dllimport") m.attributes.is_import = true;
        else if (name == "thread") m.attributes.is_thread = true;
        else if (name == "naked") m.attributes.is_naked = true;
        else if (name == "noreturn") m.attributes.no_return = true;
        else if (name == "selectany") m.attributes.is_common = true;
        else if (name == "allocate" && accept(Mark::LeftParenthesis)) {
            const Token segment = take();
            if (segment.kind == TokenKind::Text) m.segment = unit_.arena.name(read_characters(unit_, *segment.text, segment.at).bytes);
            expect(Mark::RightParenthesis);
        } else {
            unit_.diagnostics.error(t.at, 2065, "'" + name + "' : unknown __declspec");
        }
    }
    expect(Mark::RightParenthesis);
}

const Based* Parser::parse_based() {
    Based b;
    if (!expect(Mark::LeftParenthesis)) return nullptr;
    const bool is_cast = at(Mark::LeftParenthesis) && word(1) == Word::SegmentType && peek(2).is(Mark::RightParenthesis);
    if (at(Word::Void) && peek(1).is(Mark::RightParenthesis)) {
        next();
    } else if (is_cast && word(3) == Word::Self) {
        for (int i = 0; i < 4; ++i) next();
        b.kind = Based::Kind::Self;
    } else if (!unit_.target.is_16() && at_name()) {
        // (with 32 bits the name of a pointer, and nothing else)
        const Token t = take();
        const Declaration* const d = find(t.text);
        const auto* const v = as<ValueDeclaration>(d);
        if (d == nullptr) unit_.diagnostics.error(t.at, 2065, "'" + *t.text + "' : undeclared identifier");
        else if (v == nullptr || !v->type->is_pointer()) unit_.diagnostics.error(t.at, 2213, "'" + *t.text + "' : illegal argument to __based");
        else {
            b.kind = Based::Kind::Pointer;
            b.expression = expressions_.value(expressions_.reference(find(t.text), t.at));
        }
    } else {
        Expression* const e = expressions_.value(parse_expression());
        if (const auto* s = as<SegmentNameExpression>(e)) {
            b.kind = Based::Kind::Segment;
            b.segment = s->segment;
        } else {
            b.kind = e->type->kind == TypeKind::Segment ? Based::Kind::SegmentOf : Based::Kind::Pointer;
            b.expression = e;
        }
    }
    expect(Mark::RightParenthesis);
    return unit_.types.based(b);
}

// ---- Declarators

// What stands behind the last * of `int *const f()` is said of what the function gives back. (In C nobody asks.)
QualifiedType Parser::with_suffixes(QualifiedType type, Declarator& d, const Modifiers& m) {
    const bool was_function = type->is_function();
    QualifiedType whole = parse_suffixes(type, d, true);
    const auto* const f = as<FunctionType>(whole.type);
    if (unit_.target.is_cpp() && f != nullptr && !was_function && (m.qualifiers.is_const || m.qualifiers.is_volatile)) {
        FunctionType changed = *f;
        changed.result.qualifiers.is_const |= m.qualifiers.is_const;
        changed.result.qualifiers.is_volatile |= m.qualifiers.is_volatile;
        whole.type = unit_.types.function(changed);
    }
    return with(whole, m);
}

QualifiedType Parser::with(QualifiedType type, const Modifiers& m) {
    if (const auto* f = as<FunctionType>(type.type)) {
        if (m.convention == Convention::Default && m.qualifiers.distance == Distance::Default && !m.attributes.is_interrupt) return type;
        FunctionType changed = *f;
        if (m.convention != Convention::Default) changed.convention = m.convention;
        if (m.qualifiers.distance != Distance::Default) changed.distance = m.qualifiers.distance;
        changed.is_interrupt |= m.attributes.is_interrupt;
        return {unit_.types.function(changed), type.qualifiers};
    }
    Modifiers all;
    all.qualifiers = type.qualifiers;
    add(all, m);
    return {type.type, all.qualifiers};
}

Declarator Parser::parse_declarator(const Specifiers& specifiers, DeclaratorUse use) {
    Modifiers m = specifiers.modifiers;
    add(m, parse_modifiers());
    return parse_direct_declarator(specifiers.type, m, use);
}

Declarator Parser::parse_direct_declarator(QualifiedType type, Modifiers m, DeclaratorUse use) {
    Modifiers outer;        // the attributes of all that is before the name: `void _export * f()`
    for (;;) {
        if (const Type* of = cpp_ != nullptr ? cpp_->member_pointer_of(*this) : nullptr) {     // T A::*
            type = of->is_error() ? of : unit_.types.member_pointer(of, with(type, m));
            m = parse_modifiers();
            continue;
        }
        const bool is_reference = unit_.target.is_cpp() && at(Mark::Ampersand);
        if (!at(Mark::Star) && !is_reference) break;
        next();
        const QualifiedType to = with(type, m);
        type = is_reference ? static_cast<const Type*>(unit_.types.reference_to(to)) : unit_.types.pointer_to(to);
        outer.has_attributes |= m.has_attributes;
        add(outer.attributes, m.attributes);
        m = parse_modifiers();
    }
    add(outer.attributes, m.attributes);
    outer.has_attributes |= m.has_attributes;

    Declarator d;
    d.at = peek().at;
    bool is_nested = at(Mark::LeftParenthesis);
    if (is_nested && use != DeclaratorUse::Named) is_nested = !peek(1).is(Mark::RightParenthesis) && !peek(1).is(Mark::Ellipsis) && !is_type_behind(1);
    if (is_nested) {
        const TokenRange inner = skip_brackets();
        Declarator around;
        type = with_suffixes(type, around, m);
        {
            const Replay again(*this, {inner.first + 1, inner.last - 1});
            d = parse_direct_declarator(type, parse_modifiers(), use);
            if (!peek().is_end()) syntax_error();
        }
        if (around.is_function && !d.is_function && d.type->is_function()) {    // int (f)(int a)
            d.is_function = true;
            d.parameters = std::move(around.parameters);
            d.parameter_scope = around.parameter_scope;
            d.old_style = around.old_style;
        }
    } else {
        const bool is_named = use != DeclaratorUse::Abstract && ((cpp_ != nullptr && cpp_->declarator_name(*this, d)) || at_name());
        if (is_named && d.name == nullptr && d.special == SpecialMember::None && at_name()) d.name = take().text;
        else if (!is_named && use == DeclaratorUse::Named) syntax_error();
        if (unit_.target.is_16() && m.attributes.is_export) {       // (what is exported is far, functions and variables)
            if (m.qualifiers.distance == Distance::Default) m.qualifiers.distance = Distance::Far;
            else if (m.qualifiers.distance == Distance::Near) unit_.diagnostics.error(d.at, 2217, "'export' must be used with 'far'");
        }
        d.type = with_suffixes(type, d, m);
        d.modifiers = m;
        d.modifiers.attributes = {};
        d.of_name = m.convention;
    }
    add(d.modifiers.attributes, outer.attributes);
    d.modifiers.has_attributes |= outer.has_attributes;
    if (d.modifiers.convention == Convention::Default) d.modifiers.convention = m.convention;
    if (d.modifiers.segment == nullptr) d.modifiers.segment = m.segment;
    return d;
}

QualifiedType Parser::parse_suffixes(QualifiedType type, Declarator& d, bool is_of_name) {
    const Position position = peek().at;
    if (accept(Mark::LeftBracket)) {
        std::optional<std::uint32_t> count;
        const Expression* bound = nullptr;
        if (!at(Mark::RightBracket)) {
            Expression* const e = parse_conditional();
            if (e->type && e->type->is_dependent()) {
                bound = e;
            } else if (const auto n = expressions_.constant(e)) {
                if (*n < 0) unit_.diagnostics.error(position, 2118, "negative subscript");
                count = static_cast<std::uint32_t>(*n);
            } else if (e->kind != ExpressionKind::Error) {
                unit_.diagnostics.error(position, 2057, "expected constant expression");
            }
        }
        expect(Mark::RightBracket);
        Declarator none;
        const QualifiedType element = parse_suffixes(type, none, false);
        if (element->is_void() || element->is_function()) {
            unit_.diagnostics.error(position, element->is_void() ? 2182 : 2106, "illegal element of an array: '" + text_of(element) + "'");
            return unit_.types.basic(TypeKind::Error);
        }
        return unit_.types.array_of(element, count, bound);
    }
    if (at(Mark::LeftParenthesis)) {
        // T x(1, 2): a first value, not a parameter
        if (cpp_ != nullptr && d.name != nullptr && !peek(1).is(Mark::RightParenthesis) && !peek(1).is(Mark::Ellipsis) && !is_type_behind(1)) return type;
        next();
        FunctionType f;
        bool old_style = false;
        Scope* const scope = new_scope(ScopeKind::Prototype);
        std::vector<ParameterDeclaration*> parameters;
        {
            const InScope in(*this, scope);
            parameters = parse_parameters(f, old_style);
        }
        if (cpp_ != nullptr) cpp_->function_suffix(*this, f);
        if (is_of_name) {
            d.is_function = true;
            d.parameters = std::move(parameters);
            d.parameter_scope = scope;
            d.old_style = old_style;
        }
        Declarator none;
        f.result = parse_suffixes(type, none, false);
        if (f.result->is_function() || f.result->kind == TypeKind::Array) {
            unit_.diagnostics.error(position, f.result->is_function() ? 2091 : 2090, f.result->is_function() ? "function returns function" : "function returns array");
            f.result = unit_.types.basic(TypeKind::Error);
        }
        f.record_as_in_c = f.record_as_in_c && f.result->is_class();
        return unit_.types.function(f);
    }
    return type;
}

QualifiedType Parser::as_parameter(QualifiedType type) {
    if (const auto* a = as<ArrayType>(type.type)) {
        QualifiedType element = a->element;
        if (type.qualifiers.distance != Distance::Default) element.qualifiers.distance = type.qualifiers.distance;
        if (type.qualifiers.based != nullptr) element.qualifiers.based = type.qualifiers.based;
        element.qualifiers.is_const |= type.qualifiers.is_const;
        element.qualifiers.is_volatile |= type.qualifiers.is_volatile;
        return unit_.types.pointer_to(element);
    }
    if (type->is_function()) return unit_.types.pointer_to(type.type);
    return type;
}

std::vector<ParameterDeclaration*> Parser::parse_parameters(FunctionType& type, bool& old_style) {
    std::vector<ParameterDeclaration*> out;
    if (accept(Mark::RightParenthesis)) {
        type.has_prototype = unit_.target.is_cpp();
        return out;
    }
    if (at(Word::Void) && peek(1).is(Mark::RightParenthesis)) {
        next();
        next();
        return out;
    }
    const auto added = [&](Name name, QualifiedType written, Position position) {
        auto* p = make<ParameterDeclaration>(position);
        p->name = name;
        p->written = written;
        p->type = as_parameter(written);
        p->index = static_cast<int>(out.size());
        p->is_local = true;
        p->is_defined = true;
        if (name != nullptr) p->order = numbered();
        if (name != nullptr && scope_->find(name) != nullptr) unit_.diagnostics.error(position, 2086, "'" + *name + "' : redefinition");
        scope_->add(p);
        out.push_back(p);
        return p;
    };
    if (!unit_.target.is_cpp() && at_name() && !starts_type()) {
        old_style = true;
        type.has_prototype = false;
        do {
            if (!out.empty() && accept(Mark::Ellipsis)) {      // f(a, ...) int a;
                type.variadic = true;
                if (!unit_.target.extensions) unit_.diagnostics.error(peek().at, 2122, "'...' : prototype parameter in name list illegal");
                else unit_.diagnostics.warning(peek().at, 4202, 4, "nonstandard extension used : '...': prototype parameter in name list illegal");
                break;
            }
            const Token t = take();
            if (t.kind != TokenKind::Name) {
                unit_.diagnostics.error(t.at, 2055, "expected formal parameter list, not a type list");
                break;
            }
            added(t.text, unit_.types.basic(TypeKind::Int), t.at);
        } while (accept(Mark::Comma));
        expect(Mark::RightParenthesis);
        return out;
    }
    for (;;) {
        if (accept(Mark::Ellipsis) || (!out.empty() && at(Mark::RightParenthesis))) {
            type.variadic = true;
            break;
        }
        const Specifiers s = parse_specifiers();
        const Declarator d = parse_declarator(s, DeclaratorUse::Either);
        if (d.type->is_void() && d.name == nullptr && out.empty() && d.type.qualifiers == Qualifiers{} && accept(Mark::RightParenthesis)) return out;    // (a type that is void)
        if (d.type->is_void()) unit_.diagnostics.error(d.at, 2182, "illegal use of 'void' type");
        ParameterDeclaration* const p = added(d.name, d.type, d.at);
        p->storage = s.storage;
        type.parameters.emplace_back(p->type.type);
        if (unit_.target.is_cpp()) type.written.push_back(p->written);
        if (unit_.target.is_cpp() && accept(Mark::Assign)) p->default_value = parse_assignment();
        if (unit_.target.is_cpp() && at(Mark::Ellipsis)) continue;
        if (!accept(Mark::Comma)) break;
    }
    if (!expect(Mark::RightParenthesis)) {
        while (!at(Mark::RightParenthesis) && !at(Mark::Semicolon) && !at(Mark::LeftBrace) && !peek().is_end()) next();
        accept(Mark::RightParenthesis);
    }
    return out;
}

QualifiedType Parser::parse_type_name() {
    const Specifiers s = parse_specifiers();
    if (!s.has_type) syntax_error();
    return parse_declarator(s, DeclaratorUse::Abstract).type;
}

// ---- struct, union, enum

QualifiedType Parser::parse_record(ClassKey key, Position position, Specifiers& specifiers) {
    const Modifiers m = parse_modifiers();
    const Token name = peek();
    const bool has_name = at_name();
    if (has_name) next();
    const bool defines = at(Mark::LeftBrace);
    if (!has_name && !defines) {
        syntax_error();
        return unit_.types.basic(TypeKind::Error);
    }
    Declaration* known = !has_name ? nullptr : defines || at(Mark::Semicolon) ? scope_->find_tag(name.text) : find_tag(name.text);
    auto* record = as<ClassDeclaration>(known);
    if (known != nullptr && (record == nullptr || record->key != key)) {
        unit_.diagnostics.error(name.at, 2011, "'" + *name.text + "' : 'struct/union/enum' type redefinition");
        return unit_.types.basic(TypeKind::Error);
    }
    if (record == nullptr) {
        record = make<ClassDeclaration>(position);
        records_.push_back(record);
        record->name = has_name ? name.text : nullptr;
        record->key = key;
        record->type = unit_.types.class_type(record);
        scope_->add_tag(record);
        numbered();
    }
    specifiers.defined = record;
    if (defines) {
        if (record->is_defined || record->is_being_defined) {
            unit_.diagnostics.error(position, 2011, "'" + (has_name ? *name.text : "") + "' : 'struct/union/enum' type redefinition");
            skip_brackets();
            return record->type;
        }
        record->attributes = m.attributes;
        parse_members(record);
    }
    return record->type;
}

void Parser::parse_members(ClassDeclaration* record) {
    const std::string name = record->name != nullptr ? *record->name : "<unnamed>";
    record->is_being_defined = true;
    record->packing = packing_;
    record->members = new_scope(ScopeKind::Class, record);
    FieldPlacer placer(unit_.types, record->key == ClassKey::Union, packing_);
    next();     // {
    const auto add_field = [&](FieldDeclaration* f) {
        f->of = record;
        f->access = Access::Public;
        if (f->name != nullptr && record->members->find(f->name) != nullptr) unit_.diagnostics.error(f->at, 2030, "'" + *f->name + "' : struct/union member redefinition");
        // (a member is where its record is)
        f->type.qualifiers.distance = Distance::Default;
        f->type.qualifiers.based = nullptr;
        placer.place(*f);
        record->members->add(f);
        record->in_order.push_back(f);
    };
    while (!at(Mark::RightBrace) && !peek().is_end()) {
        if (accept(Mark::Semicolon)) continue;
        const Specifiers s = parse_specifiers();
        if (at(Mark::Semicolon)) {
            next();
            const auto* c = as<ClassType>(s.type.type);
            if (c != nullptr && c->declaration->is_defined && (c->declaration->name == nullptr || as<ClassDeclaration>(s.defined) == nullptr || unit_.target.extensions)) {
                // struct { ... }; its members are this one's. (`struct S { ... };` with a name only declares S)
                if (c->declaration->name != nullptr && s.defined != nullptr && s.defined->at == s.at) continue;
                auto* f = make<FieldDeclaration>(s.at);
                f->type = s.type;
                f->is_unnamed_record = true;
                Warnings(unit_).of_nameless_record(last_token());
                add_field(f);
            } else if (s.has_type && s.defined == nullptr && !s.type->is_error()) {
                unit_.diagnostics.error(s.at, 2208, "'" + text_of_c(unit_, s.type) + "' : no members defined using this type");
            }
            continue;
        }
        if (!s.has_type) {
            syntax_error();
            skip_to_end_of_declaration();
            continue;
        }
        do {
            auto* f = make<FieldDeclaration>(peek().at);
            f->type = s.type;
            if (!at(Mark::Colon)) {
                const Declarator d = parse_declarator(s, DeclaratorUse::Named);
                f->name = d.name;
                f->type = d.type;
                f->at = d.at;
            }
            if (accept(Mark::Colon)) {
                const std::int64_t width = parse_constant();
                f->is_bit_field = true;
                f->bit_width = static_cast<std::uint8_t>(width);
                if (!f->type->is_integer()) unit_.diagnostics.error(f->at, 2150, "bit field must have type int, signed int or unsigned int");
                else if (width < 0 || width > static_cast<std::int64_t>(unit_.types.size_of(f->type)) * 8) unit_.diagnostics.error(f->at, 2034, "type of bit field too small for number of bits");
                else if (width == 0 && f->name != nullptr) unit_.diagnostics.error(f->at, 2149, "named bit field cannot have zero width");
            } else if (f->type->is_function()) {
                unit_.diagnostics.error(f->at, 2208, "a function cannot be a member of a struct or union");
                continue;
            } else if (f->type->is_void() || (f->type->is_class() && unit_.types.size_of(f->type) == 0)) {
                unit_.diagnostics.error(f->at, 2079, "'" + (f->name != nullptr ? *f->name : "") + "' uses undefined struct/union '" + text_of(f->type) + "'");
                continue;
            }
            if (f->type->is_error()) continue;
            add_field(f);
        } while (accept(Mark::Comma));
        if (!expect(Mark::Semicolon)) skip_to_end_of_declaration();
    }
    // (measured with 1.52c: one that only comes to be larger by what is left free between its members is taken)
    if (unit_.target.is_16() && std::ranges::any_of(record->in_order, [&](const Declaration* d) {
            const auto* const f = as<FieldDeclaration>(d);
            return f != nullptr && f->offset < 0x10000 && f->offset + unit_.types.size_of(f->type) > 0x10000;
        }))
        unit_.diagnostics.error(peek().at, 2089, std::format("'{}' : '{}' too large", name, record->key == ClassKey::Union ? "union" : "struct"));
    expect(Mark::RightBrace);
    record->layout = placer.finished();
    record->without_virtual_bases = record->layout;
    record->is_being_defined = false;
    record->is_defined = true;
    if (record->in_order.empty()) unit_.diagnostics.error(record->at, 2016, "'" + name + "' has no members");
}

QualifiedType Parser::parse_enum(Position position, Specifiers& specifiers) {
    Scope* const in = cpp_ != nullptr ? cpp_->scope_of_tag(*this) : nullptr;
    const Token name = peek();
    const bool has_name = at_name();
    if (has_name) next();
    const bool defines = at(Mark::LeftBrace);
    if (!has_name && !defines) {
        syntax_error();
        return unit_.types.basic(TypeKind::Error);
    }
    Declaration* const known = !has_name ? nullptr : in != nullptr ? in->find_tag(name.text) : defines ? scope_->find_tag(name.text) : find_tag(name.text);
    auto* e = as<EnumDeclaration>(known);
    if (in != nullptr && known == nullptr) {
        unit_.diagnostics.error(name.at, 2039, "'" + *name.text + "' : is not a member of '" + (in->owner() != nullptr && in->owner()->name != nullptr ? *in->owner()->name : "the namespace") + "'");
        return unit_.types.basic(TypeKind::Error);
    }
    if ((known != nullptr && e == nullptr) || (defines && e != nullptr && e->is_defined)) {
        unit_.diagnostics.error(name.at, 2011, "'" + *name.text + "' : 'struct/union/enum' type redefinition");
        if (defines) skip_brackets();
        return unit_.types.basic(TypeKind::Error);
    }
    if (e == nullptr) {
        e = make<EnumDeclaration>(position);
        e->name = has_name ? name.text : nullptr;
        e->type = unit_.types.enum_type(e);
        e->number = unit_.types.basic(TypeKind::Int);
        scope_->add_tag(e);
        numbered();
        if (unit_.target.is_cpp()) scope_->add(e);
    }
    specifiers.defined = e;
    if (!defines) return e->type;
    next();
    std::int64_t value = 0;
    while (at_name()) {
        const Token t = take();
        auto* one = make<EnumeratorDeclaration>(t.at);
        one->name = t.text;
        one->of = e;
        numbered();
        if (accept(Mark::Assign)) value = parse_constant();
        one->value = value++;
        if (scope_->find(t.text) != nullptr) unit_.diagnostics.error(t.at, 2086, "'" + *t.text + "' : redefinition");
        scope_->add(one);
        e->enumerators.push_back(one);
        if (!accept(Mark::Comma)) break;
    }
    e->is_defined = true;
    expect(Mark::RightBrace);
    return e->type;
}

// ---- What is declared

void Parser::other_modifiers(Name name, Position position) {
    unit_.diagnostics.error(position, 2373, "'" + *name + "' : redefinition; different type modifiers");
}

bool Parser::goes_with(const ValueDeclaration* before, QualifiedType type, Name name, Position position) {
    using Likeness = Expressions::Likeness;
    Likeness how = expressions_.likeness(before->type, type);
    if (how == Likeness::Same && !type->is_function()) {
        // (an array lies where its elements were said to lie)
        const auto distance_of = [&](QualifiedType t) {
            while (t.qualifiers.distance == Distance::Default && t->kind == TypeKind::Array) t = static_cast<const ArrayType*>(t.type)->element;
            return unit_.target.of_data(t.qualifiers.distance);
        };
        const auto* const v = as<VariableDeclaration>(before);
        const bool was_exported = v != nullptr && v->attributes.is_export;       // (far without the word, which may be left out later)
        if (unit_.target.is_16() && !was_exported && distance_of(before->type) != distance_of(type)) how = Likeness::OtherModifiers;
    }
    if (how == Likeness::Same) return true;
    if (how == Likeness::OtherModifiers) {
        other_modifiers(name, position);
        return false;
    }
    unit_.diagnostics.error(position, 2371, std::format("'{}' : redefinition; '{}' was declared as '{}'", *name, text_of(type, *name), text_of(before->type, *name)));
    return false;
}

void Parser::place_in_segment(ValueDeclaration* d, Name wanted) {
    if (wanted != nullptr) d->segment = wanted;
    const Based* const b = d->type.qualifiers.based;
    if (b != nullptr && b->kind == Based::Kind::Segment) d->segment = b->segment;
    if (auto* const v = as<VariableDeclaration>(d); v != nullptr && v->segment != nullptr && *v->segment == "_CODE" && !unit_.target.is_rebuild) v->code_segment = code_segment_;
}

Declaration* Parser::declare(const Specifiers& s, const Declarator& d) {
    if (d.name == nullptr && d.special == SpecialMember::None) return nullptr;     // (it was said)
    if (s.is_typedef) {
        Declaration* const known = scope_->find(d.name);
        if (auto* t = as<TypedefDeclaration>(known); t != nullptr && expressions_.same(t->type, d.type)) return t;
        if (known != nullptr && !(unit_.target.is_cpp() && known->kind == DeclarationKind::Class)) unit_.diagnostics.error(d.at, 2371, "'" + *d.name + "' : redefinition");
        auto* t = make<TypedefDeclaration>(d.at);
        t->name = d.name;
        t->type = d.type;
        numbered();
        // `typedef struct { ... } S;` gives the record that name
        if (s.defined != nullptr && s.defined->name == nullptr && unit_.target.is_cpp()) s.defined->name = d.name;
        scope_->add(t);
        return t;
    }
    return d.type->is_function() ? static_cast<ValueDeclaration*>(declare_function(s, d)) : declare_variable(s, d);
}

FunctionDeclaration* Parser::declare_function(const Specifiers& s, const Declarator& d) {
    FunctionDeclaration* f = cpp_ != nullptr ? cpp_->declare_function(*this, s, d) : nullptr;
    if (f == nullptr) f = declare_plain_function(s, d);
    if (f->attributes.is_export && f->storage == Storage::Static && !f->is_static_member)
        unit_.diagnostics.error(d.at, 2201, "'" + *f->name + (unit_.target.is_16() ? "' : cannot export static declarations" : "' : must have external linkage in order to be exported/imported"));
    return f;
}

FunctionDeclaration* Parser::declare_plain_function(const Specifiers& s, const Declarator& d) {
    // A function is one for the whole file, wherever it is declared.
    Scope* const file = unit_.file_scope;
    Declaration* const known = file->find(d.name);
    auto* f = as<FunctionDeclaration>(known);
    if (known != nullptr && f == nullptr) unit_.diagnostics.error(d.at, 2365, "'" + *d.name + "' : redefinition");
    QualifiedType type = d.type;
    if (f == nullptr) {
        f = make<FunctionDeclaration>(d.at);
        f->name = d.name;
        f->type = type;
        f->storage = s.storage;
        f->parameters = d.parameters;
        f->order = numbered();
        file->add(f);
    } else {
        // What the first declaration said of how it is called need not be said again.
        const auto* before = f->function_type();
        const auto* now = static_cast<const FunctionType*>(type.type);
        FunctionType changed = *now;
        if (now->convention == Convention::Default) changed.convention = before->convention;
        if (now->distance == Distance::Default) changed.distance = before->distance;
        changed.is_interrupt |= before->is_interrupt;
        if (now->rules == nullptr) changed.rules = before->rules;
        type.type = unit_.types.function(changed);
        // (measured with 1.52c and 2.0: in C each declaration must mean the same distance and convention, said or not)
        const auto is_far = [&](const FunctionType& t) { return t.distance == Distance::Far || (t.distance == Distance::Default && unit_.target.far_code()); };
        const bool is_the_same = unit_.target.is_cpp() || now->is_interrupt || before->is_interrupt ||
                                 (is_far(*now) == is_far(*before) && convention_of(unit_, *now, d.name) == convention_of(unit_, *before, d.name));
        if (!is_the_same) other_modifiers(d.name, d.at);
        else if (goes_with(f, type, d.name, d.at)) f->type = expressions_.merged(type, f->type);
        else f->type = type;
        if (s.storage == Storage::Static && f->storage != Storage::Static) f->storage = Storage::Static;
        // (one declaration with extern is enough, but for one in a function behind the definition: measured with 1.52c, 2.0 and 4.0)
        if (s.storage == Storage::Extern && f->storage == Storage::None && (function_ == nullptr || !f->is_defined)) f->storage = Storage::Extern;
        f->is_implicit = false;
    }
    add(f->attributes, s.modifiers.attributes);
    add(f->attributes, d.modifiers.attributes);
    f->is_inline |= s.is_inline;
    if (d.modifiers.qualifiers.based != nullptr && d.modifiers.qualifiers.based->kind == Based::Kind::Segment) f->segment = d.modifiers.qualifiers.based->segment;
    else if (d.modifiers.segment != nullptr) f->segment = d.modifiers.segment;
    if (scope_ != file && scope_->find(d.name) == nullptr) scope_->add(f);
    return f;
}

bool Parser::is_pascal(const Declarator& d) const {
    return unit_.target.is_16() && (d.of_name != Convention::Default ? d.of_name : unit_.target.convention) == Convention::Pascal;
}

VariableDeclaration* Parser::declare_variable(const Specifiers& s, const Declarator& d) {
    if (cpp_ != nullptr)
        if (VariableDeclaration* v = cpp_->declare_variable(*this, s, d)) return v;
    const bool in_function = function_ != nullptr;
    if (d.type->is_void()) unit_.diagnostics.error(d.at, 2182, "'" + *d.name + "' : illegal use of 'void' type");
    Declaration* known = scope_->find(d.name);
    if (known == nullptr && in_function && s.storage == Storage::Extern) {
        known = unit_.file_scope->find(d.name);
        if (known != nullptr && known->kind == DeclarationKind::Variable) scope_->add(known);
        else known = nullptr;
    }
    const bool defines = s.storage != Storage::Extern;
    const bool is_pascal = (!in_function || s.storage == Storage::Extern) && this->is_pascal(d);
    if (known != nullptr) {
        auto* v = as<VariableDeclaration>(known);
        const bool may_be_again = v != nullptr && (!in_function || s.storage == Storage::Extern);
        if (!may_be_again) {
            unit_.diagnostics.error(d.at, v != nullptr && v->kind == DeclarationKind::Parameter ? 2082 : 2086, "'" + *d.name + "' : redefinition");
        } else {
            // (measured with 1.52c: _export may be left out later, not added)
            const bool adds_export = unit_.target.is_16() && !v->attributes.is_export && (s.modifiers.attributes.is_export || d.modifiers.attributes.is_export);
            if (v->is_pascal != is_pascal || adds_export) other_modifiers(d.name, d.at);
            else if (goes_with(v, d.type, d.name, d.at)) v->type = expressions_.merged(v->type, d.type);
            if (s.storage == Storage::Static) v->storage = Storage::Static;
            else if (defines && v->storage == Storage::Extern) v->storage = Storage::None;
            add(v->attributes, d.modifiers.attributes);
            place_in_segment(v, d.modifiers.segment);
            if (defines && !v->is_defined) {
                QualifiedType element = d.type;
                while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
                v->leaves_const_out = !element.qualifiers.is_const;
                v->is_defined = true;
                unit_.defined.push_back(v);
            }
            return v;
        }
    }
    auto* v = make<VariableDeclaration>(d.at);
    v->name = d.name;
    v->is_pascal = is_pascal;
    v->type = d.type;
    v->storage = s.storage;
    // In C++ a constant outside functions is the file's own, unless extern was said.
    QualifiedType element = d.type;
    while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
    if (unit_.target.is_cpp() && !in_function && s.storage == Storage::None && (d.type.qualifiers.is_const || element.qualifiers.is_const)) v->storage = Storage::Static;
    v->attributes = s.modifiers.attributes;
    add(v->attributes, d.modifiers.attributes);
    v->is_local = in_function && s.storage != Storage::Extern;
    if (v->is_local) v->block = blocks_;
    v->is_defined = defines;
    // (one that is static in a function has a second name in the object file)
    v->order = in_function && s.storage == Storage::Static ? numbered(2) + 1 : numbered();
    place_in_segment(v, d.modifiers.segment != nullptr ? d.modifiers.segment : s.modifiers.segment);
    scope_->add(v);
    if (defines && (!in_function || s.storage == Storage::Static)) unit_.defined.push_back(v);
    return v;
}

void Parser::parse_initializer_of(VariableDeclaration* v) {
    if (!v->is_defined && !v->is_local) {       // extern int x = 1; is a definition
        v->is_defined = true;
        v->storage = Storage::None;
        unit_.defined.push_back(v);
    }
    if (v->initializer != nullptr) unit_.diagnostics.error(v->at, 2374, "'" + *v->name + "' : multiple initialization");
    const VariableDeclaration* const before = std::exchange(given_, v);
    v->initializer = parse_initializer(v->type);
    given_ = before;
    v->end = peek().at;
    if (v->segment == nullptr && (!v->is_local || v->storage == Storage::Static)) v->segment = data_segment_;
}

void Parser::parse_external_declaration() {
    if (accept(Mark::Semicolon)) return;
    if (cpp_ != nullptr && cpp_->external_declaration(*this)) return;
    const std::uint32_t start = at_;
    const Specifiers s = parse_specifiers();
    if (at(Mark::Semicolon)) {
        if (cpp_ == nullptr || cpp_->nameless_union(*this, s) == nullptr) Warnings(unit_).of_empty_declaration(s.type, s.defined, peek().at);
        next();
        return;
    }
    for (bool is_first = true;; is_first = false) {
        Declarator d = parse_declarator(s, DeclaratorUse::Named);
        if (d.name == nullptr && d.special == SpecialMember::None) {
            if (at_ == start) next();
            skip_to_end_of_declaration();
            return;
        }
        const bool has_body = is_first && d.is_function && !s.is_typedef &&
                              (at(Mark::LeftBrace) || (d.old_style && !at(Mark::Semicolon) && !at(Mark::Comma)) || (cpp_ != nullptr && (at(Mark::Colon) || at(Word::TryCpp))));
        if (has_body) return parse_function_definition(s, d);
        Declaration* const made = declare(s, d);
        if (auto* v = as<VariableDeclaration>(made)) {
            if (cpp_ == nullptr || !cpp_->initialize(*this, v))
                if (accept(Mark::Assign)) parse_initializer_of(v);
            if (cpp_ == nullptr) Warnings(unit_).of_constant(*v);
        }
        if (accept(Mark::Comma)) continue;
        if (!expect(Mark::Semicolon)) skip_to_end_of_declaration();
        return;
    }
}

void Parser::parse_old_style_parameters(Declarator& d) {
    const InScope in(*this, d.parameter_scope);
    while (!at(Mark::LeftBrace) && !peek().is_end()) {
        const Specifiers s = parse_specifiers();
        if (!s.has_type && s.storage == Storage::None) {
            syntax_error();
            break;
        }
        while (!at(Mark::Semicolon)) {
            const Declarator one = parse_declarator(s, DeclaratorUse::Named);
            const auto p = std::ranges::find_if(d.parameters, [&](const ParameterDeclaration* q) { return one.name != nullptr && q->name == one.name; });
            if (p == d.parameters.end()) {
                unit_.diagnostics.error(one.at, 2085, "'" + (one.name != nullptr ? *one.name : "") + "' : not in formal parameter list");
            } else {
                (*p)->written = one.type;
                (*p)->type = as_parameter(one.type);
                // (the caller, who knows no prototype, passes a double, and it stays one)
                if (one.type->kind == TypeKind::Float) (*p)->type.type = unit_.types.basic(TypeKind::Double);
                (*p)->storage = s.storage;
            }
            if (!accept(Mark::Comma)) break;
        }
        if (!expect(Mark::Semicolon)) break;
    }
}

void Parser::parse_function_definition(const Specifiers& s, Declarator& d) {
    if (d.old_style) {
        unit_.diagnostics.warning(d.at, 4131, 4, "'" + (d.name != nullptr ? *d.name : "") + "' : uses old-style declarator");
        parse_old_style_parameters(d);
    }
    FunctionDeclaration* const f = declare_function(s, d);
    if (f->is_defined) unit_.diagnostics.error(d.at, 2084, "function '" + *f->name + "' already has a body");
    f->is_defined = true;
    f->at = d.at;
    f->parameters = d.parameters;
    f->old_style = d.old_style;
    f->options = options_;
    // (each file that has it may bring its own: the linker keeps one. In a rebuild the functions stay in their order.)
    if (!unit_.target.is_cpp() && f->is_inline && f->storage != Storage::Static && !(unit_.target.in_omf && !unit_.target.is_16())) f->attributes.is_common = true;
    const auto placed = std::ranges::find(placed_, f->name, &Placed::function);
    if (placed != placed_.end()) f->segment = placed->segment;
    else if (f->segment == nullptr) f->segment = code_segment_;
    unit_.defined.push_back(f);
    numbered(had_function_ ? 1 : 2);
    had_function_ = true;
    parse_function_body(f);
}

// ---- First values

bool Parser::is_text_for(QualifiedType type) const {
    const auto* a = as<ArrayType>(type.type);
    if (a == nullptr || peek().kind != TokenKind::Text) return false;
    const bool is_wide = peek().text->front() == 'L';
    return a->element->is_integer() && unit_.types.size_of(a->element) == (is_wide ? 2u : 1u);
}

Initializer* Parser::parse_element(QualifiedType& type) {
    if (cpp_ != nullptr && type->is_class())
        if (Initializer* const made = cpp_->element(*this, type)) return made;
    auto* out = make<Initializer>(peek().at);
    if (is_text_for(type)) {
        out->value = parse_primary();
        const auto* a = static_cast<const ArrayType*>(type.type);
        const auto* t = as<TextExpression>(out->value);
        if (t == nullptr) return out;
        const auto count = static_cast<std::uint32_t>(t->bytes.size() / (t->is_wide ? 2 : 1));
        if (!a->count) type.type = unit_.types.array_of(a->element, count);
        else if (count > *a->count + (unit_.target.is_cpp() ? 0 : 1)) {      // (in C the 0 may be left out)
            const std::string cut = "'" + t->bytes.substr(0, t->bytes.size() - (t->is_wide ? 2 : 1)) + "' : array bounds overflow";
            if (unit_.target.is_cpp()) unit_.diagnostics.error(out->at, 2117, cut);
            else unit_.diagnostics.warning(out->at, 4045, 1, cut);      // (and what does not fit is left out)
        }
        return out;
    }
    const bool is_aggregate = type->kind == TypeKind::Array || type->is_class();
    if (at(Mark::LeftBrace)) {
        // { "abc" } for an array of characters, { 1 } for a number
        const std::uint32_t start = at_;
        next();
        if (!is_aggregate || is_text_for(type)) {
            Initializer* const inner = parse_element(type);
            accept(Mark::Comma);
            expect(Mark::RightBrace);
            return inner;
        }
        rewind(start);
        next();
        out->kind = Initializer::Kind::List;
        parse_aggregate(type, *out, true);
        accept(Mark::Comma);
        if (!at(Mark::RightBrace)) {
            unit_.diagnostics.error(peek().at, 2078, "too many initializers");
            while (!at(Mark::RightBrace) && !peek().is_end()) at(Mark::LeftBrace) ? static_cast<void>(skip_brackets()) : next();
        }
        expect(Mark::RightBrace);
        return out;
    }
    if (is_aggregate) {
        if (type->is_class() && function_ != nullptr && peek().kind != TokenKind::Number && peek().kind != TokenKind::Text) {
            // A whole record as the value, or the first of its members?
            const std::uint32_t start = at_;
            bool is_whole = false;
            {
                const Diagnostics::Silence silence(unit_.diagnostics);
                is_whole = are_same(parse_assignment()->type.type, type.type);
            }
            rewind(start);
            if (is_whole) {
                out->value = converted(parse_assignment(), type, Expressions::For::Initializer);
                return out;
            }
        }
        out->kind = Initializer::Kind::List;
        parse_aggregate(type, *out, false);
        return out;
    }
    out->value = whole(converted(parse_assignment(), type, Expressions::For::Initializer));
    return out;
}

// A member's or an element's first value that is known only when the program runs: C did not have that.
void Parser::look_at_element(const Initializer* one) const {
    if (unit_.target.is_cpp() || given_ == nullptr || !given_->is_local || given_->storage == Storage::Static) return;
    if (one->kind != Initializer::Kind::Value || one->value == nullptr || one->value->type->is_error() || as<TextExpression>(one->value) != nullptr || known_value(unit_, one->value)) return;
    const Expression* e = one->value;
    while (const auto* const c = as<CastExpression>(e)) {
        if (c->cast == CastKind::LvalueToValue) break;
        e = c->operand;
    }
    if (const auto* const u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::AddressOf) e = u->operand;
    if (const auto* const v = as<ReferenceExpression>(e))
        return unit_.diagnostics.warning(one->at, 4221, 4, std::format("nonstandard extension used : '{}' : cannot be initialized using address of automatic variable '{}'", *given_->name, *v->declaration->name));
    unit_.diagnostics.warning(one->at, 4204, 4, "nonstandard extension used : non-constant aggregate initializer");
}

void Parser::parse_aggregate(QualifiedType& type, Initializer& into, bool has_braces) {
    std::uint32_t taken = 0;
    // Whether there is one more, the comma before it taken.
    const auto has_more = [&] {
        if (taken == 0) return !at(Mark::RightBrace);
        if (!at(Mark::Comma) || peek(1).is(Mark::RightBrace)) return false;
        next();
        return true;
    };
    if (const auto* a = as<ArrayType>(type.type)) {
        while ((!a->count || taken < *a->count) && has_more()) {
            QualifiedType element = a->element;
            into.elements.push_back({taken, nullptr, parse_element(element)});
            look_at_element(into.elements.back().value);
            ++taken;
        }
        if (!a->count) {
            if (!has_braces) unit_.diagnostics.error(into.at, 2133, "unknown size");
            type.type = unit_.types.array_of(a->element, taken);
        } else if (cpp_ != nullptr && taken < *a->count) {
            if (Initializer* const rest = cpp_->left_out(*this, a->element)) into.elements.push_back({taken, nullptr, rest, *a->count - taken});
        }
        return;
    }
    const ClassDeclaration* const record = static_cast<const ClassType*>(type.type)->declaration;
    if (!record->is_defined) {
        unit_.diagnostics.error(into.at, 2079, "'" + text_of(type) + "' is an undefined struct/union");
        return;
    }
    for (Declaration* member : record->in_order) {
        auto* f = as<FieldDeclaration>(member);
        if (f == nullptr || (f->name == nullptr && !f->is_unnamed_record)) continue;
        if (!has_more()) return;
        QualifiedType field = f->type;
        into.elements.push_back({taken, f, parse_element(field)});
        look_at_element(into.elements.back().value);
        ++taken;
        if (record->key == ClassKey::Union) return;
    }
}

Initializer* Parser::parse_initializer(QualifiedType& type) {
    if (type->kind == TypeKind::Array && !at(Mark::LeftBrace) && !is_text_for(type)) {
        unit_.diagnostics.error(peek().at, 2075, "array initialization needs curly braces");
        parse_assignment();
        return nullptr;
    }
    if (type->is_class() && !at(Mark::LeftBrace)) {     // = another record
        auto* out = make<Initializer>(peek().at);
        out->value = whole(converted(parse_assignment(), type, Expressions::For::Initializer));
        return out;
    }
    return parse_element(type);
}

}  // namespace cb::build::front
