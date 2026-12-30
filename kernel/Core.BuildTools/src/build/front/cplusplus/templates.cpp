// Templates (see cplusplus.hpp). A template is kept as its tokens. For each set of arguments they are read again, with
// the parameters' names standing for the arguments: what comes out is a class or a function like any other. A
// function's template is read once more in general, for what its arguments are when nobody writes them.
#include <algorithm>
#include <format>
#include <utility>

#include "build/front/cplusplus/cplusplus.hpp"

namespace cb::build::front::cplusplus {

namespace {

constexpr int kMostMakings = 200; // one in the other

bool is_dependent(const TemplateArgument& a) {
    return a.type ? a.type->is_dependent() : a.value != nullptr && a.value->type && a.value->type->is_dependent();
}

const Declaration* declaration_in(const Expression* e) {
    while (e != nullptr) {
        if (const auto* const r = as<ReferenceExpression>(e)) return r->declaration;
        if (const auto* const u = as<UnaryExpression>(e))
            e = u->operand;
        else if (const auto* const c = as<CastExpression>(e))
            e = c->operand;
        else
            break;
    }
    return nullptr;
}

bool are_same(const TemplateArgument& a, const TemplateArgument& b) {
    // (as they are written: the linker's name of what is made has the arguments in it)
    if (a.type || b.type) return a.type.type == b.type.type && a.type.qualifiers == b.type.qualifiers;
    if (a.of != b.of) return false;
    const auto *const x = as<IntegerExpression>(a.value), *const y = as<IntegerExpression>(b.value);
    if (x != nullptr && y != nullptr) return x->value == y->value;
    return x == nullptr && y == nullptr && declaration_in(a.value) == declaration_in(b.value);
}
bool are_same(const std::vector<TemplateArgument*>& a, const std::vector<TemplateArgument*>& b) {
    return std::ranges::equal(a, b,
                              [](const TemplateArgument* x, const TemplateArgument* y) { return are_same(*x, *y); });
}

// What the parameters must be for a parameter's type to become an argument's.
class Deduction {
public:
    Deduction(Arena& arena, const TemplateDeclaration& t, const std::vector<TemplateArgument*>* given)
        : arena_(arena), template_(t), found_(t.parameters.size()) {
        if (given != nullptr) std::copy_n(given->begin(), std::min(given->size(), found_.size()), found_.begin());
    }

    bool fits(QualifiedType wanted, QualifiedType there) {
        if (!wanted->is_dependent()) return true; // (a conversion may do it)
        if (const auto* const t = as<TemplateParameterType>(wanted.type)) {
            Qualifiers q = there.qualifiers;
            if (wanted.qualifiers.is_const) q.is_const = false;
            if (wanted.qualifiers.is_volatile) q.is_volatile = false;
            if (wanted.qualifiers.distance == q.distance) q.distance = Distance::Default;
            TemplateArgument a;
            a.type = {there.type, q};
            return bind(static_cast<std::size_t>(t->declaration->index), a);
        }
        if (const auto* const d = as<DependentType>(wanted.type)) {
            if (d->of == nullptr) return true; // T::x says nothing about T
            const ClassDeclaration* c = class_of(there);
            // (or a base of the argument's class)
            std::vector<const ClassDeclaration*> classes;
            if (c != nullptr) classes.push_back(c);
            for (std::size_t i = 0; i < classes.size(); ++i) {
                c = classes[i];
                if (c->made_from == d->of) {
                    for (std::size_t n = 0; n < std::min(d->arguments.size(), c->template_arguments.size()); ++n)
                        if (!fits(*d->arguments[n], *c->template_arguments[n])) return false;
                    return true;
                }
                for (const BaseClass& b : c->bases)
                    if (const ClassDeclaration* const base = class_of(b.type)) classes.push_back(base);
            }
            return false;
        }
        if (wanted->kind != there->kind) return false;
        if (const auto* const p = as<PointerType>(wanted.type))
            return fits(p->to, static_cast<const PointerType*>(there.type)->to);
        if (const auto* const r = as<ReferenceType>(wanted.type))
            return fits(r->to, static_cast<const ReferenceType*>(there.type)->to);
        if (const auto* const m = as<MemberPointerType>(wanted.type)) {
            const auto* const n = static_cast<const MemberPointerType*>(there.type);
            return fits(m->of, n->of) && fits(m->to, n->to);
        }
        if (const auto* const a = as<ArrayType>(wanted.type)) {
            const auto* const b = static_cast<const ArrayType*>(there.type);
            if (const auto* const n = as<DependentExpression>(a->bound); n != nullptr && b->count)
                for (const TemplateParameterDeclaration* one : template_.parameters)
                    if (one->name == n->name) {
                        auto* const value = arena_.make<IntegerExpression>();
                        value->type = one->type;
                        value->value = *b->count;
                        TemplateArgument argument;
                        argument.value = value;
                        if (!bind(static_cast<std::size_t>(one->index), argument)) return false;
                    }
            return fits(a->element, b->element);
        }
        if (const auto* const f = as<FunctionType>(wanted.type)) {
            const auto* const g = static_cast<const FunctionType*>(there.type);
            if (!fits(f->result, g->result) || f->parameters.size() != g->parameters.size()) return false;
            for (std::size_t i = 0; i < f->parameters.size(); ++i)
                if (!fits(f->parameters[i], g->parameters[i])) return false;
            return true;
        }
        return true;
    }

    bool is_whole() const {
        return std::ranges::none_of(found_, [](const TemplateArgument* a) { return a == nullptr; });
    }
    std::vector<TemplateArgument*>& found() { return found_; }

private:
    bool fits(const TemplateArgument& wanted, const TemplateArgument& there) {
        if (wanted.type) return there.type && fits(wanted.type, there.type);
        const auto* const name = as<DependentExpression>(wanted.value);
        if (name == nullptr) return true;
        for (const TemplateParameterDeclaration* one : template_.parameters)
            if (one->name == name->name) return bind(static_cast<std::size_t>(one->index), there);
        return true;
    }
    bool bind(std::size_t index, const TemplateArgument& a) {
        if (index >= found_.size()) return true;
        if (found_[index] == nullptr) {
            found_[index] = arena_.make<TemplateArgument>(a);
            return true;
        }
        return are_same(*found_[index], a);
    }

    Arena& arena_;
    const TemplateDeclaration& template_;
    std::vector<TemplateArgument*> found_;
};

} // namespace

std::vector<TemplateArgument*> Cplusplus::read_template_arguments(Parser& p) {
    std::vector<TemplateArgument*> out;
    while (!p.at(Mark::Greater) && !p.peek().is_end()) {
        auto* const a = unit_.arena.make<TemplateArgument>();
        if (p.starts_type()) {
            a->type = p.parse_type_name();
        } else {
            // (up to the > that ends the list, which is no operator)
            const std::uint32_t first = p.place();
            while (!p.at(Mark::Greater) && !p.at(Mark::Comma) && !p.at(Mark::Semicolon) && !p.peek().is_end()) {
                if (p.at(Mark::LeftParenthesis))
                    p.skip_brackets();
                else
                    p.take();
            }
            const std::uint32_t last = p.place();
            if (first == last) {
                p.syntax_error();
                break;
            }
            const Parser::Replay again(p, {first, last});
            Expression* const e = p.parse_conditional();
            const auto n = e->type && !e->type->is_dependent() ? p.expressions().constant(e) : std::nullopt;
            a->value =
                n ? p.expressions().integer(e->type->is_integer() ? e->type.type : unit_.types.basic(TypeKind::Int),
                                            static_cast<std::uint64_t>(*n), e->at)
                  : e;
        }
        out.push_back(a);
        if (!p.accept(Mark::Comma)) break;
    }
    p.expect(Mark::Greater);
    return out;
}

// The parameters' names in a scope of their own, for these arguments.
Scope* Cplusplus::bound(const std::vector<TemplateParameterDeclaration*>& parameters,
                        const std::vector<TemplateArgument*>& arguments, Scope* outer) {
    auto* const scope = unit_.arena.make<Scope>(ScopeKind::TemplateParameters, outer);
    for (std::size_t i = 0; i < std::min(parameters.size(), arguments.size()); ++i) {
        const TemplateArgument& a = *arguments[i];
        if (parameters[i]->name == nullptr) continue;
        if (a.type) {
            auto* const t = unit_.arena.make<TypedefDeclaration>();
            t->name = parameters[i]->name;
            t->type = a.type;
            scope->add(t);
        } else if (a.value != nullptr) {
            // A number that is known where its name stands.
            auto* const v = unit_.arena.make<VariableDeclaration>();
            v->name = parameters[i]->name;
            v->type = parameters[i]->type && !parameters[i]->type->is_dependent() ? parameters[i]->type : a.value->type;
            v->type.qualifiers.is_const = true;
            v->is_implicit = true;
            v->storage = Storage::Static;
            v->initializer = unit_.arena.make<Initializer>();
            v->initializer->value = a.value;
            if (auto* const n = as<IntegerExpression>(a.value); n != nullptr) {
                auto* const made = unit_.arena.make<IntegerExpression>(*n);
                made->type = v->type.type;
                v->initializer->value = made;
            }
            scope->add(v);
        }
    }
    return scope;
}

std::vector<TemplateParameterDeclaration*> Cplusplus::read_template_parameters(Parser& p, Scope* scope) {
    std::vector<TemplateParameterDeclaration*> out;
    const Parser::InScope in(p, scope);
    while (!p.at(Mark::Greater) && !p.peek().is_end()) {
        auto* const t = p.make<TemplateParameterDeclaration>(p.peek().at);
        t->index = static_cast<int>(out.size());
        const bool is_type = (p.at(Word::Class) || p.at(Word::TypeName)) &&
                             (p.peek(1).kind == TokenKind::Name || p.peek(1).is(Mark::Comma) ||
                              p.peek(1).is(Mark::Greater) || p.peek(1).is(Mark::Assign));
        if (is_type) {
            p.take();
            if (p.at_name()) t->name = p.take().text;
        } else {
            t->is_type = false;
            const Specifiers s = p.parse_specifiers();
            if (!s.has_type) p.syntax_error();
            const Declarator d = p.parse_declarator(s, DeclaratorUse::Either);
            t->name = d.name;
            t->type = d.type;
        }
        if (p.accept(Mark::Assign)) {
            auto* const a = unit_.arena.make<TemplateArgument>();
            if (is_type) {
                a->type = p.parse_type_name();
            } else {
                const Position at = p.peek().at;
                a->value = p.expressions().integer(t->type.type, static_cast<std::uint64_t>(p.parse_constant()), at);
            }
            t->default_value = a;
        }
        scope->add(t);
        out.push_back(t);
        if (!p.accept(Mark::Comma)) break;
    }
    p.expect(Mark::Greater);
    return out;
}

void Cplusplus::read_template(Parser& p) {
    const bool is_elsewhere = p.accept(Word::Extern);
    const Position at = p.take().at;
    if (is_elsewhere || !p.accept(Mark::Less)) { // template class List<int>; all of it is made here
        const Specifiers s = p.parse_specifiers();
        if (auto* const c = const_cast<ClassDeclaration*>(class_of(s.type)); c != nullptr && c->made_from != nullptr) {
            if (is_elsewhere)
                unit_.diagnostics.warning(at, 4231, 3, "nonstandard extension used : 'extern' before template explicit instantiation");
            if (c->is_defined)
                unit_.diagnostics.warning(at, 4660, 2, "template-class specialization '" + text_of_class(*c) + "' is already instantiated");
            if (is_elsewhere) elsewhere_.insert(c);
            else if (std::ranges::find(all_here_, c) == all_here_.end()) all_here_.push_back(c);
            if (elsewhere_.contains(c) && std::ranges::find(all_here_, c) != all_here_.end())
                unit_.diagnostics.error(at, 2949, "'" + text_of_class(*c) + "' : its members cannot be made both here and elsewhere");
            complete(p, *c);
            for (Declaration* d : c->in_order)
                if (auto* const f = as<FunctionDeclaration>(d); f != nullptr && !is_elsewhere) f->is_used = true;
        } else {
            unit_.diagnostics.error(at, 2059, "syntax error : 'template'");
        }
        if (!p.expect(Mark::Semicolon)) p.skip_to_end_of_declaration();
        return;
    }
    if (p.accept(Mark::Greater)) return read_declaration(p); // template<>: one of these arguments' own
    Scope* const scope = p.new_scope(ScopeKind::TemplateParameters);
    std::vector<TemplateParameterDeclaration*> parameters = read_template_parameters(p, scope);
    const std::uint32_t first = p.place();

    // What is it? template<...> class X ..., a member of one, or a function.
    const bool is_class = (p.at(Word::Class) || p.at(Word::Struct) || p.at(Word::Union)) && p.at_name(1) &&
                          (p.peek(2).is(Mark::LeftBrace) || p.peek(2).is(Mark::Colon) || p.peek(2).is(Mark::Semicolon));
    if (is_class) {
        const ClassKey key = p.at(Word::Class)    ? ClassKey::Class
                             : p.at(Word::Struct) ? ClassKey::Struct
                                                  : ClassKey::Union;
        p.take();
        const Token name = p.take();
        auto* t = as<TemplateDeclaration>(p.scope()->find(name.text));
        if (t == nullptr) {
            t = p.make<TemplateDeclaration>(at);
            t->name = name.text;
            t->parameters = parameters;
            auto* const pattern = p.make<ClassDeclaration>(name.at);
            pattern->name = name.text;
            pattern->key = key;
            pattern->type = unit_.types.class_type(pattern);
            t->pattern = pattern;
            p.scope()->add(t);
        } else {
            for (std::size_t i = 0; i < std::min(parameters.size(), t->parameters.size()); ++i)
                if (parameters[i]->default_value == nullptr)
                    parameters[i]->default_value = t->parameters[i]->default_value;
        }
        if (p.accept(Mark::Semicolon)) return;
        if (!t->body.empty())
            unit_.diagnostics.error(at, 2011, "'" + *name.text + "' : class template already defined");
        t->parameters = parameters; // (the names that are in its body)
        const std::uint32_t body = p.place();
        t->body = {body, skip_body(p).last};
        if (!p.expect(Mark::Semicolon)) p.skip_to_end_of_declaration();
        return;
    }

    TemplateDeclaration* member_of = nullptr;
    for (std::size_t i = 0; !p.peek(i).is_end() && !p.peek(i).is(Mark::LeftBrace) && !p.peek(i).is(Mark::Semicolon);
         ++i)
        if (p.at_name(i) && p.peek(i + 1).is(Mark::Less) && leads_on(p, i)) {
            member_of = as<TemplateDeclaration>(look_up(p, p.peek(i).text).declaration);
            break;
        }
    // Its tokens, with the body or the ; at the end.
    while (!p.at(Mark::LeftBrace) && !p.at(Mark::Semicolon) && !p.peek().is_end()) {
        if (p.at(Mark::LeftParenthesis))
            p.skip_brackets();
        else
            p.take();
    }
    const bool has_body = p.at(Mark::LeftBrace);
    const std::uint32_t last = has_body ? p.skip_brackets().last : p.place() + 1;
    if (!has_body) p.expect(Mark::Semicolon);
    const TokenRange tokens{first, last};
    if (member_of != nullptr) {
        outside_[member_of].push_back({parameters, tokens, p.scope()});
        for (const TemplateDeclaration::Made& made : std::vector(member_of->made))
            if (auto* const c = as<ClassDeclaration>(made.declaration);
                c != nullptr && !made.is_written && c->is_defined)
                read_outside(p, *c, outside_[member_of].back());
        return;
    }

    // A function: in general first.
    reading_template_ = p.make<TemplateDeclaration>(at);
    TemplateDeclaration* t = reading_template_;
    {
        const Parser::InScope in(p, scope);
        const Parser::Replay again(p, tokens);
        const Specifiers s = p.parse_specifiers();
        const Declarator d = p.parse_declarator(s, DeclaratorUse::Named);
        if (!d.type->is_function() || d.name == nullptr) {
            unit_.diagnostics.error(at, 2988, "a template must be a class or a function");
            reading_template_ = nullptr;
            return;
        }
        auto* const pattern = p.make<FunctionDeclaration>(d.at);
        pattern->name = d.name;
        pattern->type = d.type;
        pattern->parameters = d.parameters;
        pattern->op = d.op;
        pattern->special = d.special;
        t->pattern = pattern;
        t->name = d.name;
    }
    reading_template_ = nullptr;
    t->parameters = parameters;
    if (has_body) t->body = tokens;
    // The same one, declared before?
    Declaration* const known = p.scope()->find(t->name);
    std::vector<Declaration*> all;
    if (const auto* const several = as<OverloadsDeclaration>(known))
        all = several->functions;
    else if (known != nullptr)
        all.push_back(known);
    const auto text = [](const Declaration* d) { return text_of(static_cast<const FunctionDeclaration*>(d)->type); };
    for (Declaration* one : all) {
        auto* const other = as<TemplateDeclaration>(one);
        if (other == nullptr || other->parameters.size() != t->parameters.size() ||
            other->pattern->kind != DeclarationKind::Function)
            continue;
        if (text(other->pattern) != text(t->pattern) &&
            static_cast<const FunctionDeclaration*>(other->pattern)->parameters.size() !=
                static_cast<const FunctionDeclaration*>(t->pattern)->parameters.size())
            continue;
        if (!has_body || other->body.empty()) {
            if (has_body) {
                other->body = tokens;
                other->parameters = parameters;
                other->pattern = t->pattern;
                for (const TemplateDeclaration::Made& made : std::vector(other->made)) read_made_body(p, *other, made);
            }
            return;
        }
    }
    if (t->body.empty()) declared_only_[t] = tokens;
    add_function(unit_.arena, *p.scope(), t);
}

ClassDeclaration* Cplusplus::make_class(Parser& p, TemplateDeclaration& t, std::vector<TemplateArgument*> arguments,
                                        Position at) {
    if (t.pattern == nullptr || t.pattern->kind != DeclarationKind::Class) {
        unit_.diagnostics.error(at, 2059, "'" + *t.name + "' : is not a class template");
        return nullptr;
    }
    for (std::size_t i = arguments.size(); i < t.parameters.size() && t.parameters[i]->default_value != nullptr; ++i)
        arguments.push_back(t.parameters[i]->default_value);
    if (arguments.size() != t.parameters.size()) {
        unit_.diagnostics.error(at, 2976,
                                std::format("'{}' : {} template arguments", *t.name,
                                            arguments.size() < t.parameters.size() ? "too few" : "too many"));
        return nullptr;
    }
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const TemplateParameterDeclaration& parameter = *t.parameters[i];
        if (parameter.is_type != static_cast<bool>(arguments[i]->type)) {
            unit_.diagnostics.error(at, 2994, std::format("'{}' : invalid template argument {}", *t.name, i + 1));
            return nullptr;
        }
        if (!parameter.is_type && parameter.type && !parameter.type->is_dependent() && !is_dependent(*arguments[i]))
            if (const auto* const n = as<IntegerExpression>(arguments[i]->value)) {
                auto* const a = unit_.arena.make<TemplateArgument>();
                a->value = p.expressions().integer(parameter.type.type, n->value, n->at);
                arguments[i] = a;
            }
    }
    for (const TemplateDeclaration::Made& m : t.made)
        if (are_same(m.arguments, arguments)) return static_cast<ClassDeclaration*>(m.declaration);
    auto* const c = p.make<ClassDeclaration>(at);
    c->name = t.name;
    c->key = static_cast<const ClassDeclaration*>(t.pattern)->key;
    c->type = unit_.types.class_type(c);
    c->scope = t.scope;
    c->made_from = &t;
    c->template_arguments = arguments;
    t.made.push_back({arguments, c, false});
    return c;
}

void Cplusplus::complete(Parser& p, const ClassDeclaration& of) {
    auto& c = const_cast<ClassDeclaration&>(of);
    if (c.made_from == nullptr || c.is_defined || c.is_being_defined || c.made_from->body.empty()) return;
    const TemplateDeclaration& t = *c.made_from;
    for (const TemplateDeclaration::Made& m : t.made)
        if (m.declaration == &c && m.is_written) return;
    if (std::ranges::any_of(c.template_arguments, [](const TemplateArgument* a) { return is_dependent(*a); })) return;
    if (++makings_ > kMostMakings)
        unit_.diagnostics.fatal(c.at, 1202, "template processing is too deep: '" + text_of_class(c) + "'");
    made_[&c] = true;
    Scope* const scope = bound(t.parameters, c.template_arguments, t.scope);
    {
        const Parser::InScope in(p, scope);
        const Parser::Replay again(p, t.body);
        read_class(p, c);
    }
    --makings_;
    const auto more = outside_.find(c.made_from);
    if (more == outside_.end()) return;
    for (std::size_t i = 0; i < more->second.size(); ++i) read_outside(p, c, Outside(more->second[i]));
}

// template<class T> void List<T>::add(T x) { ... } for one List.
void Cplusplus::read_outside(Parser& p, ClassDeclaration& c, const Outside& o) {
    Scope* const scope = bound(o.parameters, c.template_arguments, o.scope);
    Scope* const declared_in = std::exchange(declared_in_, nullptr);
    Scope* const declared_from = std::exchange(declared_from_, nullptr);
    {
        const Parser::InScope in(p, scope);
        const Parser::Replay again(p, o.tokens);
        const Specifiers s = p.parse_specifiers();
        const Declarator d = p.parse_declarator(s, DeclaratorUse::Named);
        if (d.of != c.members) {
            // (one that is written for other arguments)
        } else if (d.type->is_function()) {
            FunctionDeclaration* const f = declare_function(p, s, d);
            f->parameters = d.parameters;
            if (p.at(Mark::LeftBrace) || p.at(Mark::Colon)) when_used_.push_back({f, skip_body(p), scope, true});
        } else if (elsewhere_.contains(&c)) {
            // (its variables are in the other file, too)
        } else if (VariableDeclaration* const v = declare_variable(p, s, d)) {
            v->attributes.is_common = true;
            if (!initialize(p, v) && p.accept(Mark::Assign)) v->initializer = p.parse_initializer(v->type);
        }
    }
    declared_in_ = declared_in;
    declared_from_ = declared_from;
}

FunctionDeclaration* Cplusplus::make_function(Parser& p, TemplateDeclaration& t,
                                              const std::vector<Expression*>& arguments,
                                              const std::vector<TemplateArgument*>* given) {
    const auto* const pattern = as<FunctionDeclaration>(t.pattern);
    if (pattern == nullptr) return nullptr;
    const FunctionType& type = *pattern->function_type();
    if (arguments.size() > type.parameters.size() && !type.variadic) return nullptr;
    if (given != nullptr && given->size() > t.parameters.size()) return nullptr;
    Deduction deduction(unit_.arena, t, given);
    for (std::size_t i = 0; i < std::min(arguments.size(), type.parameters.size()); ++i) {
        QualifiedType wanted = type.parameters[i], there = arguments[i]->type;
        if (arguments[i]->kind == ExpressionKind::Overloaded) continue;
        if (const auto* const r = as<ReferenceType>(wanted.type)) {
            wanted = r->to;
        } else {
            // (as a value: an array is a pointer, and const is nothing)
            if (const auto* const a = as<ArrayType>(there.type)) {
                QualifiedType element = a->element;
                element.qualifiers.is_const |= there.qualifiers.is_const;
                if (there.qualifiers.distance != Distance::Default)
                    element.qualifiers.distance = there.qualifiers.distance;
                there = unit_.types.pointer_to(element);
            } else if (there->is_function()) {
                there = unit_.types.pointer_to(there.type);
            }
            there.qualifiers = {};
        }
        if (as<TemplateParameterType>(wanted.type) != nullptr) there.qualifiers.distance = Distance::Default;
        if (!deduction.fits(wanted, there)) return nullptr;
    }
    if (!deduction.is_whole()) return nullptr;
    for (const TemplateDeclaration::Made& m : t.made)
        if (are_same(m.arguments, deduction.found())) return static_cast<FunctionDeclaration*>(m.declaration);
    const auto only = declared_only_.find(&t);
    const TokenRange tokens = !t.body.empty() ? t.body : only != declared_only_.end() ? only->second : TokenRange{};
    if (tokens.empty()) return nullptr;
    auto* const f = p.make<FunctionDeclaration>(pattern->at);
    f->name = t.name;
    f->scope = t.scope;
    f->linkage = Linkage::Cpp;
    f->made_from = &t;
    f->template_arguments = deduction.found();
    f->op = pattern->op;
    f->special = pattern->special;
    t.made.push_back({f->template_arguments, f, false});
    read_made_head(p, t, *f, tokens);
    if (!t.body.empty()) read_made_body(p, t, t.made.back());
    return f;
}

// The declaration of a template's function once more, for its arguments.
void Cplusplus::read_made_head(Parser& p, TemplateDeclaration& t, FunctionDeclaration& f, TokenRange tokens) {
    const Parser::InScope in(p, bound(t.parameters, f.template_arguments, t.scope));
    const Parser::Replay again(p, tokens);
    const Specifiers s = p.parse_specifiers();
    const Declarator d = p.parse_declarator(s, DeclaratorUse::Named);
    f.type = d.type;
    if (d.special == SpecialMember::Conversion) {
        FunctionType changed = *f.function_type();
        changed.result = d.converts_to;
        f.type = unit_.types.function(changed);
    }
    f.parameters = d.parameters;
    f.is_inline = s.is_inline;
    f.storage = s.storage;
    f.order = p.numbered();
}

void Cplusplus::read_made_body(Parser& p, TemplateDeclaration& t, const TemplateDeclaration::Made& made) {
    auto* const f = as<FunctionDeclaration>(made.declaration);
    if (f == nullptr || made.is_written) return;
    Scope* const scope = bound(t.parameters, f->template_arguments, t.scope);
    read_made_head(p, t, *f, t.body);
    const Parser::InScope in(p, scope);
    const Parser::Replay again(p, t.body);
    while (!p.at(Mark::LeftBrace) && !p.peek().is_end()) {
        if (p.at(Mark::LeftParenthesis))
            p.skip_brackets();
        else
            p.take();
    }
    when_used_.push_back({f, skip_body(p), scope});
}

} // namespace cb::build::front::cplusplus
