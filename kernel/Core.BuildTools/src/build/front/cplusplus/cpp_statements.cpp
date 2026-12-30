// First values, the lists of constructors, try and catch (see cplusplus.hpp).
#include <algorithm>
#include <format>
#include <utility>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/cplusplus.hpp"

namespace cb::build::front::cplusplus {

namespace {

bool is_error(const Expression* e) {
    return e->kind == ExpressionKind::Error || !e->type || e->type->is_error();
}

QualifiedType innermost(QualifiedType type) {
    while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
    return type;
}

// One whose members can be given values in { }: a plain structure of plain ones. (A destructor or an operator = does
// not matter. Measured with 1.52c, 2.0 and 4.0.)
bool is_aggregate(const ClassDeclaration& c) {
    if (c.has_constructor || !c.bases.empty() || c.has_virtual_functions || needs_first_values(c)) return false;
    return std::ranges::all_of(c.in_order, [](const Declaration* d) {
        const auto* const field = as<FieldDeclaration>(d);
        if (field == nullptr) return true;
        if (field->access == Access::Private || field->access == Access::Protected) return false;
        const ClassDeclaration* const part = class_of(innermost(field->type));
        return part == nullptr || is_aggregate(*part);
    });
}

} // namespace

Initializer* Cplusplus::first_value(Parser& p, Expression* e) {
    auto* const i = p.make<Initializer>(e->at);
    i->value = full(p, e);
    return i;
}

// What a variable or a member is made of: (a, b), or nothing.
Expression* Cplusplus::made_of(Parser& p, QualifiedType type, std::vector<Expression*> arguments, bool is_given,
                               Position at) {
    Semantics& means = this->means(p);
    for (Expression* const a : arguments)
        if (is_error(a)) return a;
    const bool is_reference = type->kind == TypeKind::Reference;
    if (type->is_class())
        return is_given && !arguments.empty()
                   ? means.construct(Semantics::innermost_object(type), std::move(arguments), at)
                   : default_made(p, type, at);
    if (type->kind == TypeKind::Array) {
        if (!arguments.empty()) return wrong(p, at, 2536, "cannot specify explicit initializer for arrays");
        return default_made(p, type, at);
    }
    if (!is_given) return nullptr;
    if (arguments.size() > 1 || (arguments.empty() && is_reference))
        return wrong(p, at, 2440, "'initializing' : cannot make a '" + text_of(type) + "' of these values");
    if (arguments.empty()) arguments.push_back(p.expressions().integer(unit_.types.basic(TypeKind::Int), 0, at));
    return means.convert(arguments[0], is_reference ? type : QualifiedType(type.type), Expressions::For::Initializer);
}

void Cplusplus::set_first_value(Parser& p, VariableDeclaration* v, Expression* e) {
    if (!v->is_defined && !v->is_local) { // extern X x(1); is a definition
        v->is_defined = true;
        v->storage = Storage::None;
        unit_.defined.push_back(v);
    }
    if (v->initializer != nullptr) unit_.diagnostics.error(v->at, 2374, "'" + *v->name + "' : multiple initialization");
    if (is_error(e)) return;
    // An object a reference is for lives as long as the reference.
    if (v->type->kind == TypeKind::Reference) {
        Expression* inner = e;
        for (;;) {
            if (auto* const c = as<CastExpression>(inner); c != nullptr && c->is_lvalue)
                inner = c->operand;
            else if (auto* const m = as<MemberExpression>(inner); m != nullptr && !m->through_pointer)
                inner = m->object;
            else
                break;
        }
        if (auto* const t = as<TemporaryExpression>(inner)) t->kept_by = v;
    }
    v->initializer = first_value(p, e);
}

// (names in the first value of A::x are A's, and it may use what A may)
// With /Aw and /Au the stack is not in the data segment: what lies there is far to C++, whatever was written.
void Cplusplus::lies_on_the_stack(ValueDeclaration& v) const {
    if (Semantics::stack_is_far(unit_.target) && v.type->kind != TypeKind::Reference)
        v.type.qualifiers.distance = Distance::Far;
}

bool Cplusplus::initialize(Parser& p, VariableDeclaration* v) {
    in_first_value_.reset();
    if (v->is_local && v->storage != Storage::Static) lies_on_the_stack(*v);
    in_static_list_ =
        p.at(Mark::Assign) && p.peek(1).is(Mark::LeftBrace) && (!v->is_local || v->storage == Storage::Static);
    if (v->scope != nullptr && v->scope->kind() == ScopeKind::Class) in_first_value_.emplace(p, v->scope);
    const bool is_read = read_first_value(p, v);
    if (is_read) in_first_value_.reset();
    return is_read;
}

bool Cplusplus::read_first_value(Parser& p, VariableDeclaration* v) {
    Semantics& means = this->means(p);
    const bool of_class = v->scope != nullptr && v->scope->kind() == ScopeKind::Class;
    // (extern "C" const int x = 1; says extern as well)
    if (only_declares_ && !v->is_local && !of_class && v->storage == Storage::Static) v->storage = Storage::None;
    if (!of_class && seen_.insert(v).second)
        v->linkage = v->is_local && p.function() != nullptr ? p.function()->linkage : linkage_;
    const QualifiedType element = innermost(v->type);
    const ClassDeclaration* const c = class_of(element);
    if (c != nullptr) complete(p, *c);
    if (v->is_defined || v->is_local) has_known_form(v->type, v->at);
    if (p.at(Mark::LeftParenthesis)) {
        const Position at = p.take().at;
        std::vector<Expression*> arguments = p.parse_arguments();
        Expression* const e = made_of(p, v->type, std::move(arguments), true, at);
        if (e != nullptr) set_first_value(p, v, e);
        if (c != nullptr) uses_destructor(p, v->type, v->at);
        return true;
    }
    if (p.at(Mark::Assign)) {
        const bool has_list = p.peek(1).is(Mark::LeftBrace);
        if (c != nullptr) uses_destructor(p, v->type, v->at);
        if (has_list && c != nullptr && !is_aggregate(*c) && v->type->is_class()) {
            unit_.diagnostics.error(v->at, 2552,
                                    "'" + *v->name + "' : nonaggregates cannot be initialized with initializer list");
            p.take();
            p.skip_brackets();
            return true;
        }
        if (has_list || (v->type->kind != TypeKind::Reference && !v->type->is_class())) return false;
        p.take();
        set_first_value(p, v,
                        means.convert(p.parse_assignment(),
                                      v->type->is_class() ? Semantics::innermost_object(v->type) : v->type,
                                      Expressions::For::Initializer));
        return true;
    }
    // (extern "C" int x; says extern as well)
    if (only_declares_ && !v->is_local && !of_class && v->storage == Storage::None && !unit_.defined.empty() &&
        unit_.defined.back() == v) {
        unit_.defined.pop_back();
        v->is_defined = false;
        v->storage = Storage::Extern;
    }
    if (!v->is_defined && !v->is_local) return true; // extern
    if (v->type->kind == TypeKind::Reference) {
        unit_.diagnostics.error(v->at, 2530, "'" + *v->name + "' : references must be initialized");
        return true;
    }
    const auto stays_without_value = [&] {
        unit_.diagnostics.error(v->at, 2734, "'" + *v->name + "' : const object must be initialized if not extern");
    };
    if (c != nullptr) {
        if (!c->is_defined) {
            unit_.diagnostics.error(v->at, 2079, "'" + *v->name + "' uses undefined class '" + text_of_class(*c) + "'");
            v->type = unit_.types.basic(TypeKind::Error);
            return true;
        }
        if (element.qualifiers.is_const && needs_first_values(*c)) stays_without_value();
        if (Expression* const e = default_made(p, v->type, v->at)) set_first_value(p, v, e);
        uses_destructor(p, v->type, v->at);
        return true;
    }
    if (element.qualifiers.is_const && !v->leaves_const_out && !v->is_implicit && !v->type->is_error())
        stays_without_value();
    return true;
}

Initializer* Cplusplus::element(Parser& p, QualifiedType type) {
    const ClassDeclaration* const c = class_of(type);
    if (p.at(Mark::LeftBrace)) {
        if (is_aggregate(*c)) return nullptr;
        unit_.diagnostics.error(p.peek().at, 2552,
                                "'" + text_of_class(*c) +
                                    "' : nonaggregates cannot be initialized with initializer list");
        p.skip_brackets();
        return p.make<Initializer>(p.peek().at);
    }
    if (is_aggregate(*c)) {
        // An object of the class, or a value for its first member?
        const std::uint32_t start = p.place();
        bool is_whole = false;
        {
            const Diagnostics::Silence silence(unit_.diagnostics);
            Expression* const e = p.parse_assignment();
            is_whole = !is_error(e) && means(p).way(e, type.type).is_possible();
        }
        p.rewind(start);
        if (!is_whole) return nullptr;
    }
    uses_destructor(p, type, p.peek().at);
    return first_value(p, means(p).convert(p.parse_assignment(), type.type, Expressions::For::Initializer));
}

Initializer* Cplusplus::left_out(Parser& p, QualifiedType type) {
    Expression* const e = default_made(p, type, p.peek().at);
    return e != nullptr && !is_error(e) ? first_value(p, e) : nullptr;
}

// ---- constructors

// A destructor for far objects cannot destroy bases and members whose own one is for near objects.
void Cplusplus::reaches_parts(Parser& p, const FunctionDeclaration& f) {
    const Distance own = f.function_type()->of_this.distance;
    const Distance distance = own != Distance::Default ? own : f.of->distance;
    const auto check = [&](QualifiedType part) {
        part = Semantics::innermost_object(part);
        part.qualifiers.distance = distance;
        const ClassDeclaration* const c = class_of(part);
        const FunctionDeclaration* const one = c != nullptr ? destructor_of(*c) : nullptr;
        if (one != nullptr && !is_trivial(*one) && !means(p).reaches(*one, part))
            unit_.diagnostics.error(f.at, 2262, "'" + text_of_class(*c) + "' : cannot be destroyed");
    };
    for (const BaseClass& b : f.of->bases) check(b.type);
    for (const Declaration* d : f.of->in_order)
        if (const auto* const field = as<FieldDeclaration>(d);
            field != nullptr && field->type->kind != TypeKind::Reference)
            check(field->type);
}

void Cplusplus::before_body(Parser& p, FunctionDeclaration* f) {
    for (ParameterDeclaration* const one : f->parameters) lies_on_the_stack(*one);
    if (f->special != SpecialMember::Constructor || f->of == nullptr) {
        if (p.at(Mark::Colon)) {
            unit_.diagnostics.error(
                p.peek().at, 2550,
                "'" + *f->name + "' : constructor initializer lists are only allowed on constructor definitions");
            while (!p.at(Mark::LeftBrace) && !p.peek().is_end()) p.take();
        }
        if (f->special == SpecialMember::Destructor && f->of != nullptr && unit_.target.is_16()) reaches_parts(p, *f);
        return;
    }
    const ClassDeclaration& c = *f->of;
    // (bases and members are as far away as the whole object)
    const Distance own = f->function_type()->of_this.distance;
    const Distance distance = own != Distance::Default ? own : c.distance;
    struct Given {
        Position at;
        const ClassDeclaration* base = nullptr;
        FieldDeclaration* field = nullptr;
        std::vector<Expression*> arguments;
        bool is_used = false;
    };
    std::vector<Given> given;
    if (p.accept(Mark::Colon)) {
        do {
            Given g;
            g.at = p.peek().at;
            if (p.at_name() && !leads_on(p, 0)) {
                Declaration* d = c.members->find(p.peek().text);
                if (auto* const u = as<UsingDeclaration>(d)) d = u->target;
                g.field = as<FieldDeclaration>(d);
                if (g.field != nullptr) p.take();
            }
            if (g.field == nullptr && p.at(Mark::LeftParenthesis) &&
                c.bases.size() == 1) { // : (1), as it was once written
                g.base = class_of(c.bases[0].type);
            } else if (g.field == nullptr) {
                const Token name = p.peek();
                const QualifiedType type = named_type(p);
                g.base = type ? class_of(type) : nullptr;
                const bool is_one =
                    g.base != nullptr &&
                    (std::ranges::any_of(c.bases, [&](const BaseClass& b) { return class_of(b.type) == g.base; }) ||
                     std::ranges::any_of(c.virtual_bases, [&](const VirtualBasePlace& b) { return b.type == g.base; }));
                if (!is_one) {
                    unit_.diagnostics.error(g.at, 2614,
                                            "'" + text_of_class(c) + "' : illegal member initialization: '" +
                                                (name.text != nullptr ? *name.text : "") + "' is not a base or member");
                    if (!type && p.at_name()) p.take();
                    g.base = nullptr;
                }
            }
            if (p.expect(Mark::LeftParenthesis)) g.arguments = p.parse_arguments();
            const bool twice = std::ranges::any_of(given, [&](const Given& other) {
                return (g.base != nullptr && other.base == g.base) || (g.field != nullptr && other.field == g.field);
            });
            if (twice)
                unit_.diagnostics.error(g.at, 2437,
                                        "'" +
                                            (g.field != nullptr  ? *g.field->name
                                             : g.base != nullptr ? text_of_class(*g.base)
                                                                 : "") +
                                            "' : already initialized");
            given.push_back(std::move(g));
        } while (p.accept(Mark::Comma));
    }
    // They are made in the order of the class, whatever the order here.
    const auto add = [&](const Type* base, FieldDeclaration* field, QualifiedType type) {
        const auto it = std::ranges::find_if(given, [&](const Given& g) {
            return field != nullptr ? g.field == field : g.base != nullptr && g.base == class_of(base);
        });
        const bool is_given = it != given.end();
        const Position at = is_given ? it->at : f->at;
        if (!is_given && field != nullptr &&
            (type->kind == TypeKind::Reference || (type.qualifiers.is_const && type->kind != TypeKind::Array)) &&
            !type->is_class()) {
            unit_.diagnostics.error(f->at, 2758,
                                    "'" + *field->name +
                                        "' : must be initialized in constructor base/member initializer list");
            return;
        }
        QualifiedType whole = type;
        if (type->kind != TypeKind::Reference) whole.qualifiers.distance = distance;
        const QualifiedType element = Semantics::innermost_object(whole);
        if (element->is_class()) uses_destructor(p, element, at);
        // (a base that is abstract is no object of its own)
        ClassDeclaration* const made = base != nullptr ? class_of(base) : nullptr;
        const bool was_abstract = made != nullptr && std::exchange(made->is_abstract, false);
        Expression* const e =
            made_of(p, whole, is_given ? std::move(it->arguments) : std::vector<Expression*>{}, is_given, at);
        if (made != nullptr) made->is_abstract = was_abstract;
        if (e != nullptr && is_error(e)) return;
        // (a member nobody makes is still destroyed when the constructor throws)
        if (e == nullptr && (field == nullptr || !element->is_class() || destructor_of(*class_of(element)) == nullptr))
            return;
        MemberInitializer m;
        m.at = at;
        m.base = base;
        m.member = field;
        if (e != nullptr) m.value = first_value(p, e);
        f->initializers.push_back(m);
    };
    for (const VirtualBasePlace& b : c.virtual_bases) add(b.type->type, nullptr, b.type->type);
    for (const BaseClass& b : c.bases)
        if (!b.is_virtual) add(b.type, nullptr, b.type);
    const std::function<void(const ClassDeclaration&)> add_fields = [&](const ClassDeclaration& of) {
        for (Declaration* d : of.in_order) {
            auto* const field = as<FieldDeclaration>(d);
            if (field == nullptr) continue;
            if (field->is_unnamed_record) { // (of a union's members only what is given)
                for (const Given& g : given)
                    if (g.field != nullptr && way_to_field(c, *g.field).front() == field)
                        add(nullptr, g.field, g.field->type);
                continue;
            }
            const bool in_union = of.key == ClassKey::Union;
            if (field->name != nullptr &&
                (!in_union || std::ranges::any_of(given, [&](const Given& g) { return g.field == field; })))
                add(nullptr, field, field->type);
        }
    };
    add_fields(c);
}

// ---- statements

bool Cplusplus::is_declaration(Parser& p) {
    switch (p.word()) {
    case Word::Auto:
    case Word::Register:
    case Word::Static:
    case Word::Extern:
    case Word::Typedef:
    case Word::Const:
    case Word::Volatile:
    case Word::Struct:
    case Word::Class:
    case Word::Union:
    case Word::Enum: return true;
    default: break;
    }
    // T(a); declares a, T(a).f(); does not.
    const std::uint32_t start = p.place();
    const Diagnostics::Silence silence(unit_.diagnostics);
    const Specifiers s = p.parse_specifiers();
    bool is_one = !p.at(Mark::LeftParenthesis);
    if (!is_one) {
        const Declarator d = p.parse_declarator(s, DeclaratorUse::Named);
        is_one = !silence.failed() && d.name != nullptr &&
                 (p.at(Mark::Semicolon) || p.at(Mark::Assign) || p.at(Mark::Comma) || p.at(Mark::LeftParenthesis));
    }
    p.rewind(start);
    return is_one;
}

// A handler that never gets anything, because one before it takes it. (A pointer that is caught by reference is
// not looked at for bases, as in Visual C++; private and ambiguous bases count.)
void Cplusplus::check_handlers(const TryCatchStatement& s, const Semantics& means) {
    struct Caught {
        QualifiedType written, type; // the second without the reference
        bool by_reference = false;
    };
    const auto caught = [](const CatchClause& clause) {
        const QualifiedType t = clause.variable->type;
        const auto* const r = as<ReferenceType>(t.type);
        return Caught{t, r != nullptr ? r->to : t, r != nullptr};
    };
    for (std::size_t i = 1; i < s.clauses.size(); ++i) {
        if (s.clauses[i].catches_all || s.clauses[i].variable->type->is_error()) continue;
        const Position at = s.clauses[i].at;
        const Caught later = caught(s.clauses[i]);
        for (std::size_t k = 0; k < i; ++k) {
            if (s.clauses[k].catches_all) continue;
            const Caught earlier = caught(s.clauses[k]);
            const auto* const from = as<PointerType>(later.type.type);
            const auto* const to = as<PointerType>(earlier.type.type);
            const bool both_point = from != nullptr && to != nullptr;
            const bool keeps_qualifiers =
                !both_point || ((to->to.qualifiers.is_const || !from->to.qualifiers.is_const) &&
                                (to->to.qualifiers.is_volatile || !from->to.qualifiers.is_volatile));
            const std::string now = text_of(later.written), before = text_of(earlier.written);
            if (keeps_qualifiers &&
                (both_point ? means.same(from->to, to->to) : means.same(later.type, earlier.type))) {
                if (later.by_reference == earlier.by_reference)
                    unit_.diagnostics.error(
                        at, 2312,
                        std::format("'{}' : is caught by '{}' on line {}", now, before, s.clauses[k].at.line));
                else if (earlier.by_reference)
                    unit_.diagnostics.error(at, 2313,
                                            std::format("'{}' : is caught by reference ('{}') on line {}", now, before,
                                                        s.clauses[k].at.line));
                else
                    unit_.diagnostics.error(at, 2315,
                                            std::format("'{}' : reference is caught by '{}' on line {}", now, before,
                                                        s.clauses[k].at.line));
                break;
            }
            if (both_point && (later.by_reference || earlier.by_reference)) continue;
            const ClassDeclaration* const derived = class_of(both_point ? from->to : later.type);
            const ClassDeclaration* const base = class_of(both_point ? to->to : earlier.type);
            if (derived != nullptr && base != nullptr && is_base(*base, *derived))
                unit_.diagnostics.error(
                    at, 2314,
                    std::format("'{}' : is caught by base class ('{}') on line {}", now, before, s.clauses[k].at.line));
        }
    }
}

Statement* Cplusplus::statement(Parser& p) {
    if (p.at(Word::Using) || p.at(Word::Namespace)) {
        auto* const nothing = p.make<Statement>(p.peek().at, StatementKind::Empty);
        if (p.at(Word::Using)) read_using(p);
        else read_namespace(p);
        return nothing;
    }
    if (!p.at(Word::TryCpp)) return nullptr;
    const auto reserved = [&](const char* word) {
        if (unit_.target.version < 900)
            unit_.diagnostics.error(p.peek().at, 2290, std::format("C++ '{}' syntax is reserved for future use", word));
    };
    reserved("try");
    auto* const s = p.make<TryCatchStatement>(p.take().at);
    if (!unit_.target.exceptions && unit_.target.version >= 900)
        unit_.diagnostics.warning(p.peek().at, 4530, 1,
                                  "C++ exception handler used, but unwind semantics are not enabled. Specify -GX");
    s->body = p.parse_compound();
    while (p.at(Word::CatchCpp)) {
        CatchClause clause;
        reserved("catch");
        clause.at = p.take().at;
        if (!s->clauses.empty() && s->clauses.back().catches_all)
            unit_.diagnostics.error(clause.at, 2311, "catch (...) must be the last handler of its try");
        p.expect(Mark::LeftParenthesis);
        Scope* const scope = p.new_scope(ScopeKind::Block);
        const Parser::InScope in(p, scope);
        if (p.accept(Mark::Ellipsis)) {
            clause.catches_all = true;
        } else {
            const Specifiers specifiers = p.parse_specifiers();
            const Declarator d = p.parse_declarator(specifiers, DeclaratorUse::Either);
            auto* const v = p.make<VariableDeclaration>(clause.at);
            v->name = d.name;
            v->type = d.type;
            if (const auto* const a = as<ArrayType>(d.type.type)) v->type = unit_.types.pointer_to(a->element);
            if (d.type->is_function()) v->type = unit_.types.pointer_to(d.type.type);
            v->linkage = Linkage::Cpp;
            v->is_local = v->is_defined = true;
            seen_.insert(v);
            if (v->type->is_class()) {
                const ClassDeclaration* const c = class_of(v->type);
                if (!c->is_defined)
                    unit_.diagnostics.error(clause.at, 2027, "use of undefined type '" + text_of_class(*c) + "'");
                else
                    uses_destructor(p, v->type, clause.at);
            }
            scope->add(v);
            clause.variable = v;
        }
        p.expect(Mark::RightParenthesis);
        clause.handler = p.parse_compound();
        s->clauses.push_back(clause);
    }
    if (s->clauses.empty()) unit_.diagnostics.error(s->at, 2317, "'try' block starting here has no catch handlers");
    check_handlers(*s, means(p));
    return s;
}

} // namespace cb::build::front::cplusplus
