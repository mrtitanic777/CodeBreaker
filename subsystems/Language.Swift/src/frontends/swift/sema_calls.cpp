#include <algorithm>

#include "sema_internal.hpp"

namespace cb::translate::frontends::swift {

using Impl = Sema::Impl;

namespace {

const Type* bare(const Type* t, std::string_view* word = nullptr) {   // the type behind `inout`, `@escaping` ...; `word`: "inout", "some" or "@autoclosure" if it is one
    while (const auto* q = std::get_if<QualifiedType>(&t->form)) {
        if (word != nullptr && (q->word == "inout" || q->word == "some" || q->word == "@autoclosure")) *word = q->word;
        t = q->of;
    }
    return t;
}
bool takes_function(const Type* t) {
    t = bare(t);
    if (const auto* o = std::get_if<OptionalType>(&t->form)) return takes_function(o->of);
    if (const auto* u = std::get_if<TupleTypeForm>(&t->form); u != nullptr && u->elements.size() == 1) return takes_function(u->elements[0].type);
    return std::holds_alternative<FunctionType>(t->form) || std::holds_alternative<NamedType>(t->form);   // (a name may stand for a function's type)
}
}  // namespace

bool unwraps_itself(const Type* t) {
    const auto* o = t != nullptr ? std::get_if<OptionalType>(&bare(t)->form) : nullptr;
    return o != nullptr && o->implicit;
}
// the type parameters of a function: those it names, and one for each `some P`
std::vector<std::string> generic_names(const FunctionDecl& f) {
    std::vector<std::string> out;
    for (const GenericParam& g : f.generics.params) out.push_back(g.name);
    for (std::size_t i = 0; i < f.params.size(); ++i) {
        std::string_view word;
        (void)bare(f.params[i].type, &word);
        if (word == "some") out.push_back("some#" + std::to_string(i));
    }
    return out;
}

// ---- functions with their types known

void Impl::add_self(ty::Function& f) {
    auto* v = arena.make<ty::Variable>();
    v->name = "self";
    v->type = f.self;
    v->constant = !f.mutating && f.role != ty::Role::Initializer;
    v->parameter = true;
    v->owner = &f;
    v->id = ++next_id;
    const bool value = f.self->form == ty::TypeForm::Nominal && f.self->nominal->kind != TypeKind::Class && f.self->nominal->prim == ty::Prim::None;
    f.self_by_address = f.role != ty::Role::Initializer && (f.mutating || value) && !is_class(f.self);
    if (f.role == ty::Role::Initializer) v->parameter = is_class(f.self);
    v->by_address = f.self_by_address;
    f.self_variable = v;
}

ty::Function* Impl::instance(const Decl* d, const FunctionDecl& f, const ty::Member* m, ty::Type self, const TypeNames& outer, std::vector<ty::Type> args) {
    const Key key{d, self, "", args};
    if (const auto at = functions.find(key); at != functions.end()) return at->second;
    const Source* s = source_of.at(d);
    TypeNames inside = outer;
    const auto generics = generic_names(f);
    for (std::size_t i = 0; i < generics.size(); ++i) inside.known[generics[i]] = args[i];
    auto* out = arena.make<ty::Function>();
    functions[key] = out;
    const std::string_view before = std::exchange(file, s->file);
    if (f.async) fail(d->at, "async functions are not supported yet");
    out->id = ++next_id;
    out->decl = d;
    out->name = (self != nullptr ? ty::to_text(self) + "." : "") + (m != nullptr ? m->name : f.name);
    out->is_static = m == nullptr || (m->is_static && m->kind != ty::MemberKind::Initializer);
    out->throws = f.throws;
    out->self = self;
    out->mutating = m != nullptr && m->mutating;
    if (m != nullptr) {
        out->role = m->kind == ty::MemberKind::Initializer ? ty::Role::Initializer : m->kind == ty::MemberKind::Deinitializer ? ty::Role::Deinitializer : ty::Role::Method;
        out->failable = f.kind == FunctionKind::FailableInitializer;
        out->convenience = has_modifier(*d, "convenience") || (m->extension != nullptr && out->role == ty::Role::Initializer);
        if (!out->is_static) add_self(*out);
    }
    for (std::size_t i = 0; i < f.params.size(); ++i) {
        const Param& p = f.params[i];
        std::string_view word;
        const Type* t = bare(p.type, &word);
        auto* v = arena.make<ty::Variable>();
        v->name = p.name;
        v->type = word == "some" ? inside.known.at("some#" + std::to_string(i)) : resolve(*t, inside);
        if (p.variadic) v->type = prelude("Array", {v->type});
        v->constant = word != "inout";
        v->parameter = true;
        v->by_address = word == "inout";
        v->implicit = unwraps_itself(p.type);
        v->owner = out;
        v->id = ++next_id;
        out->params.push_back(v);
    }
    out->result = out->role == ty::Role::Initializer ? (out->failable ? optional(self) : self) : f.result != nullptr ? resolve(*f.result, inside) : void_();
    out->implicit = unwraps_itself(f.result);
    out->has_body = f.body.has_value();
    if (const std::string_view external = attribute(*d, "@_silgen_name"); !external.empty()) {
        out->role = ty::Role::External;
        out->external = external;
    }
    if (!out->has_body && out->role != ty::Role::External) fail(d->at, "the function '" + out->name + "' has no body");
    file = before;
    Pending p;
    p.names = std::move(inside);
    p.body = f.body ? &*f.body : nullptr;
    p.source = s;
    pending[out] = std::move(p);
    return out;
}

ty::Function* Impl::accessor(const ty::Member& m, ty::Type self, std::string_view kind) {
    const FunctionDecl* f = std::get_if<FunctionDecl>(&m.decl->form);
    const std::vector<Accessor>& list = f != nullptr ? f->accessors : m.binding->accessors;
    const auto a = std::ranges::find(list, kind, &Accessor::kind);
    if (a == list.end() || !a->body) {
        const bool plain = f == nullptr && !m.is_static && is_class(self) && (kind == "get" || (kind == "set" && !m.constant));
        const bool computed = std::ranges::find(list, "get", &Accessor::kind) != list.end();
        return plain && !computed && ((m.stored && overridden.contains(m.decl)) || has_modifier(*m.decl, "override")) ? stored_accessor(m, self, kind) : nullptr;
    }
    const Key key{f != nullptr ? static_cast<const void*>(m.decl) : m.binding, self, std::string(kind), {}};
    if (const auto at = functions.find(key); at != functions.end()) return at->second;
    const Source* s = source_of_member(m);
    const TypeNames inside = names_in(m, self);
    auto* out = arena.make<ty::Function>();
    functions[key] = out;
    const std::string_view before = std::exchange(file, s->file);
    if (f != nullptr && !f->generics.params.empty()) fail(m.decl->at, "a subscript with type parameters is not supported yet");
    out->id = ++next_id;
    out->decl = m.decl;
    out->name = ty::to_text(self) + "." + m.name + "." + std::string(kind);
    out->self = self;
    out->is_static = m.is_static;
    out->has_body = true;
    out->role = kind == "get" ? ty::Role::Getter : kind == "unsafeAddress" ? ty::Role::Address : kind == "set" ? ty::Role::Setter : ty::Role::Observer;
    out->mutating = kind != "get" && !has_modifier(*m.decl, "nonmutating");
    if (!out->is_static) add_self(*out);
    const ty::Type value = f != nullptr ? resolve(*f->result, inside) : property_type(m, self);
    const auto add = [&](const std::string& name, ty::Type type) {
        auto* v = arena.make<ty::Variable>();
        v->name = name;
        v->type = type;
        v->constant = v->parameter = true;
        v->owner = out;
        v->id = ++next_id;
        out->params.push_back(v);
    };
    if (f != nullptr)
        for (const Param& p : f->params) add(p.name, resolve(*bare(p.type), inside));
    if (out->role == ty::Role::Setter || out->role == ty::Role::Observer) {
        add(a->param.value_or(kind == "didSet" ? "oldValue" : "newValue"), value);
        out->result = void_();
    } else out->implicit = unwraps_itself(f != nullptr ? f->result : m.binding->type), out->result = kind == "unsafeAddress" ? prelude("UnsafeMutablePointer", {value}) : value;
    file = before;
    Pending p;
    p.names = inside;
    p.body = &*a->body;
    p.source = s;
    pending[out] = std::move(p);
    return out;
}

// A stored property that a class below replaces is read and written through functions, as a computed one is; `override var x { didSet { } }`
// goes through those of the class above.
ty::Function* Impl::stored_accessor(const ty::Member& m, ty::Type self, std::string_view kind) {
    const Key key{m.binding, self, std::string(kind), {}};
    if (const auto at = functions.find(key); at != functions.end()) return at->second;
    auto* out = arena.make<ty::Function>();
    functions[key] = out;
    out->id = ++next_id;
    out->decl = m.decl;
    out->name = ty::to_text(self) + "." + m.name + "." + std::string(kind);
    out->self = self;
    out->has_body = true;
    out->role = kind == "get" ? ty::Role::Getter : ty::Role::Setter;
    out->mutating = kind == "set";
    add_self(*out);
    const ty::Expr* object = node({}, self, ty::VariableE{out->self_variable});
    const ty::Expr* place = nullptr;
    if (m.stored) {
        const std::uint32_t i = *field_index(self, &m);
        const ty::Field& field = layout(self).fields[i];
        place = node({}, field.type, ty::FieldE{object, i, true, field.weak});
    } else {
        const ty::Type base = base_class(self);
        const auto above = members(base, m.name, false);
        const auto outside = std::exchange(places, {});
        place = read_member(m.decl->at, coerce(object, base), base, above.at(0), true);
        places = outside;
    }
    Pending p;
    p.checked = true;
    pending[out] = std::move(p);
    if (kind == "get") {
        out->result = place->type;
        out->body.push_back(stmt_node({}, ty::ReturnS{place}));
        return out;
    }
    const auto variable_ = [&](const char* name, bool parameter) {
        auto* v = arena.make<ty::Variable>();
        v->name = name;
        v->type = place->type;
        v->constant = true;
        v->parameter = parameter;
        v->owner = out;
        v->id = ++next_id;
        return v;
    };
    ty::Variable* given = variable_("newValue", true);
    out->params.push_back(given);
    out->result = void_();
    const auto tell = [&](std::string_view observer, const ty::Variable* v) {
        const ty::Function* f = accessor(m, self, observer);
        if (f == nullptr) return;
        ty::CallE c;
        c.function = f;
        c.self = object;
        c.args.push_back(node({}, v->type, ty::VariableE{const_cast<ty::Variable*>(v)}));
        out->body.push_back(stmt_node({}, ty::ExprS{node({}, void_(), std::move(c))}));
    };
    tell("willSet", given);
    ty::Variable* old = variable_("oldValue", false);
    if (accessor(m, self, "didSet") != nullptr) out->body.push_back(stmt_node({}, ty::VariableS{pattern_node({}, old->type, ty::BindP{old}), place}));
    out->body.push_back(stmt_node({}, ty::ExprS{node({}, void_(), ty::AssignE{place, node({}, given->type, ty::VariableE{given})})}));
    tell("didSet", old);
    return out;
}

// `init()` of a class that declares none: its fields' first values, then the base's `init()`.
ty::Function* Impl::init_without_values(ty::Type t) {
    const Key key{t->nominal, t, "init", {}};
    if (const auto at = functions.find(key); at != functions.end()) return at->second;
    auto* out = arena.make<ty::Function>();
    functions[key] = out;
    out->id = ++next_id;
    out->name = ty::to_text(t) + ".init";
    out->role = ty::Role::Initializer;
    out->self = t;
    out->result = t;
    out->has_body = true;
    add_self(*out);
    static const swift::Body kEmpty;
    Pending p;
    p.names = names_of(t);
    p.body = &kEmpty;
    p.source = source_of_type.at(t->nominal->decl);
    pending[out] = std::move(p);
    return out;
}
// A base's initialiser as a class that declares none of its own has it.
ty::Function* Impl::inherited_init(ty::Type t, const ty::Function* base) {
    const Key key{base, t, "inherited", {}};
    if (const auto at = functions.find(key); at != functions.end()) return at->second;
    auto* out = arena.make<ty::Function>();
    functions[key] = out;
    out->id = ++next_id;
    out->name = ty::to_text(t) + ".init";
    out->role = ty::Role::Initializer;
    out->self = t;
    out->failable = base->failable;
    out->throws = base->throws;
    out->result = base->failable ? optional(t) : t;
    out->has_body = true;
    add_self(*out);
    ty::CallE c;
    c.function = base;
    c.throws = base->throws;
    const ty::Expr* self = node({}, t, ty::VariableE{out->self_variable});
    c.self = node({}, base->self, ty::ConvertE{ty::Conversion::Upcast, self});
    for (const ty::Variable* p : base->params) {
        auto* v = arena.make<ty::Variable>(*p);
        v->owner = out;
        v->id = ++next_id;
        out->params.push_back(v);
        c.args.push_back(node({}, v->type, ty::VariableE{v}));
    }
    const ty::Expr* made = node({}, base->result, std::move(c));
    out->body.push_back(stmt_node({}, ty::ExprS{made}));
    Pending p;
    p.checked = true;
    pending[out] = std::move(p);
    return out;
}

ty::Global* Impl::global(const ty::Member& m, ty::Type self) {
    const auto key = std::make_pair(static_cast<const void*>(m.binding), self);
    if (const auto at = globals.find(key); at != globals.end()) return at->second;
    auto* g = arena.make<ty::Global>();
    globals[key] = g;
    g->id = ++next_id;
    g->name = ty::to_text(self) + "." + m.name;
    g->constant = m.constant;
    g->type = property_type(m, self);
    g->implicit = unwraps_itself(m.binding->type);
    global_places[g] = {names_in(m, self), m.binding, source_of_member(m)};
    return g;
}

// ---- which function a call means

std::optional<Impl::Matched> Impl::match(const std::vector<Param>& params, const std::vector<Argument>& args, std::uint32_t trailing, bool subscript) const {
    Matched out;
    out.args.resize(params.size());
    out.given.resize(params.size());
    std::size_t i = 0;
    const std::size_t first_trailing = args.size() - trailing;
    for (std::size_t p = 0; p < params.size(); ++p) {
        // (a subscript's parameter has a label only where two names are written)
        const std::string label = subscript && params[p].label == params[p].name ? "_" : params[p].label;
        const auto fits = [&](std::size_t k) {
            if (k >= args.size()) return false;
            if (k == first_trailing && !args[k].label) {
                if (!takes_function(params[p].type)) return false;
                // the closure goes to the last parameter that must have it, not to one with a default before it
                if (params[p].initial == nullptr) return true;
                for (std::size_t q = p + 1; q < params.size(); ++q)
                    if (takes_function(params[q].type) && params[q].initial == nullptr) return false;
                return true;
            }
            return args[k].label ? *args[k].label == label : label == "_";
        };
        if (fits(i)) {
            out.args[p].push_back(&args[i++]);
            out.given[p] = true;
            if (params[p].variadic)
                while (i < first_trailing && !args[i].label) out.args[p].push_back(&args[i++]);
        } else if (params[p].variadic) out.given[p] = true;
        else if (params[p].initial == nullptr) return std::nullopt;
    }
    if (i != args.size()) return std::nullopt;
    return out;
}

std::string Impl::signature(const Candidate& c) const {
    std::string s = c.member != nullptr ? c.member->name : c.function->name;
    s += "(";
    for (const Param& p : c.function->params) s += (p.label == "_" ? "" : p.label) + ": " + to_text(*p.type) + ", ";
    if (s.ends_with(", ")) s.resize(s.size() - 2);
    return s + ")";
}

const ty::Expr* Impl::pick(Position at, const std::string& name, const std::vector<Candidate>& candidates, const std::vector<Argument>& args, std::uint32_t trailing, ty::Type expected,
                           const std::vector<const Type*>& type_args) {
    std::vector<std::pair<const Candidate*, Matched>> fit;
    for (const Candidate& c : candidates)
        if (auto m = match(c.function->params, args, trailing, c.member != nullptr && c.member->kind == ty::MemberKind::Subscript)) {
            // a subclass's own version hides the one it overrides
            const bool hidden = std::ranges::any_of(fit, [&](const auto& f) {
                return f.first->member != nullptr && c.member != nullptr && has_modifier(*f.first->member->decl, "override") && f.first->distance < c.distance && f.first->function->params.size() == c.function->params.size() &&
                       std::ranges::equal(f.first->function->params, c.function->params, [](const Param& a, const Param& b) { return a.label == b.label && to_text(*a.type) == to_text(*b.type); });
            });
            if (!hidden) fit.emplace_back(&c, std::move(*m));
        }
    if (fit.empty()) {
        std::string s = "no '" + name + "' takes these arguments (";
        for (const Argument& a : args) s += (a.label ? *a.label + ":" : "_:");
        s += ")";
        for (const Candidate& c : candidates) s += "; there is " + signature(c);
        fail(at, s);
    }
    if (fit.size() == 1) return apply(at, *fit[0].first, fit[0].second, expected, type_args).call;
    Chosen best;
    std::string why;
    for (const auto& [c, m] : fit) {
        const Mark before = mark();
        try {
            Chosen now = apply(at, *c, m, expected, type_args);
            now.cost = now.cost * 100 + c->distance;
            // (one for `Element == String` alone goes before one for anything)
            if (c->member != nullptr && c->member->extension != nullptr && std::ranges::any_of(c->member->extension->generics.where, [](const Requirement& r) { return r.same; })) now.cost -= 150;
            if (expected != nullptr && !open(expected) && now.call->type != expected && try_coerce(now.call, expected) == nullptr) now.cost += 100000;
            if (best.call == nullptr || now.cost < best.cost) best = now;
        } catch (const ParseError& e) {
            if (why.empty()) why = e.what();
            back_to(before);
        }
    }
    if (best.call == nullptr) {
        std::string s = "no '" + name + "' takes arguments of these types";
        for (const auto& [c, m] : fit) s += "; there is " + signature(*c);
        fail(at, s + " (" + why + ")");
    }
    return best.call;
}

int Impl::cost_of(const ty::Expr* e) {
    const auto* c = std::get_if<ty::ConvertE>(&e->form);
    if (c == nullptr) return 0;
    const int own = c->kind == ty::Conversion::Erase ? 4 : c->kind == ty::Conversion::Function ? 0 : 2;
    return own + (c->of != nullptr ? cost_of(c->of) : 0);
}

const ty::Expr* Impl::default_value(const Param& p, ty::Type type, const Source* source, const TypeNames& there) {
    return elsewhere(source, there, [&] { return check_to(*p.initial, type); });
}

Impl::Mark Impl::mark() const { return {places.size(), scopes.size(), shorthand.size(), closure_throws.size(), file, names, depth}; }
void Impl::back_to(const Mark& m) {
    places.resize(m.places);
    scopes.resize(m.scopes);
    shorthand.resize(m.shorthand);
    closure_throws.resize(m.closure_throws);
    file = m.file;
    names = m.names;
    depth = m.depth;
}

// `list.reduce(0) { $0 + $1.price }`: what the 0 is, the closure says. Int first; where that does not fit, Double.
Impl::Chosen Impl::apply(Position at, const Candidate& c, const Matched& m, ty::Type expected, const std::vector<const Type*>& type_args) {
    const Mark before = mark();
    bool guessed = false;
    try {
        return apply(at, c, m, expected, type_args, false, guessed);
    } catch (const ParseError&) {
        if (!guessed) throw;
        const std::exception_ptr first = std::current_exception();
        back_to(before);
        try {
            return apply(at, c, m, expected, type_args, true, guessed);
        } catch (const ParseError&) {
            std::rethrow_exception(first);
        }
    }
}
Impl::Chosen Impl::apply(Position at, const Candidate& c, const Matched& m, ty::Type expected, const std::vector<const Type*>& type_args, bool as_double, bool& guessed) {
    const FunctionDecl& f = *c.function;
    const bool requirement = c.member != nullptr && c.member->owner->kind == TypeKind::Protocol && c.member->extension == nullptr;
    TypeNames there;
    if (c.member != nullptr) there = names_in(*c.member, c.self);
    else if (c.local != nullptr) there = local_places.contains(c.local) ? local_places.at(c.local).names : names;
    const auto generics = generic_names(f);
    ty::Function* const local = generics.empty() ? c.local : nullptr;
    std::map<std::string, ty::Type, std::less<>> known;
    for (const std::string& g : generics) there.known[g] = variable(g);
    if (type_args.size() > generics.size()) fail(at, "too many types in brackets");
    for (std::size_t i = 0; i < type_args.size(); ++i) known[generics[i]] = resolve(*type_args[i], names);
    const Source* source = source_of.contains(c.decl) ? source_of.at(c.decl) : nullptr;
    const auto type_there = [&](const Type& t) {
        const std::string_view before = std::exchange(file, source != nullptr ? std::string_view(source->file) : file);
        const ty::Type r = resolve(t, there);
        file = before;
        return r;
    };
    std::vector<ty::Type> wanted;
    std::vector<std::string_view> words(f.params.size());
    for (std::size_t p = 0; p < f.params.size(); ++p) {
        const Type* t = bare(f.params[p].type, &words[p]);
        wanted.push_back(local != nullptr ? (f.params[p].variadic ? local->params[p]->type->args[0] : local->params[p]->type) : words[p] == "some" ? there.known["some#" + std::to_string(p)] : type_there(*t));
    }
    const ty::Type self_open = c.self;
    ty::Type result = c.member != nullptr && c.member->kind == ty::MemberKind::Initializer ? c.self : local != nullptr ? local->result : f.result != nullptr ? type_there(*f.result) : void_();

    int cost = 0;
    std::vector<std::vector<const ty::Expr*>> made(f.params.size());
    for (std::size_t p = 0; p < f.params.size(); ++p) made[p].resize(m.args[p].size());
    const auto makes = [](const Expr& e) {   // `String.init`
        const auto* i = std::get_if<MemberExpr>(&e.form);
        return i != nullptr && i->name == "init";
    };
    const auto turn = [&](const Argument& a) { return std::holds_alternative<ClosureExpr>(a.value->form) || makes(*a.value) ? 2 : literal(*a.value) ? 1 : 0; };
    const auto hint = [&] {   // the surroundings say what the arguments have not
        if (expected == nullptr || open(expected)) return;
        std::map<std::string, ty::Type, std::less<>> from;
        ty::Type e = expected;
        if (is_optional(e) && !is_optional(result)) e = e->args[0];
        if (unify(result, e, from))
            for (const auto& [n, t] : from) known.try_emplace(n, t);
    };
    for (int round = 0; round < 3; ++round) {
        if (round == 1) hint();
        for (std::size_t p = 0; p < f.params.size(); ++p)
            for (std::size_t k = 0; k < m.args[p].size(); ++k) {
                const Argument& a = *m.args[p][k];
                if (turn(a) != round) continue;
                ty::Type want = substitute(wanted[p], known, at);
                const ty::Expr* got;
                if (words[p] == "inout") {
                    const auto* place = std::get_if<InOutExpr>(&a.value->form);
                    if (place == nullptr) {
                        if (std::get_if<BinaryExpr>(&a.value->form) == nullptr && c.object == nullptr && f.name.size() > 0 && !std::isalpha(static_cast<unsigned char>(f.name[0])) && f.name[0] != '_') got = check(*a.value, want);
                        else fail(a.value->at, "'&' expected before a value that '" + (c.member != nullptr ? c.member->name : f.name) + "' changes");
                    } else got = check(*place->of, want);
                    want_place(got, a.value->at);
                    unify(wanted[p], got->type, known);
                    got = node(a.value->at, got->type, ty::AddressE{got});
                } else if (std::holds_alternative<InOutExpr>(a.value->form)) {
                    fail(a.value->at, "'&' is for a parameter that is 'inout'");
                } else if (words[p] == "@autoclosure") {
                    auto* cl = arena.make<ty::Closure>();
                    cl->id = ++next_id;
                    cl->outer = places.empty() ? nullptr : places.back().owner();
                    places.push_back({.closure = cl, .result = nullptr, .throws = want->throws, .catches = 0, .tries = 1});
                    const ty::Type r = want->result;
                    got = open(r) ? check(*a.value) : check_to(*a.value, r);
                    places.pop_back();
                    unify(r, got->type, known);
                    cl->type = function({}, got->type, want->throws);
                    cl->body.push_back(stmt_node(a.value->at, ty::ReturnS{got}));
                    got = node(a.value->at, cl->type, ty::ClosureE{cl});
                } else {
                    if (round == 2 && want->form == ty::TypeForm::Variable) fail(a.value->at, "what this closure takes is not known here");
                    const bool any = want->form == ty::TypeForm::Variable || want->form == ty::TypeForm::Dependent;
                    got = check(*a.value, !any ? want : as_double && std::holds_alternative<IntegerLiteral>(a.value->form) ? double_() : nullptr);
                    if (any && std::holds_alternative<IntegerLiteral>(a.value->form)) guessed = true;
                    unify(wanted[p], got->type, known);
                }
                made[p][k] = got;
            }
    }
    hint();
    // `where T == U.Element` may say the rest
    for (int again = 0; again < 2; ++again)
        for (const Requirement& r : f.generics.where)
            if (r.same) {
                const ty::Type left = type_there(*r.left), right = type_there(*r.right);
                const auto closed = [&](ty::Type t) -> ty::Type {
                    if (t->form == ty::TypeForm::Dependent && !known.contains(t->args[0]->name)) return nullptr;
                    const ty::Type s = substitute(t, known, at);
                    return open(s) ? nullptr : s;
                };
                if (left->form == ty::TypeForm::Variable && !known.contains(left->name) && closed(right) != nullptr) known[left->name] = closed(right);
                if (right->form == ty::TypeForm::Variable && !known.contains(right->name) && closed(left) != nullptr) known[right->name] = closed(left);
                // `where S.Element == (Key, Value)`
                if (const ty::Type l = closed(left); l != nullptr && right->form != ty::TypeForm::Variable && right->form != ty::TypeForm::Dependent) unify(right, l, known);
            }
    if (c.member != nullptr && c.member->extension != nullptr && open(c.self))   // `extension Result where Failure == Error`
        for (const Requirement& r : c.member->extension->generics.where)
            if (r.same) {
                const ty::Type left = type_there(*r.left), right = type_there(*r.right);
                if (left->form == ty::TypeForm::Variable && !open(right)) known.try_emplace(left->name, right);
            }
    std::vector<ty::Type> args;
    for (const std::string& g : generics) {
        const auto k = known.find(g);
        if (k == known.end()) fail(at, "what '" + (g.starts_with("some#") ? "some" : g) + "' is cannot be told from this use of '" + (c.member != nullptr ? c.member->name : f.name) + "'");
        args.push_back(k->second);
        there.known[g] = k->second;
    }
    const ty::Type self = self_open == nullptr ? nullptr : substitute(self_open, known, at);
    if (self != nullptr && open(self)) fail(at, "the types '" + ty::to_text(self) + "' is made with cannot be told here");
    if (self != self_open) {
        const auto inner = there.known;
        there = names_in(*c.member, self);
        for (const std::string& g : generics) there.known[g] = inner.at(g);
    }
    const auto hold = [&](const std::string& g, const Type* bound) {
        if (bound == nullptr) return;
        const ty::Type b = type_there(*bare(bound));
        const ty::Type t = there.known.at(g);
        const bool ok = b->form == ty::TypeForm::Existential ? std::ranges::all_of(b->protocols, [&](const ty::Nominal* p) { return conforms(t, p); }) : derives(t, b);
        if (!ok) fail(at, "'" + (c.member != nullptr ? c.member->name : f.name) + "' needs a type that is " + ty::to_text(b) + ", and " + ty::to_text(t) + " is not");
    };
    for (const GenericParam& g : f.generics.params) hold(g.name, g.bound);
    if (!f.generics.where.empty()) {
        const std::string_view before = std::exchange(file, source != nullptr ? std::string_view(source->file) : file);
        const bool ok = requirements_hold(f.generics.where, there);
        file = before;
        if (!ok) fail(at, "'" + (c.member != nullptr ? c.member->name : f.name) + "' is not for these types");
    }

    ty::CallE call;
    bool gives_errors = false;
    for (std::size_t p = 0; p < f.params.size(); ++p) {
        const ty::Type want = substitute(wanted[p], known, at);
        for (const ty::Expr*& a : made[p]) {
            if (a->type->form == ty::TypeForm::Function && a->type->throws) gives_errors = true;
            if (words[p] == "inout") {
                if (a->type != want) fail(a->at, mismatch(a->type, want));
                continue;
            }
            a = coerce(a, want);
            cost += cost_of(a);
        }
        if (f.params[p].variadic) call.args.push_back(node(at, prelude("Array", {want}), ty::ArrayE{std::move(made[p])})), cost += 1;
        else if (m.given[p]) call.args.push_back(made[p][0]);
        else {
            if (words[p] == "@autoclosure") {
                auto* cl = arena.make<ty::Closure>();
                cl->id = ++next_id;
                cl->outer = places.empty() ? nullptr : places.back().owner();
                places.push_back({.closure = cl, .result = want->result, .throws = want->throws});
                const ty::Expr* v = default_value(f.params[p], want->result, source, there);
                places.pop_back();
                cl->type = want;
                cl->body.push_back(stmt_node(at, ty::ReturnS{v}));
                call.args.push_back(node(at, want, ty::ClosureE{cl}));
            } else call.args.push_back(default_value(f.params[p], want, source, there));
            cost += 1;
        }
    }
    cost += static_cast<int>(generics.size());
    result = substitute(result, known, at);
    if (c.local != nullptr) {
        ty::Function* fn = local != nullptr ? local : local_instance(c.local, args);
        use(fn);
        call.function = fn;
        call.throws = f.throws && (!f.rethrows || gives_errors);
        return {finish_call(at, std::move(call), result), cost};
    }
    call.throws = f.throws && (!f.rethrows || gives_errors);
    if (requirement) {
        if (!generics.empty()) fail(at, "'" + c.member->name + "' has type parameters, and is called on a value known only as " + ty::to_text(self));
        const auto list = requirements_of(self);
        const auto r = std::ranges::find_if(list, [&](const ty::Requirement& q) { return q.member == c.member; });
        if (r == list.end() || r->type == nullptr) fail(at, "'" + c.member->name + "' cannot be called on a value known only as " + ty::to_text(self));
        call.requirement = *r;
        call.self = c.object;
        if (c.member->mutating) want_place(c.object, at);
        return {finish_call(at, std::move(call), result), cost};
    }
    ty::Function* fn = instance(c.decl, f, c.member, self, there, args);
    call.function = fn;
    if (c.member != nullptr && c.member->kind == ty::MemberKind::Initializer) {
        call.self = c.object;
        if (c.object == nullptr && is_class(self) && f.kind == FunctionKind::FailableInitializer) result = optional(self);
        else if (f.kind == FunctionKind::FailableInitializer) result = optional(self);
        return {finish_call(at, std::move(call), result), cost};
    }
    if (c.object != nullptr && !fn->is_static) {
        if (fn->mutating && !is_class(self)) want_place(c.object, at);
        call.self = coerce(c.object, self);
        call.dynamic = !c.super && is_class(self) && overridden.contains(c.decl);
    }
    return {finish_call(at, std::move(call), result), cost};
}

const ty::Expr* Impl::finish_call(Position at, ty::CallE c, ty::Type type) {
    if (c.throws) can_throw(at, true);
    return node(at, type, std::move(c));
}

const ty::Expr* Impl::call_value(Position at, const ty::Expr* value, const std::vector<Argument>& args, ty::Type) {
    value = opened(value);
    const ty::Type t = value->type;
    if (t->form != ty::TypeForm::Function) fail(at, "a value of type " + ty::to_text(t) + " is not a function");
    if (args.size() != t->args.size()) fail(at, "this function takes " + std::to_string(t->args.size()) + " arguments, not " + std::to_string(args.size()));
    ty::CallE c;
    c.value = value;
    c.throws = t->throws;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (t->inout[i]) {
            const auto* place = std::get_if<InOutExpr>(&args[i].value->form);
            if (place == nullptr) fail(args[i].value->at, "'&' expected before a value the function changes");
            const ty::Expr* p = check(*place->of);
            want_place(p, args[i].value->at);
            if (p->type != t->args[i]) fail(p->at, mismatch(p->type, t->args[i]));
            c.args.push_back(node(p->at, p->type, ty::AddressE{p}));
        } else c.args.push_back(check_to(*args[i].value, t->args[i]));
    }
    return finish_call(at, std::move(c), t->result);
}

const ty::Expr* Impl::make_case(Position at, ty::Type type, const ty::Member& m, const std::vector<Argument>& args) {
    // (the values say what an enumeration's type parameters are where nothing else has)
    const auto& values = m.element->values;
    if (args.size() != values.size()) fail(at, "the case '" + m.name + "' holds " + std::to_string(values.size()) + " values, not " + std::to_string(args.size()));
    ty::CaseE c{m.index, {}};
    std::map<std::string, ty::Type, std::less<>> known;
    std::vector<const ty::Expr*> made;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string label = values[i].label == "_" ? "" : values[i].label;
        if (args[i].label.value_or("") != label) fail(args[i].value->at, label.empty() ? "no label is expected here" : "the label '" + label + ":' is expected here");
        const ty::Type want = substitute(resolve(*values[i].type, names_in(m, type)), known, at);
        made.push_back(check(*args[i].value, want->form == ty::TypeForm::Variable ? nullptr : want));
        unify(want, made.back()->type, known);
    }
    type = substitute(type, known, at);
    if (open(type)) fail(at, "the types '" + ty::to_text(type) + "' is made with cannot be told here");
    for (std::size_t i = 0; i < made.size(); ++i) c.args.push_back(coerce(made[i], resolve(*values[i].type, names_in(m, type))));
    return node(at, type, std::move(c));
}

const ty::Expr* Impl::memberwise(Position at, ty::Type type, const std::vector<Argument>& args) {
    const ty::Nominal& n = *type->nominal;
    std::vector<Param> params;
    std::vector<const ty::Member*> of;
    for (const ty::Member& m : n.members) {
        if (m.kind == ty::MemberKind::Initializer && m.extension == nullptr) return nullptr;
        if (m.kind != ty::MemberKind::Variable || !m.stored || m.is_static) continue;
        of.push_back(&m);
    }
    std::vector<const Argument*> given(of.size(), nullptr);
    std::size_t i = 0;
    for (std::size_t f = 0; f < of.size(); ++f) {
        const VariableBinding& b = *of[f]->binding;
        if (of[f]->constant && b.initial != nullptr) continue;
        if (i < args.size() && args[i].label == of[f]->name) given[f] = &args[i++];
        else if (i < args.size() && !args[i].label && b.type != nullptr && takes_function(b.type) && std::holds_alternative<ClosureExpr>(args[i].value->form)) given[f] = &args[i++];
        else if (b.initial == nullptr && !(b.type != nullptr && std::holds_alternative<OptionalType>(b.type->form) && !of[f]->constant) && !has_modifier(*of[f]->decl, "lazy")) return nullptr;
    }
    if (i != args.size()) return nullptr;
    std::map<std::string, ty::Type, std::less<>> known;
    std::vector<const ty::Expr*> made(of.size(), nullptr);
    if (open(type)) {
        const TypeNames inside = names_of(type);
        for (std::size_t f = 0; f < of.size(); ++f)
            if (given[f] != nullptr && of[f]->binding->type != nullptr) {
                const ty::Type want = substitute(resolve(*of[f]->binding->type, inside), known, at);
                made[f] = check(*given[f]->value, want->form == ty::TypeForm::Variable ? nullptr : want);
                unify(want, made[f]->type, known);
            }
        type = substitute(type, known, at);
        if (open(type)) fail(at, "the types '" + ty::to_text(type) + "' is made with cannot be told here");
    }
    const ty::Layout& l = layout(type);
    ty::MakeE m;
    for (std::size_t f = 0; f < l.fields.size(); ++f) {
        const ty::Expr* v = nullptr;
        if (made[f] != nullptr) v = coerce(made[f], l.fields[f].type);
        else if (given[f] != nullptr) v = check_to(*given[f]->value, l.fields[f].type);
        m.fields.push_back(v);   // (absent: the value the field begins with)
    }
    return node(at, type, std::move(m));
}

const ty::Expr* Impl::convert_number(Position at, ty::Type type, const std::vector<Argument>& args) {
    if (!is_number(type) || args.size() != 1) return nullptr;
    const std::string label = args[0].label.value_or("");
    if (!label.empty() && label != "truncatingIfNeeded") return nullptr;
    const ty::Expr* v = check(*args[0].value, label.empty() && literal(*args[0].value) ? type : nullptr);
    if (!is_number(v->type)) v = opened(v);
    if (!is_number(v->type)) return nullptr;
    if (v->type == type) return v;
    return node(at, type, ty::NumberE{v, label == "truncatingIfNeeded"});
}

const ty::Expr* Impl::initialise(Position at, ty::Type type, const std::vector<Argument>& args, std::uint32_t trailing, ty::Type expected) {
    if (type->form != ty::TypeForm::Nominal) fail(at, ty::to_text(type) + " cannot be made this way");
    const ty::Nominal& n = *type->nominal;
    if (expected != nullptr && open(type)) {
        ty::Type e = expected;
        if (is_optional(e) && !is_optional(type)) e = e->args[0];
        std::map<std::string, ty::Type, std::less<>> known;
        if (!open(e) && e->form == ty::TypeForm::Nominal && e->nominal == type->nominal && unify(type, e, known)) type = substitute(type, known, at);
    }
    if (const ty::Expr* number = convert_number(at, type, args)) return number;
    if (is(type, "String") && args.size() == 1 && (!args[0].label || *args[0].label == "describing" || *args[0].label == "reflecting")) {
        const ty::Expr* v = check(*args[0].value);
        const bool debug = args[0].label && *args[0].label == "reflecting";
        if (args[0].label || is_number(v->type) || is(v->type, "Bool") || is(v->type, "Character") || is(v->type, "String")) return describe(v, debug);
    }
    const ty::Layout* l = open(type) || n.kind != TypeKind::Enum ? nullptr : &layout(type);
    if (l != nullptr && l->raw != nullptr && args.size() == 1 && args[0].label == "rawValue") {
        ty::IntrinsicE i{"from_raw", {check_to(*args[0].value, l->raw)}, type};
        return node(at, optional(type), std::move(i));
    }
    std::vector<Candidate> found;
    bool own_designated = false;
    for (const Found& f : members(type, "init", true)) {
        if (f.member->kind != ty::MemberKind::Initializer) continue;
        if (f.distance == 0 && !has_modifier(*f.member->decl, "convenience") && f.member->extension == nullptr) own_designated = true;
        if (is_class(type) && f.distance > 0 && f.distance < 10 && own_designated) continue;   // (a class with an initialiser of its own does not inherit its base's)
        found.push_back({.decl = f.member->decl, .function = &std::get<FunctionDecl>(f.member->decl->form), .member = f.member, .self = f.self, .distance = f.distance});
    }
    if (n.kind == TypeKind::Struct && n.prim == ty::Prim::None)
        if (const ty::Expr* m = memberwise(at, type, args)) return m;
    if (n.kind == TypeKind::Class && args.empty() && !own_designated) {
        const bool inherited = std::ranges::any_of(found, [](const Candidate& c) { return c.function->params.empty(); });
        if (!inherited) {
            for (ty::Type b = base_class(type); b != nullptr; b = base_class(b))
                for (const ty::Member& m : b->nominal->members)
                    if (m.kind == ty::MemberKind::Initializer) fail(at, "'" + n.path + "' cannot be made without arguments");
            ty::CallE c;
            c.function = init_without_values(type);
            return node(at, type, std::move(c));
        }
    }
    if (found.empty()) fail(at, "'" + ty::to_text(type) + "' cannot be made with these arguments");
    const ty::Expr* e = pick(at, n.path, found, args, trailing, expected);
    if (is_class(type) && !open(type)) {
        const auto& c = std::get<ty::CallE>(e->form);
        if (c.function->self != type) {   // an inherited initialiser makes the class it was asked of
            ty::CallE own = c;
            own.function = inherited_init(type, c.function);
            return node(at, own.function->result, std::move(own));
        }
    }
    return e;
}

const ty::Expr* Impl::print(Position at, const std::vector<Argument>& args, bool debug) {
    ty::IntrinsicE out{"print", {}, nullptr};
    const ty::Expr *separator = nullptr, *end = nullptr;
    std::vector<const ty::Expr*> parts;
    for (const Argument& a : args) {
        if (a.label == "separator") separator = check_to(*a.value, string_());
        else if (a.label == "terminator") end = check_to(*a.value, string_());
        else if (a.label) fail(a.value->at, "print has no parameter '" + *a.label + "' here");
        else parts.push_back(describe(check(*a.value), debug));
    }
    out.args.push_back(end != nullptr ? end : node(at, string_(), ty::StringE{"\n"}));
    if (parts.size() > 1) out.args.push_back(separator != nullptr ? separator : node(at, string_(), ty::StringE{" "}));
    out.args.insert(out.args.end(), parts.begin(), parts.end());
    return node(at, void_(), std::move(out));
}

const ty::Expr* Impl::intrinsic(Position at, const std::string& name, const NameExpr& n, const std::vector<Argument>& args, ty::Type) {
    if (name == "print" || name == "debugPrint") return print(at, args, name == "debugPrint");
    if (name == "type" && args.size() == 1 && args[0].label == "of") {
        const ty::Expr* v = check(*args[0].value);
        return node(at, metatype(v->type), ty::IntrinsicE{"type_of", {v}, v->type});
    }
    if (name == "swap" && args.size() == 2) {
        std::vector<const ty::Expr*> two;
        for (const Argument& a : args) {
            const auto* p = std::get_if<InOutExpr>(&a.value->form);
            if (p == nullptr) fail(a.value->at, "'&' expected before a value 'swap' changes");
            const ty::Expr* v = check(*p->of);
            want_place(v, a.value->at);
            two.push_back(node(v->at, v->type, ty::AddressE{v}));
        }
        if (two[0]->type != two[1]->type) fail(at, mismatch(two[1]->type, two[0]->type));
        return node(at, void_(), ty::IntrinsicE{"swap", std::move(two), nullptr});
    }
    if (!name.starts_with('_') || places.empty() || top_functions.contains(name) || !std::ranges::any_of(sources, [&](const Source& s) { return s.prelude && s.file == file; })) return nullptr;
    // the prelude's own: what it is written on top of
    std::vector<const ty::Expr*> v;
    const auto type_arg = [&] { return n.args.empty() ? nullptr : resolve(*n.args[0], names); };
    for (const Argument& a : args) v.push_back(check(*a.value));
    const auto give = [&](ty::Type t) { return node(at, t, ty::IntrinsicE{name.substr(1), v, type_arg()}); };
    if (name == "_describe" || name == "_debugDescribe") return describe(v[0], name == "_debugDescribe");
    if (name == "_hashOf") return give(int_());
    if (name == "_equal") return give(bool_());
    if (name == "_bufferMake") return give(prelude("_Buffer", {type_arg()}));             // (capacity)
    if (name == "_bufferCount" || name == "_bufferCapacity") return give(int_());
    if (name == "_bufferSetCount") return give(void_());
    if (name == "_bufferAt") return give(prelude("UnsafeMutablePointer", {v[0]->type->args[0]}));   // (buffer, index): not checked
    if (name == "_bufferUnique") {                                                        // (buffer variable)
        want_place(v[0], at);
        return give(bool_());
    }
    if (name == "_bufferMove") return give(void_());                                      // (to, at, from, at, count): moved, not copied
    if (name == "_load") return give(v[0]->type->args[0]);                                // (pointer)
    if (name == "_take") return give(v[0]->type->args[0]);                                // ... and what was there is not there now
    if (name == "_store") {                                                               // (pointer, value): what was there is let go
        v[1] = coerce(v[1], v[0]->type->args[0]);
        return give(void_());
    }
    if (name == "_same") return give(bool_());
    if (name == "_initialize") {                                                          // (pointer, value): nothing was there
        v[1] = coerce(v[1], v[0]->type->args[0]);
        return give(void_());
    }
    if (name == "_bitWidth") return give(int_());
    if (name == "_objectNumber") return give(prelude("UInt"));
    if (name == "_cast") return give(type_arg());                                         // the same bits as another type of the same make
    if (name == "_typeName") return give(string_());
    if (name == "_allCases") return give(prelude("Array", {type_arg()}));
    if (name == "_minOf" || name == "_maxOf") return give(type_arg());
    return nullptr;
}

const ty::Expr* Impl::call(const Expr& e, const CallExpr& c, ty::Type expected) {
    const Position at = e.at;
    const auto from = [&](const std::vector<Found>& list, const ty::Expr* object, bool super) {
        std::vector<Candidate> out;
        for (const Found& f : list)
            if (f.member->kind == ty::MemberKind::Function)
                out.push_back({.decl = f.member->decl, .function = &std::get<FunctionDecl>(f.member->decl->form), .member = f.member, .self = f.self, .distance = f.distance, .object = object, .super = super});
        return out;
    };
    const auto of_value = [&](const ty::Expr* object, const std::string& name, const std::vector<const Type*>& type_args, bool super) -> const ty::Expr* {
        const auto found = members(object->type, name, false);
        const auto functions_ = from(found, object, super);
        if (!functions_.empty()) return pick(at, name, functions_, c.args, c.trailing, expected, type_args);
        if (!found.empty()) return call_value(at, read_member(at, object, object->type, found[0], super), c.args, expected);
        return nullptr;
    };
    if (const auto* n = std::get_if<NameExpr>(&c.callee->form)) {
        if (n->name == "super") fail(at, "'super' is not a function");
        const auto named = lookup(n->name);
        std::vector<Candidate> local;
        for (const Named& x : named) {
            if (const auto* v = std::get_if<ty::Variable*>(&x)) {
                if (local.empty()) return call_value(at, use(*v, c.callee->at), c.args, expected);
                break;
            }
            ty::Function* f = std::get<ty::Function*>(x);
            local.push_back({.decl = f->decl, .function = &std::get<FunctionDecl>(f->decl->form), .local = f});
        }
        if (!local.empty()) return pick(at, n->name, local, c.args, c.trailing, expected, n->args);
        if (n->name.starts_with('$')) return call_value(at, check(*c.callee), c.args, expected);
        if (names.self != nullptr) {
            const ty::Expr* self = self_value(at);
            if (self != nullptr) {
                if (const ty::Expr* r = !members(self->type, n->name, false).empty() ? of_value(self, n->name, n->args, false) : nullptr) return r;
            } else if (const auto list = from(members(names.self, n->name, true), nullptr, false); !list.empty()) return pick(at, n->name, list, c.args, c.trailing, expected, n->args);
        }
        if (const auto v = top_variables.find(n->name); v != top_variables.end()) return call_value(at, use(v->second, at), c.args, expected);
        if (const ty::Expr* i = intrinsic(at, n->name, *n, c.args, expected)) return i;
        std::vector<Candidate> top;
        const auto [first, last] = top_functions.equal_range(n->name);
        for (auto i = first; i != last; ++i) top.push_back({.decl = i->second, .function = &std::get<FunctionDecl>(i->second->form), .distance = source_of.at(i->second)->prelude ? 1 : 0});
        if (!top.empty()) return pick(at, n->name, top, c.args, c.trailing, expected, n->args);
        if (const auto t = as_type(*c.callee)) return initialise(at, *t, c.args, c.trailing, expected);
        fail(c.callee->at, "there is no function '" + n->name + "'");
    }
    if (const auto* m = std::get_if<MemberExpr>(&c.callee->form); m != nullptr && !chained.contains(c.callee)) {
        const auto* owner = std::get_if<NameExpr>(&m->object->form);
        const bool super = owner != nullptr && owner->name == "super";
        if (m->name == "init" && owner != nullptr && (super || owner->name == "self")) {
            const ty::Expr* self = self_value(at);
            init_called = true;
            if (self == nullptr || places.empty()) fail(at, "'" + owner->name + ".init' belongs in an initialiser");
            const ty::Type type = super ? base_class(self->type) : self->type;
            if (type == nullptr) fail(at, "there is no class above " + ty::to_text(self->type));
            if (!is_class(type)) return assign_self(at, self, initialise(at, type, c.args, c.trailing, nullptr));
            const ty::Expr* made = initialise(at, type, c.args, c.trailing, nullptr);
            ty::CallE own = std::get<ty::CallE>(made->form);
            own.self = coerce(self, type);
            return node(at, own.function->failable ? made->type : void_(), std::move(own));
        }
        if (super) {
            const ty::Expr* self = self_value(at);
            const ty::Type base = self != nullptr ? base_class(self->type) : nullptr;
            if (base == nullptr) fail(at, "there is no class above this one");
            if (const ty::Expr* r = of_value(coerce(self, base), m->name, m->args, true)) return r;
            fail(at, ty::to_text(base) + " has no '" + m->name + "'");
        }
        if (const auto type = as_type(*m->object)) {
            if (m->name == "init") return initialise(at, *type, c.args, c.trailing, expected);
            if (const auto inner = as_type(*c.callee)) return initialise(at, *inner, c.args, c.trailing, expected);
            const ty::Type t = *type;
            if (t->form == ty::TypeForm::Nominal && t->nominal->kind == TypeKind::Enum)
                for (const ty::Member& k : t->nominal->members)
                    if (k.kind == ty::MemberKind::Case && k.name == m->name) {
                        ty::Type made = t;
                        if (open(made) && expected != nullptr && !open(expected) && expected->form == ty::TypeForm::Nominal && expected->nominal == t->nominal) made = expected;
                        return make_case(at, made, k, c.args);
                    }
            if (const auto list = from(members(t, m->name, true), nullptr, false); !list.empty()) return pick(at, m->name, list, c.args, c.trailing, expected, m->args);
            if (const ty::Expr* v = static_member(at, t, m->name, nullptr)) return call_value(at, v, c.args, expected);
            fail(at, ty::to_text(t) + " has no '" + m->name + "'");
        }
        const ty::Expr* object = check(*m->object);
        if (is_optional(object->type) && members(object->type, m->name, false).empty()) object = opened(object);
        if (object->type->form == ty::TypeForm::Metatype) {
            const ty::Type t = object->type->args[0];
            if (m->name == "init") return initialise(at, t, c.args, c.trailing, expected);
            if (const auto list = from(members(t, m->name, true), nullptr, false); !list.empty()) return pick(at, m->name, list, c.args, c.trailing, expected, m->args);
        }
        if (object->type->form == ty::TypeForm::Tuple) return call_value(at, check(*c.callee), c.args, expected);
        if (const ty::Expr* r = of_value(object, m->name, m->args, false)) return r;
        fail(at, "a value of type " + ty::to_text(object->type) + " has no '" + m->name + "'" + (is_optional(object->type) ? " (it may be nil: unwrap it with ? or !)" : ""));
    }
    if (const auto* i = std::get_if<ImplicitMember>(&c.callee->form)) {
        if (expected == nullptr) fail(at, "the type '." + i->name + "' is of cannot be told here");
        std::vector<ty::Type> tries{expected};
        if (is_optional(expected)) tries.push_back(expected->args[0]);
        for (const ty::Type t : tries) {
            if (t->form != ty::TypeForm::Nominal) continue;
            if (i->name == "init" && (t == tries.back())) return initialise(at, t, c.args, c.trailing, t);
            for (const ty::Member& k : t->nominal->members)
                if (k.kind == ty::MemberKind::Case && k.name == i->name) return make_case(at, t, k, c.args);
            if (const auto list = from(members(t, i->name, true), nullptr, false); !list.empty()) return pick(at, i->name, list, c.args, c.trailing, expected);
        }
        fail(at, ty::to_text(expected) + " has no '" + i->name + "'");
    }
    if (const auto t = as_type(*c.callee)) return initialise(at, *t, c.args, c.trailing, expected);   // `[Int]()`
    return call_value(at, check(*c.callee), c.args, expected);
}

}  // namespace cb::translate::frontends::swift
