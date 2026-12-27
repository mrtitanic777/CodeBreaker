#include <algorithm>

#include "sema_internal.hpp"

namespace cb::translate::frontends::swift {

using Impl = Sema::Impl;

// ---- blocks

ty::Body Impl::block(const swift::Body& body) {
    Ends* const all = std::exchange(ends, nullptr);
    Scoped scope(*this);
    ty::Body out;
    declare_local_functions(body);
    for (const Stmt* s : body)
        if (all != nullptr && s == body.back()) last_of_branch(*s, out, *all);
        else statement(*s, out);
    if (all != nullptr && body.empty()) throw Error("a branch without a value");
    return out;
}

void Impl::declare_local_functions(const swift::Body& body) {
    for (const Stmt* s : body)
        if (const auto* d = std::get_if<DeclStmt>(&s->form))
            if (const auto* f = std::get_if<FunctionDecl>(&d->decl->form)) {
                ty::Function* made;
                if (generic_names(*f).empty()) made = local_function(*d->decl, *f, names);
                else {   // (one is made for each set of types it is used with)
                    made = arena.make<ty::Function>();
                    made->name = f->name;
                    made->decl = d->decl;
                    made->local = true;
                    local_places[made] = {places, scopes, shorthand, names};
                }
                locals[d->decl] = made;
                bind(f->name, made);
            }
    for (const Stmt* s : body)   // (each knows the others)
        if (const auto* d = std::get_if<DeclStmt>(&s->form); d != nullptr && locals.contains(d->decl))
            if (const auto at = local_places.find(locals.at(d->decl)); at != local_places.end()) at->second.scopes = scopes;
}
ty::Function* Impl::local_instance(ty::Function* generic, const std::vector<ty::Type>& args) {
    const Key key{generic, nullptr, "local", args};
    if (const auto at = functions.find(key); at != functions.end()) return at->second;
    const LocalPlace there = local_places.at(generic);
    const auto& f = std::get<FunctionDecl>(generic->decl->form);
    TypeNames inside = there.names;
    const auto generics = generic_names(f);
    for (std::size_t i = 0; i < generics.size(); ++i) inside.known[generics[i]] = args[i];
    struct Back {
        Impl& i;
        LocalPlace was;
        ~Back() {
            i.places = std::move(was.places);
            i.scopes = std::move(was.scopes);
            i.shorthand = std::move(was.shorthand);
            i.names = std::move(was.names);
        }
    } back{*this, {std::move(places), std::move(scopes), std::move(shorthand), std::move(names)}};
    places = there.places;
    scopes = there.scopes;
    shorthand = there.shorthand;
    names = inside;
    ty::Function* out = local_function(*generic->decl, f, inside);
    functions[key] = out;
    check_local(*generic->decl, out);
    return out;
}
ty::Function* Impl::local_function(const Decl& d, const FunctionDecl& f, const TypeNames& inside) {
    if (f.async) fail(d.at, "async functions are not supported yet");
    auto* out = arena.make<ty::Function>();
    out->id = ++next_id;
    out->name = f.name;
    out->decl = &d;
    out->is_static = true;
    out->local = true;
    out->throws = f.throws;
    out->owner = places.back().owner();
    out->has_body = true;
    for (std::size_t i = 0; i < f.params.size(); ++i) {
        const Param& p = f.params[i];
        const Type* t = p.type;
        bool inout = false;
        const auto some = inside.known.find("some#" + std::to_string(i));
        while (const auto* q = std::get_if<QualifiedType>(&t->form)) {
            inout |= q->word == "inout";
            t = q->of;
        }
        auto* v = arena.make<ty::Variable>();
        v->name = p.name;
        v->type = some != inside.known.end() ? some->second : resolve(*t, inside);
        if (p.variadic) v->type = prelude("Array", {v->type});
        v->constant = !inout;
        v->parameter = true;
        v->by_address = inout;
        v->implicit = unwraps_itself(p.type);
        v->owner = out;
        v->id = ++next_id;
        out->params.push_back(v);
    }
    out->result = f.result != nullptr ? resolve(*f.result, inside) : void_();
    out->implicit = unwraps_itself(f.result);
    return out;
}
void Impl::check_local(const Decl& d, ty::Function* f) {
    const auto& written = std::get<FunctionDecl>(d.form);
    if (!written.body) fail(d.at, "the function '" + f->name + "' has no body");
    Scoped scope(*this);
    for (ty::Variable* p : f->params)
        if (p->name != "_") bind(p->name, p);
    auto hidden = std::move(shorthand);
    shorthand.clear();
    places.push_back({.function = f, .result = f->result, .throws = f->throws});
    const Expr* only = is_void(f->result) ? nullptr : only_value(*written.body);
    if (only != nullptr) f->body.push_back(stmt_node(d.at, ty::ReturnS{check_to(*only, f->result)}));
    else f->body = block(*written.body);
    places.pop_back();
    shorthand = std::move(hidden);
}

void Impl::can_throw(Position at, bool needs_try) {
    if (places.empty()) fail(at, "an error cannot be thrown here");
    const Place& p = places.back();
    if (needs_try && p.tries == 0) fail(at, "'try' expected: this call can throw an error");
    if (p.catches > 0) return;
    if (p.closure != nullptr) {
        if (!p.throws) fail(at, "this closure must not throw an error");
        if (!closure_throws.empty()) closure_throws.back() = true;
    } else if (!p.function->throws && p.function->role != ty::Role::Main) fail(at, "the error thrown here is not caught, and the function is not marked 'throws'");
}

// ---- declarations

void Impl::declaration(Position at, const Decl& d, ty::Body& out) {
    const bool top = places.size() == 1 && places[0].function != nullptr && places[0].function->role == ty::Role::Main && scopes.size() == 2;
    if (std::holds_alternative<ImportDecl>(d.form) || std::holds_alternative<OperatorDecl>(d.form) || std::holds_alternative<TypeDecl>(d.form)) return;
    if (std::holds_alternative<FunctionDecl>(d.form)) {
        if (top) return;
        if (const auto generic = local_places.find(locals.at(&d)); generic != local_places.end()) generic->second = {places, scopes, shorthand, names};
        else check_local(d, locals.at(&d));
        return;
    }
    const auto* v = std::get_if<VariableDecl>(&d.form);
    if (v == nullptr) {
        if (top) return;
        fail(at, "this declaration inside a function is not supported yet");
    }
    for (const VariableBinding& b : v->bindings) {
        if (has_accessors(b)) {
            if (!top || v->bindings.size() != 1) fail(at, "a variable with 'get' or 'didSet' inside a function is not supported yet");
            if (b.initial != nullptr) {   // (it has its first value from here on)
                const auto& name = std::get<BindPattern>(b.pattern->form).name;
                const ty::Expr* place = static_member(at, nominal(top_level), name, nullptr);
                if (const auto* o = std::get_if<ty::ObservedE>(&place->form)) place = o->place;
                out.push_back(stmt_node(at, ty::ExprS{node(at, void_(), ty::IntrinsicE{"discard", {place}, nullptr})}));
            }
            continue;
        }
        ty::Type type = b.type != nullptr ? resolve(*b.type, names) : nullptr;
        const ty::Expr* value = nullptr;
        if (b.initial != nullptr) {
            value = type != nullptr ? check_to(*b.initial, type) : check(*b.initial);
            if (type == nullptr) type = value->type;
        }
        if (type == nullptr) fail(at, "this variable needs a type or a value");
        const bool weak = has_modifier(d, "weak"), unowned = has_modifier(d, "unowned");
        if (weak && !is_optional(type)) {
            type = optional(type);
            if (value != nullptr) value = coerce(value, type);
        }
        const ty::Pattern* p = pattern(*b.pattern, type);
        if (auto* one = std::get_if<ty::BindP>(&p->form)) {
            one->variable->weak = weak;
            one->variable->unowned = unowned;
            one->variable->implicit = unwraps_itself(b.type);
            one->variable->declared_empty = value == nullptr;
            if (value == nullptr && !v->constant && is_optional(type)) value = node(at, type, ty::CaseE{0, {}});
        } else if (value == nullptr) fail(at, "these variables need a value");
        if (top)
            for (auto& [name, what] : scopes.back())
                if (auto* x = std::get_if<ty::Variable*>(&what); x != nullptr && !(*x)->global) {
                    (*x)->global = true;
                    top_variables[name] = *x;
                }
        out.push_back(stmt_node(at, ty::VariableS{p, value}));
    }
}

// ---- statements

std::vector<ty::Condition> Impl::conditions(const std::vector<Condition>& list) {
    std::vector<ty::Condition> out;
    for (const Condition& c : list) {
        if (c.pattern == nullptr) {
            out.push_back({check_to(*c.value, bool_()), nullptr});
            continue;
        }
        const ty::Expr* v = nullptr;
        if (c.value != nullptr) v = check(*c.value, c.type != nullptr ? (c.unwraps ? optional(resolve(*c.type, names)) : resolve(*c.type, names)) : nullptr);
        else if (const auto* b = std::get_if<BindPattern>(&c.pattern->form)) v = check(*arena.make<Expr>(Expr{c.pattern->at, NameExpr{b->name, {}}}));
        else fail(c.pattern->at, "a value expected");
        if (!c.unwraps) {
            out.push_back({v, pattern(*c.pattern, v->type)});
            continue;
        }
        if (!is_optional(v->type)) fail(v->at, "'if let' and 'guard let' are for a value that may be nil, and this is " + ty::to_text(v->type));
        const ty::Pattern* inner = pattern(*c.pattern, v->type->args[0]);
        out.push_back({v, pattern_node(c.pattern->at, v->type, ty::CaseP{1, {inner}})});
    }
    return out;
}

// ---- `if` and `switch` as values

namespace {
bool gives_value(const swift::Body& body);
// every way through it ends in a value (or in `throw`)
bool gives_value(const Stmt& s) {
    if (std::holds_alternative<ExprStmt>(s.form) || std::holds_alternative<ThrowStmt>(s.form)) return true;
    if (const auto* i = std::get_if<IfStmt>(&s.form)) return i->otherwise && gives_value(i->then) && gives_value(*i->otherwise);
    if (const auto* w = std::get_if<SwitchStmt>(&s.form)) return !w->cases.empty() && std::ranges::all_of(w->cases, [](const SwitchCase& c) { return gives_value(c.body); });
    return false;
}
bool gives_value(const swift::Body& body) { return body.size() == 1 && gives_value(*body[0]); }
}  // namespace

const Expr* Impl::only_value(const swift::Body& body) {
    if (body.size() != 1) return nullptr;
    if (const auto* e = std::get_if<ExprStmt>(&body[0]->form)) return e->value;
    if (!std::holds_alternative<IfStmt>(body[0]->form) && !std::holds_alternative<SwitchStmt>(body[0]->form)) return nullptr;
    return gives_value(*body[0]) ? arena.make<Expr>(Expr{body[0]->at, BranchExpr{body[0]}}) : nullptr;
}

void Impl::last_of_branch(const Stmt& s, ty::Body& out, Ends& all) {
    if (std::holds_alternative<IfStmt>(s.form) || std::holds_alternative<SwitchStmt>(s.form)) {
        ends = &all;
        return statement(s, out);
    }
    const auto* e = std::get_if<ExprStmt>(&s.form);
    if (e == nullptr) return statement(s, out);
    const bool follows = all.expected == nullptr && !all.made.empty() && literal(*e->value);
    const ty::Expr* v = check(*e->value, follows ? std::get<ty::AssignE>(all.made[0]->form).value->type : all.expected);
    if (is_never(v->type)) return out.push_back(stmt_node(s.at, ty::ExprS{v}));
    auto* given = arena.make<ty::Expr>(ty::Expr{s.at, void_(), ty::AssignE{nullptr, v}});
    all.made.push_back(given);
    out.push_back(stmt_node(s.at, ty::ExprS{given}));
}

const ty::Expr* Impl::branches(const Expr& e, const BranchExpr& b, ty::Type expected) {
    if (!gives_value(*b.of)) {
        const auto* i = std::get_if<IfStmt>(&b.of->form);
        if (i != nullptr && !i->otherwise) fail(e.at, "an 'if' that gives a value needs an 'else'");
    }
    ty::Variable* r = new_variable("", void_(), false);
    r->declared_empty = r->assigned = true;
    Ends all{expected != nullptr && !open(expected) ? expected : nullptr, {}};
    ty::Body body;
    ends = &all;
    statement(*b.of, body);
    ends = nullptr;
    const auto value_of = [](const ty::Expr* x) { return std::get<ty::AssignE>(x->form).value; };
    if (all.made.empty()) fail(e.at, "no branch gives a value");
    r->type = value_of(all.made[0])->type;
    if (all.expected != nullptr && std::ranges::all_of(all.made, [&](const ty::Expr* x) { return try_coerce(value_of(x), all.expected) != nullptr; })) r->type = all.expected;
    else
        for (const ty::Expr* x : all.made)
            if (const ty::Type t = value_of(x)->type; std::ranges::all_of(all.made, [&](const ty::Expr* y) { return try_coerce(value_of(y), t) != nullptr; })) r->type = t;
    const bool nothing = is_void(r->type);
    for (ty::Expr* x : all.made) {
        auto& given = std::get<ty::AssignE>(x->form);
        if (nothing) {
            const ty::Expr* v = given.value;
            x->form = ty::IntrinsicE{"discard", {v}, nullptr};
            continue;
        }
        given.value = coerce(given.value, r->type);
        given.target = node(x->at, r->type, ty::VariableE{r});
    }
    if (nothing) return node(e.at, void_(), ty::SequenceE{std::move(body), nullptr});
    body.insert(body.begin(), stmt_node(e.at, ty::VariableS{pattern_node(e.at, r->type, ty::BindP{r}), nullptr}));
    return node(e.at, r->type, ty::SequenceE{std::move(body), node(e.at, r->type, ty::VariableE{r})});
}

void Impl::statement(const Stmt& s, ty::Body& out) {
    Ends* const all = std::exchange(ends, nullptr);
    const Position at = s.at;
    const auto add = [&](auto form) { out.push_back(stmt_node(at, std::move(form), s.label)); };
    if (const auto* e = std::get_if<ExprStmt>(&s.form)) add(ty::ExprS{check(*e->value)});
    else if (const auto* d = std::get_if<DeclStmt>(&s.form)) declaration(at, *d->decl, out);
    else if (const auto* i = std::get_if<IfStmt>(&s.form)) {
        ty::IfS r;
        {
            Scoped scope(*this);
            r.conditions = conditions(i->conditions);
            ends = all;
            r.then = block(i->then);
        }
        ends = i->otherwise ? all : nullptr;
        if (i->otherwise) r.otherwise = block(*i->otherwise);
        add(std::move(r));
    } else if (const auto* g = std::get_if<GuardStmt>(&s.form)) {
        ty::GuardS r;
        r.otherwise = block(g->otherwise);
        r.conditions = conditions(g->conditions);
        add(std::move(r));
    } else if (const auto* w = std::get_if<WhileStmt>(&s.form)) {
        Scoped scope(*this);
        ty::WhileS r;
        r.conditions = conditions(w->conditions);
        r.body = block(w->body);
        add(std::move(r));
    } else if (const auto* p = std::get_if<RepeatStmt>(&s.form)) {
        ty::RepeatS r;
        r.body = block(p->body);
        r.condition = check_to(*p->condition, bool_());
        add(std::move(r));
    } else if (const auto* f = std::get_if<ForStmt>(&s.form)) for_statement(s, *f, out);
    else if (const auto* k = std::get_if<SwitchStmt>(&s.form)) {
        ends = all;
        switch_statement(s, *k, out);
    }
    else if (const auto* o = std::get_if<DoStmt>(&s.form)) do_statement(s, *o, out);
    else if (const auto* l = std::get_if<DeferStmt>(&s.form)) add(ty::DeferS{block(l->body)});
    else if (const auto* r = std::get_if<ReturnStmt>(&s.form)) {
        Place& here = places.back();
        if (here.function != nullptr && here.function->role == ty::Role::Main) fail(at, "'return' belongs in a function");
        const bool init = here.function != nullptr && here.function->role == ty::Role::Initializer;
        if (r->value == nullptr) {
            if (here.result == nullptr) here.result = void_();
            else if (!init && !is_void(here.result)) fail(at, "this function gives " + ty::to_text(here.result) + ": 'return' needs a value");
            add(ty::ReturnS{});
        } else {
            if (init && (!here.function->failable || !std::holds_alternative<NilLiteral>(r->value->form))) fail(at, "an initialiser returns no value");
            const ty::Expr* v = here.result != nullptr ? check_to(*r->value, here.result) : check(*r->value);
            if (places.back().result == nullptr) places.back().result = v->type;
            add(ty::ReturnS{v});
        }
    } else if (const auto* t = std::get_if<ThrowStmt>(&s.form)) {
        const ty::Expr* v = check_to(*t->value, error_());
        can_throw(at, false);
        add(ty::ThrowS{v});
    } else if (const auto* b = std::get_if<BreakStmt>(&s.form)) add(ty::LeaveS{ty::LeaveS::Kind::Break, b->label});
    else if (const auto* c = std::get_if<ContinueStmt>(&s.form)) add(ty::LeaveS{ty::LeaveS::Kind::Continue, c->label});
    else add(ty::LeaveS{ty::LeaveS::Kind::Fallthrough, std::nullopt});
}

void Impl::for_statement(const Stmt& s, const ForStmt& f, ty::Body& out) {
    const ty::Expr* sequence = opened(check(*f.sequence));
    Scoped scope(*this);
    const auto finish = [&](auto& r) {
        if (f.where != nullptr) r.where = check_to(*f.where, bool_());
        r.body = block(f.body);
        out.push_back(stmt_node(s.at, std::move(r), s.label));
    };
    const bool closed = is(sequence->type, "ClosedRange");
    if (const auto* m = std::get_if<ty::MakeE>(&sequence->form); m != nullptr && (closed || is(sequence->type, "Range")) && ty::is_integer(prim(sequence->type->args[0]))) {
        const auto* b = std::get_if<BindPattern>(&f.pattern->form);
        if (b != nullptr || std::holds_alternative<AnyPattern>(f.pattern->form)) {
            ty::RangeS r;
            r.low = m->fields[0];
            r.high = m->fields[1];
            r.closed = closed;
            if (b != nullptr) {
                r.variable = new_variable(b->name, sequence->type->args[0], !b->variable);
                bind(b->name, r.variable);
            }
            return finish(r);
        }
    }
    const auto ask = [&](const ty::Expr* object, const std::string& name) {
        std::vector<Candidate> list;
        for (const Found& x : members(object->type, name, false))
            if (x.member->kind == ty::MemberKind::Function)
                list.push_back({.decl = x.member->decl, .function = &std::get<FunctionDecl>(x.member->decl->form), .member = x.member, .self = x.self, .distance = x.distance, .object = object});
        if (list.empty()) fail(f.sequence->at, "a value of type " + ty::to_text(sequence->type) + " cannot be gone through with 'for'");
        return pick(f.sequence->at, name, list, {}, 0, nullptr);
    };
    ty::ForS r;
    r.made = ask(sequence, "makeIterator");
    r.iterator = new_variable("", r.made->type, false);
    r.next = ask(node(s.at, r.iterator->type, ty::VariableE{r.iterator}), "next");
    if (!is_optional(r.next->type)) fail(f.sequence->at, "'next' of " + ty::to_text(r.iterator->type) + " gives no optional");
    r.pattern = pattern(*f.pattern, r.next->type->args[0]);
    finish(r);
}

void Impl::switch_statement(const Stmt& s, const SwitchStmt& w, ty::Body& out) {
    Ends* const all = std::exchange(ends, nullptr);
    ty::SwitchS r;
    r.subject = check(*w.subject);
    for (const SwitchCase& c : w.cases) {
        Scoped scope(*this);
        ty::SwitchS::Arm arm;
        arm.is_default = c.is_default;
        std::map<std::string, ty::Variable*, std::less<>> shared;
        for (const CaseItem& i : c.items) {
            Scoped inner(*this);
            const ty::Pattern* p = pattern(*i.pattern, r.subject->type);
            // `case .a(let x), .b(let x)`: one `x`
            for (auto& [name, what] : scopes.back())
                if (auto* v = std::get_if<ty::Variable*>(&what)) {
                    const auto [at, fresh] = shared.try_emplace(name, *v);
                    if (!fresh) {
                        if (at->second->type != (*v)->type) fail(i.pattern->at, "'" + name + "' has not the same type in each pattern");
                        rebind(p, *v, at->second);
                        *v = at->second;
                    }
                }
            arm.items.push_back({p, i.where != nullptr ? check_to(*i.where, bool_()) : nullptr});
        }
        for (const auto& [name, v] : shared) bind(name, v);
        ends = all;
        arm.body = block(c.body);
        r.arms.push_back(std::move(arm));
    }
    out.push_back(stmt_node(s.at, std::move(r), s.label));
}
void Impl::rebind(const ty::Pattern* p, const ty::Variable* from, ty::Variable* to) {
    if (const auto* b = std::get_if<ty::BindP>(&p->form)) {
        if (b->variable == from) const_cast<ty::BindP*>(b)->variable = to;   // (the pattern was made just now, and nobody else holds it)
    } else if (const auto* t = std::get_if<ty::TupleP>(&p->form)) {
        for (const ty::Pattern* e : t->elements) rebind(e, from, to);
    } else if (const auto* c = std::get_if<ty::CaseP>(&p->form)) {
        for (const ty::Pattern* e : c->values) rebind(e, from, to);
    } else if (const auto* k = std::get_if<ty::CastP>(&p->form); k != nullptr && k->of != nullptr) rebind(k->of, from, to);
}

void Impl::do_statement(const Stmt& s, const DoStmt& d, ty::Body& out) {
    ty::DoS r;
    r.error = error_();
    const bool all = std::ranges::any_of(d.catches, [](const CatchClause& c) {
        if (c.items.empty()) return true;
        const Pattern* p = c.items[0].pattern;
        return c.items[0].where == nullptr && (std::holds_alternative<BindPattern>(p->form) || std::holds_alternative<AnyPattern>(p->form));
    });
    const std::size_t here = places.size() - 1;
    if (all) ++places[here].catches;
    r.body = block(d.body);
    if (all) --places[here].catches;
    for (const CatchClause& c : d.catches) {
        const std::size_t times = std::max<std::size_t>(1, c.items.size());
        for (std::size_t i = 0; i < times; ++i) {
            Scoped scope(*this);
            ty::DoS::Clause k;
            if (c.items.empty()) {
                ty::Variable* e = new_variable("error", r.error, true);
                bind("error", e);
                k.pattern = pattern_node(s.at, r.error, ty::BindP{e});
            } else {
                k.pattern = pattern(*c.items[i].pattern, r.error);
                if (c.items[i].where != nullptr) k.where = check_to(*c.items[i].where, bool_());
            }
            k.body = block(c.body);
            r.clauses.push_back(std::move(k));
        }
    }
    out.push_back(stmt_node(s.at, std::move(r), s.label));
}

// ---- patterns

const ty::Pattern* Impl::pattern(const Pattern& p, ty::Type type) {
    const Position at = p.at;
    if (std::holds_alternative<AnyPattern>(p.form)) return pattern_node(at, type, ty::AnyP{});
    if (const auto* b = std::get_if<BindPattern>(&p.form)) {
        ty::Variable* v = new_variable(b->name, type, !b->variable);
        bind(b->name, v);
        return pattern_node(at, type, ty::BindP{v});
    }
    if (const auto* t = std::get_if<TuplePattern>(&p.form)) {
        if (t->elements.size() == 1) return pattern(*t->elements[0].second, type);
        if (type->form != ty::TypeForm::Tuple || type->args.size() != t->elements.size()) fail(at, "this pattern is of " + std::to_string(t->elements.size()) + " values, and the value is " + ty::to_text(type));
        ty::TupleP out;
        for (std::size_t i = 0; i < t->elements.size(); ++i) out.elements.push_back(pattern(*t->elements[i].second, type->args[i]));
        return pattern_node(at, type, std::move(out));
    }
    if (const auto* c = std::get_if<CasePattern>(&p.form)) return case_pattern(p, *c, type);
    if (const auto* o = std::get_if<OptionalPattern>(&p.form)) {
        if (!is_optional(type)) fail(at, "'?' is for a value that may be nil, and this is " + ty::to_text(type));
        return pattern_node(at, type, ty::CaseP{1, {pattern(*o->of, type->args[0])}});
    }
    if (const auto* i = std::get_if<IsPattern>(&p.form)) return pattern_node(at, type, ty::CastP{resolve(*i->type, names), nullptr});
    if (const auto* a = std::get_if<AsPattern>(&p.form)) {
        const ty::Type to = resolve(*a->type, names);
        return pattern_node(at, type, ty::CastP{to, pattern(*a->of, to)});
    }
    const Expr& value = *std::get<ValuePattern>(p.form).value;
    if (std::holds_alternative<NilLiteral>(value.form)) {
        if (!is_optional(type)) fail(at, "a value of type " + ty::to_text(type) + " is never nil");
        return pattern_node(at, type, ty::CaseP{0, {}});
    }
    if (type->form == ty::TypeForm::Existential) {   // `catch Failure.missing`
        const ty::Expr* v = check(value);
        if (v->type != type) return pattern_node(at, type, ty::CastP{v->type, test(at, value, v->type)});
    }
    return test(at, value, type);
}

const ty::Pattern* Impl::case_pattern(const Pattern& p, const CasePattern& c, ty::Type type) {
    const Position at = p.at;
    ty::Type of = type;
    if (c.of != nullptr) {
        ty::Type named = resolve_open(*c.of);
        if (open(named)) {   // `Optional.none`, `Tree.leaf`
            ty::Type t = type;
            if (t->form == ty::TypeForm::Nominal && t->nominal != named->nominal && is_optional(t)) t = t->args[0];
            if (t->form != ty::TypeForm::Nominal || t->nominal != named->nominal) fail(at, "this pattern is of " + ty::to_text(named) + ", and the value is " + ty::to_text(type));
            named = t;
        }
        if (named != type && type->form == ty::TypeForm::Existential) {
            const Pattern inner{p.at, CasePattern{nullptr, c.name, c.values}};
            return pattern_node(at, type, ty::CastP{named, case_pattern(inner, std::get<CasePattern>(inner.form), named)});
        }
        of = named;
    }
    const auto find = [&](ty::Type t) -> const ty::Member* {
        if (t->form == ty::TypeForm::Nominal)
            for (const ty::Member& m : t->nominal->members)
                if (m.kind == ty::MemberKind::Case && m.name == c.name) return &m;
        return nullptr;
    };
    const ty::Member* m = find(of);
    if (is_optional(type) && (of != type || m == nullptr)) return pattern_node(at, type, ty::CaseP{1, {case_pattern(p, c, type->args[0])}});
    if (of != type) fail(at, "this pattern is of " + ty::to_text(of) + ", and the value is " + ty::to_text(type));
    if (m == nullptr) {
        if (c.values) fail(at, ty::to_text(type) + " has no case '" + c.name + "'");
        return test(at, *arena.make<Expr>(Expr{at, ImplicitMember{c.name}}), type);   // (a static value: compared)
    }
    ty::CaseP out{m->index, {}};
    if (c.values) {
        const auto& values = layout(type).cases[m->index].values;
        const auto& written = c.values->elements;
        if (written.size() == 1 && values.size() > 1) {
            if (!std::holds_alternative<AnyPattern>(written[0].second->form)) fail(at, "the case '" + c.name + "' holds " + std::to_string(values.size()) + " values: name each");
        } else {
            if (written.size() != values.size()) fail(at, "the case '" + c.name + "' holds " + std::to_string(values.size()) + " values, not " + std::to_string(written.size()));
            for (std::size_t i = 0; i < values.size(); ++i) out.values.push_back(pattern(*written[i].second, values[i]));
        }
    }
    return pattern_node(at, type, std::move(out));
}

// A value equal to an expression, or in the range it is.
const ty::Pattern* Impl::test(Position at, const Expr& value, ty::Type type) {
    ty::Variable* subject = new_variable("", type, true);
    const ty::Expr* s = node(at, type, ty::VariableE{subject});
    const auto done = [&](const ty::Expr* t) { return pattern_node(at, type, ty::TestP{subject, t}); };
    const auto* pre = std::get_if<PrefixExpr>(&value.form);
    const auto* post = std::get_if<PostfixExpr>(&value.form);
    if (pre != nullptr && (pre->op == "..<" || pre->op == "...")) return done(operate(at, pre->op == "..." ? "<=" : "<", s, check_to(*pre->of, type), nullptr));
    if (post != nullptr && post->op == "...") return done(operate(at, ">=", s, check_to(*post->of, type), nullptr));
    if (const auto* b = std::get_if<BinaryExpr>(&value.form); b != nullptr && (b->op == "..<" || b->op == "...")) {
        const ty::Expr* low = operate(at, ">=", s, check_to(*b->left, type), nullptr);
        const ty::Expr* high = operate(at, b->op == "..." ? "<=" : "<", s, check_to(*b->right, type), nullptr);
        return done(node(at, bool_(), ty::PrimitiveE{ty::Op::Both, low, high}));
    }
    const ty::Expr* v = check(value, type);
    if ((is(v->type, "Range") || is(v->type, "ClosedRange")) && v->type != type) {
        const auto end = [&](std::uint32_t i) { return node(at, v->type->args[0], ty::FieldE{v, i, false, false}); };
        const ty::Expr* low = operate(at, ">=", s, end(0), nullptr);
        return done(node(at, bool_(), ty::PrimitiveE{ty::Op::Both, low, operate(at, is(v->type, "ClosedRange") ? "<=" : "<", s, end(1), nullptr)}));
    }
    return done(equal(at, s, v));
}

// ---- the program

void Impl::check_function(ty::Function& f) {
    const auto at = pending.find(&f);
    if (at == pending.end() || at->second.checked) return;
    at->second.checked = true;
    if (at->second.body == nullptr) return;
    const swift::Body& written = *at->second.body;
    const Source* source = at->second.source;
    const TypeNames there = at->second.names;
    auto outside = std::move(places);
    places.clear();
    elsewhere(source, there, [&] {
        const Position start = f.decl != nullptr ? f.decl->at : Position{};
        places.push_back({.function = &f, .result = f.role == ty::Role::Initializer ? f.result : f.result, .throws = f.throws});
        for (ty::Variable* p : f.params)
            if (p->name != "_") bind(p->name, p);
        const bool init = f.role == ty::Role::Initializer;
        const bool before = std::exchange(init_called, false);
        const Expr* only = init || is_void(f.result) ? nullptr : only_value(written);
        if (only != nullptr) f.body.push_back(stmt_node(start, ty::ReturnS{check_to(*only, f.result)}));
        else f.body = block(written);
        if (init && is_class(f.self) && !f.convenience && !init_called)
            if (const ty::Type base = base_class(f.self)) {
                ty::CallE own = std::get<ty::CallE>(initialise(start, base, {}, 0, nullptr)->form);
                own.self = coerce(self_value(start), base);
                f.body.push_back(stmt_node(start, ty::ExprS{node(start, void_(), std::move(own))}));
            }
        init_called = before;
        places.pop_back();
        return 0;
    });
    places = std::move(outside);
}

ty::Function* Impl::main_function() {
    auto* f = arena.make<ty::Function>();
    f->id = ++next_id;
    f->name = "main";
    f->role = ty::Role::Main;
    f->is_static = f->has_body = true;
    f->result = void_();
    for (const Source& s : sources) {
        if (s.prelude) continue;
        elsewhere(&s, {}, [&] {
            places.push_back({.function = f, .result = f->result, .throws = true});
            Scoped scope(*this);
            for (const Stmt* st : s.body) statement(*st, f->body);
            places.pop_back();
            return 0;
        });
        for (const Stmt* st : s.body)
            if (const auto* d = std::get_if<DeclStmt>(&st->form); d != nullptr && has_modifier(*d->decl, "@main"))
                elsewhere(&s, {}, [&] {
                    const auto& t = std::get<TypeDecl>(d->decl->form);
                    places.push_back({.function = f, .result = f->result, .throws = true, .tries = 1});
                    const auto* call_ = arena.make<Expr>(Expr{d->decl->at, CallExpr{arena.make<Expr>(Expr{d->decl->at, MemberExpr{arena.make<Expr>(Expr{d->decl->at, NameExpr{to_text(*t.name), {}}}), "main", {}}}), {}, 0}});
                    f->body.push_back(stmt_node(d->decl->at, ty::ExprS{check(*call_)}));
                    places.pop_back();
                    return 0;
                });
    }
    return f;
}

std::vector<ty::Function*> Impl::all_functions() {
    std::vector<ty::Function*> out;
    for (std::size_t i = 0; i < nominals.size(); ++i) {
        const ty::Nominal& n = *nominals[i];
        if (n.of_prelude || !n.param_names.empty() || n.kind == TypeKind::Protocol) continue;
        const ty::Type t = nominal(&n);
        (void)layout(t);
        for (const ty::Member& m : n.members) {
            file = source_of_member(m)->file;
            if (m.kind == ty::MemberKind::Function || m.kind == ty::MemberKind::Initializer) {
                const auto& f = std::get<FunctionDecl>(m.decl->form);
                if (generic_names(f).empty()) out.push_back(instance(m.decl, f, &m, t, names_in(m, t), {}));
            } else if (m.kind == ty::MemberKind::Variable || m.kind == ty::MemberKind::Subscript)
                for (const char* kind : {"get", "set", "willSet", "didSet"})
                    if (ty::Function* f = accessor(m, t, kind)) out.push_back(f);
        }
    }
    for (const auto& [name, d] : top_functions) {
        const auto& f = std::get<FunctionDecl>(d->form);
        if (!source_of.at(d)->prelude && generic_names(f).empty()) out.push_back(instance(d, f, nullptr, nullptr, {}, {}));
    }
    return out;
}

// ---- values of a protocol, and classes' tables

const std::vector<ty::Requirement>& Impl::requirements_of(ty::Type t) {
    if (const auto at = requirement_lists.find(t); at != requirement_lists.end()) return at->second;
    std::vector<ty::Requirement> out;
    for (const ty::Nominal* p : protocols_of(t))
        for (const ty::Member& m : p->members) {
            if (m.extension != nullptr || m.is_static) continue;
            const auto add = [&](ty::Role role, ty::Type type) { out.push_back({p, &m, role, static_cast<std::uint32_t>(out.size()), type}); };
            const TypeNames there = names_in(m, t);
            const std::string_view before = std::exchange(file, source_of_member(m)->file);
            if (m.kind == ty::MemberKind::Variable) {
                ty::Type of = nullptr;
                try {
                    of = resolve(*m.binding->type, there);
                } catch (const ParseError&) {}
                add(ty::Role::Getter, of == nullptr ? nullptr : function({}, of, false));
                if (std::ranges::any_of(m.binding->accessors, [](const Accessor& a) { return a.kind == "set"; })) add(ty::Role::Setter, of == nullptr ? nullptr : function({of}, void_(), false));
            } else if (m.kind == ty::MemberKind::Function) {
                const auto& f = std::get<FunctionDecl>(m.decl->form);
                ty::Type type = nullptr;
                try {
                    std::vector<ty::Type> params;
                    std::vector<bool> inout;
                    bool of_self = !f.generics.params.empty();
                    for (const Param& q : f.params) {
                        of_self |= to_text(*q.type).find("Self") != std::string::npos;
                        const Type* w = q.type;
                        bool in = false;
                        while (const auto* x = std::get_if<QualifiedType>(&w->form)) {
                            in |= x->word == "inout";
                            w = x->of;
                        }
                        params.push_back(resolve(*w, there));
                        inout.push_back(in);
                    }
                    if (!of_self) type = function(std::move(params), f.result != nullptr ? resolve(*f.result, there) : void_(), f.throws, std::move(inout));
                } catch (const ParseError&) {}
                add(ty::Role::Method, type);
            }
            file = before;
        }
    return requirement_lists[t] = std::move(out);
}

const ty::Function* Impl::witness(ty::Type type, const ty::Requirement& r) {
    for (const Found& f : members(type, r.member->name, false)) {
        const ty::Member& m = *f.member;
        if (m.kind != r.member->kind) continue;
        if (r.role == ty::Role::Getter || r.role == ty::Role::Setter) {
            if (m.stored) return nullptr;
            if (ty::Function* a = accessor(m, f.self, r.role == ty::Role::Getter ? "get" : "set")) return a;
            continue;
        }
        const auto &have = std::get<FunctionDecl>(m.decl->form), &want = std::get<FunctionDecl>(r.member->decl->form);
        if (!std::ranges::equal(have.params, want.params, {}, &Param::label, &Param::label) || !have.generics.params.empty()) continue;
        ty::Function* fn = instance(m.decl, have, &m, f.self, names_in(m, f.self), {});
        if (r.type == nullptr || std::ranges::equal(fn->params, r.type->args, [](const ty::Variable* v, ty::Type t) { return v->type == t; })) return fn;
    }
    fail({}, ty::to_text(type) + " says it is " + r.protocol->name + ", and has no '" + r.member->name + "' as it asks for");
}

// ---- the way in

Sema::Sema(Arena& arena, std::vector<Source> sources) : impl_(std::make_unique<Impl>(arena, std::move(sources))) {}
Sema::~Sema() = default;
ty::Function* Sema::main() { return impl_->main_function(); }
void Sema::check_all() {
    for (ty::Function* f : impl_->all_functions()) impl_->check_function(*f);
}
void Sema::check(const ty::Function* f) { impl_->check_function(const_cast<ty::Function&>(*f)); }   // (the body is made on demand)
const ty::Layout& Sema::layout(ty::Type t) { return impl_->layout(t); }
const ty::Expr* Sema::initial(ty::Type t, std::uint32_t field) {
    const auto key = std::make_pair(t, field);
    if (const auto at = impl_->field_values.find(key); at != impl_->field_values.end()) return at->second;
    const ty::Field f = impl_->layout(t).fields[field];
    const ty::Expr* value = nullptr;
    if (f.initial != nullptr) {
        value = impl_->elsewhere(impl_->source_of_member(*f.member), impl_->names_in(*f.member, t), [&] { return impl_->check_to(*f.initial, f.type); });
    }
    return impl_->field_values[key] = value;
}
const ty::Expr* Sema::initial(const ty::Global* g) {
    if (const auto at = impl_->global_values.find(g); at != impl_->global_values.end()) return at->second;
    const Impl::GlobalPlace& p = impl_->global_places.at(g);
    const ty::Expr* value = p.binding->initial == nullptr ? nullptr : impl_->elsewhere(p.source, p.names, [&] { return impl_->check_to(*p.binding->initial, g->type); });
    return impl_->global_values[g] = value;
}
bool Sema::conforms(ty::Type t, const ty::Nominal* p) { return impl_->conforms(t, p); }
std::vector<ty::Requirement> Sema::requirements(ty::Type existential) { return impl_->requirements_of(existential); }
const ty::Function* Sema::witness(ty::Type t, const ty::Requirement& r) { return impl_->witness(t, r); }
ty::Type Sema::optional_of(ty::Type t) { return impl_->optional(t); }
ty::Type Sema::void_type() { return impl_->void_(); }
ty::Type Sema::named(std::string_view name, std::vector<ty::Type> args) { return impl_->prelude(name, std::move(args)); }
const ty::Nominal* Sema::protocol(std::string_view name) { return impl_->protocol_named(name); }

const ty::Function* Sema::method(ty::Type t, std::string_view name, std::size_t params) {
    for (const bool of_type : {true, false})
        for (const Impl::Found& f : impl_->members(t, name, of_type)) {
            if (f.member->kind == ty::MemberKind::Variable && params == 0 && !of_type) return f.member->stored ? nullptr : impl_->accessor(*f.member, f.self, "get");
            if (f.member->kind != ty::MemberKind::Function) continue;
            const auto& d = std::get<FunctionDecl>(f.member->decl->form);
            if (d.params.size() != params || !d.generics.params.empty()) continue;
            ty::Function* fn = impl_->instance(f.member->decl, d, f.member, f.self, impl_->names_in(*f.member, f.self), {});
            if (of_type && !std::ranges::all_of(fn->params, [&](const ty::Variable* p) { return p->type == f.self; })) continue;
            return fn;
        }
    return nullptr;
}

std::vector<const ty::Function*> Sema::slots(ty::Type t) {
    std::vector<ty::Type> chain;
    for (ty::Type c = t; c != nullptr; c = impl_->base_class(c)) chain.push_back(c);
    std::vector<const ty::Function*> out;
    for (auto c = chain.rbegin(); c != chain.rend(); ++c)
        for (const ty::Member& m : (*c)->nominal->members) {
            if (!impl_->overridden.contains(m.decl)) continue;
            const auto as_here = [&](std::string_view kind) -> const ty::Function* {   // the lowest class's own
                for (const ty::Type k : chain) {
                    for (const ty::Member& o : k->nominal->members) {
                        if (!same_member(o, m)) continue;
                        if (m.kind == ty::MemberKind::Function) return impl_->instance(o.decl, std::get<FunctionDecl>(o.decl->form), &o, k, impl_->names_in(o, k), {});
                        if (ty::Function* f = impl_->accessor(o, k, kind)) return f;
                    }
                    if (k == *c) break;
                }
                return nullptr;
            };
            if (m.kind == ty::MemberKind::Function) out.push_back(as_here(""));
            else {
                out.push_back(as_here("get"));
                if (impl_->accessor(m, *c, "set") != nullptr) out.push_back(as_here("set"));
            }
        }
    return out;
}
std::uint32_t Sema::slot_of(const ty::Function* f) {
    const auto all = slots(f->self);
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i] == f) return static_cast<std::uint32_t>(i);
    throw Error("the method " + f->name + " has no slot");
}
bool Sema::of_prelude(const ty::Function* f) const {
    const auto s = f->decl != nullptr ? impl_->source_of.find(f->decl) : impl_->source_of.end();
    return s != impl_->source_of.end() && s->second->prelude;
}
bool Sema::is_default_hash(const Decl* d) const {
    const ty::Nominal* p = impl_->protocol_named("Hashable");
    return std::ranges::any_of(p->members, [&](const ty::Member& m) { return m.decl == d; });
}
std::string Sema::module_name() const {
    for (const Source& s : impl_->sources)
        if (!s.prelude) return s.file.substr(0, s.file.find('.'));
    return "main";
}

}  // namespace cb::translate::frontends::swift
