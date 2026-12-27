#include <algorithm>
#include <cmath>
#include <limits>

#include "lower_internal.hpp"

namespace cb::translate::frontends::swift {

// ---- locals and clean-ups

N Lower::fresh(ir::TypeP t, std::string_view hint) {
    const std::string n = (hint.empty() ? "t" : readable(hint)) + "_" + std::to_string(++next);
    const auto sym = ir::make_sym(ir::SymKind::Local, n, std::nullopt, false, t);
    w->locals.push_back(make(ir::Local{.sym = sym, .type = t}));
    return make(ir::Name{.sym = sym}, t);
}
N Lower::keep(N v, std::string_view hint) {
    N t = fresh(v->type, hint);
    set(t, v);
    return t;
}
bool Lower::atom(N x) {
    if (ir::get<ir::Name>(x) != nullptr || ir::get<ir::Lit>(x) != nullptr) return true;
    if (const auto* s = ir::get<ir::Select>(x)) return atom(s->obj);
    if (const auto* c = ir::get<ir::Cast>(x)) return atom(c->x);
    if (const auto* u = ir::get<ir::Unary>(x)) return (u->op == "*" || u->op == "&") && atom(u->x);
    return false;
}
bool Lower::is_place(N x) {
    if (ir::get<ir::Name>(x) != nullptr || ir::get<ir::Index>(x) != nullptr) return true;
    if (const auto* s = ir::get<ir::Select>(x)) return is_place(s->obj);
    const auto* u = ir::get<ir::Unary>(x);
    return u != nullptr && u->op == "*";
}
void Lower::let_go(const Cleanup& c) {
    switch (c.kind) {
        case Cleanup::Kind::Drop: return drop(c.place, c.type);
        case Cleanup::Kind::Weak: return run(call("sw_weak_release", {cast(c.place, void_ptr())}, ir::void_type()));
        case Cleanup::Kind::Release: return run(call("sw_release", {cast(c.place, void_ptr())}, ir::void_type()));
        case Cleanup::Kind::Defer: return body(*c.body);
    }
}
void Lower::unwind(std::size_t depth) {
    if (w->dead) return;
    const std::vector<Scope> before = w->scopes;
    while (w->scopes.size() > depth) {
        while (!w->scopes.back().items.empty()) {
            const Cleanup c = w->scopes.back().items.back();
            w->scopes.back().items.pop_back();
            let_go(c);
        }
        w->scopes.pop_back();
    }
    w->scopes = before;
}
void Lower::close() {
    unwind(w->scopes.size() - 1);
    w->scopes.pop_back();
}
void Lower::label(const Target& t) {
    if (!t.used) return;
    w->dead = false;
    emit(make(ir::Labeled{.label = t.label, .body = std::vector<N>{}}));
}
void Lower::jump(Target& t) {
    if (w->dead) return;
    t.used = true;
    unwind(t.depth);
    emit(make(ir::Goto{.label = t.label}));
    w->dead = true;
}
void Lower::jump_if(N condition, Target& t) {
    if_(condition, [&] { jump(t); });
}
Lower::Value Lower::own(N v, ty::Type t) {
    if (shape(t) == Shape::Trivial) return {v, false, nullptr};
    if (ir::get<ir::Name>(v) == nullptr) v = keep(v);
    w->scopes.back().items.push_back({.place = v, .type = t});
    return {v, true, v};
}
N Lower::take(Value v, ty::Type t) {
    if (shape(t) == Shape::Trivial) return v.node;
    if (v.owned)
        for (auto s = w->scopes.rbegin(); s != w->scopes.rend(); ++s) {
            const auto at = std::ranges::find_if(s->items, [&](const Cleanup& c) { return c.place == v.holder && c.kind == Cleanup::Kind::Drop; });
            if (at != s->items.end()) {
                s->items.erase(at);
                return v.node;
            }
            if (s->barrier) break;
        }
    if (const auto* c = ir::get<ir::Cast>(v.node))
        if (const auto* u = ir::get<ir::Unary>(c->x); u != nullptr && u->op == "&")
            if (const auto* n = ir::get<ir::Name>(u->x); n != nullptr && n->sym->name.starts_with("text_")) return v.node;   // (a text of the program: never let go)
    if (const auto* l = ir::get<ir::Lit>(v.node); l != nullptr) return v.node;
    N copy = keep(v.node);
    retain(copy, t);
    return copy;
}
N Lower::ending(const ir::TypeP& result) {
    if (!std::holds_alternative<ir::ClassType>(result->body)) return make(ir::Return{.expr = num(0, result)});
    const std::string of = result->simple();
    std::string& n = made["zero result " + of];
    if (n.empty()) {
        n = "none_" + of;
        add_variable(n, result, nullptr);
    }
    return make(ir::Return{.expr = name(n, result)});
}
N Lower::zero_result() { return ir::get<ir::Return>(ending(w->result_type))->expr; }

// ---- what an expression does

bool Lower::trusted(const ty::Function* f) {
    if (!sema.of_prelude(f)) return false;
    return std::ranges::none_of(f->params, [](const ty::Variable* p) { return p->type->form == ty::TypeForm::Function; });
}
bool Lower::quiet(const ty::Expr* e) {
    if (e == nullptr || frozen.contains(e)) return true;
    const auto all = [&](const std::vector<const ty::Expr*>& list) { return std::ranges::all_of(list, [&](const ty::Expr* x) { return quiet(x); }); };
    return std::visit([&](const auto& x) -> bool {
        using X = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<X, ty::IntegerE> || std::is_same_v<X, ty::FloatE> || std::is_same_v<X, ty::BoolE> || std::is_same_v<X, ty::StringE> || std::is_same_v<X, ty::VariableE> || std::is_same_v<X, ty::TypeE> || std::is_same_v<X, ty::GlobalE>) return true;
        else if constexpr (std::is_same_v<X, ty::JoinE>) return all(x.parts);
        else if constexpr (std::is_same_v<X, ty::FieldE> || std::is_same_v<X, ty::ElementE>) return quiet(x.object);
        else if constexpr (std::is_same_v<X, ty::AccessE>) return x.get != nullptr && trusted(x.get) && quiet(x.object) && all(x.args);
        else if constexpr (std::is_same_v<X, ty::CallE>) return x.function != nullptr && !x.throws && !x.function->mutating && trusted(x.function) && quiet(x.self) && std::ranges::none_of(x.function->params, &ty::Variable::by_address) && all(x.args) && !is_never(e->type);
        else if constexpr (std::is_same_v<X, ty::CaseE>) return all(x.args);
        else if constexpr (std::is_same_v<X, ty::MakeE>) return all(x.fields) && std::ranges::none_of(x.fields, [](const ty::Expr* f) { return f == nullptr; });
        else if constexpr (std::is_same_v<X, ty::ArrayE>) return all(x.elements);
        else if constexpr (std::is_same_v<X, ty::ConvertE>) return quiet(x.of);
        else if constexpr (std::is_same_v<X, ty::UnwrapE> || std::is_same_v<X, ty::NumberE> || std::is_same_v<X, ty::CastE>) return quiet(x.of);
        else if constexpr (std::is_same_v<X, ty::PrimitiveE>) return quiet(x.left) && quiet(x.right);
        else if constexpr (std::is_same_v<X, ty::TernaryE>) return quiet(x.condition) && quiet(x.then) && quiet(x.otherwise);
        else if constexpr (std::is_same_v<X, ty::CoalesceE>) return quiet(x.of) && quiet(x.otherwise);
        else if constexpr (std::is_same_v<X, ty::IntrinsicE>) return (x.name == "describe" && prim_of(x.args[0]->type) != ty::Prim::None && quiet(x.args[0])) || ((x.name == "is_nil" || x.name == "case_index" || x.name == "raw_value" || x.name == "type_of" || x.name == "bufferCount" || x.name == "bufferAt" || x.name == "load") && all(x.args));
        else return false;
    }, e->form);
}
bool Lower::settled(const ty::Expr* e) {
    if (e == nullptr || frozen.contains(e)) return true;
    return std::visit([&](const auto& x) -> bool {
        using X = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<X, ty::IntegerE> || std::is_same_v<X, ty::FloatE> || std::is_same_v<X, ty::BoolE> || std::is_same_v<X, ty::StringE> || std::is_same_v<X, ty::TypeE>) return true;
        else if constexpr (std::is_same_v<X, ty::VariableE>) return (x.variable->constant && !x.variable->weak && !x.variable->unowned) || (x.variable->parameter && is_class(x.variable->type) && !x.variable->by_address);
        else if constexpr (std::is_same_v<X, ty::GlobalE>) return x.global->constant;
        else if constexpr (std::is_same_v<X, ty::FieldE>) return x.of_class ? !x.weak && sema.layout(x.object->type).fields[x.index].constant && !sema.layout(x.object->type).fields[x.index].unowned && settled(x.object) : settled(x.object) && !x.weak && !sema.layout(x.object->type).fields[x.index].unowned;
        else if constexpr (std::is_same_v<X, ty::ElementE>) return settled(x.object);
        else if constexpr (std::is_same_v<X, ty::UnwrapE>) return settled(x.of);
        else if constexpr (std::is_same_v<X, ty::ConvertE>) return x.kind == ty::Conversion::Upcast && settled(x.of);
        else if constexpr (std::is_same_v<X, ty::PrimitiveE>) return settled(x.left) && settled(x.right);
        else if constexpr (std::is_same_v<X, ty::NumberE>) return settled(x.of);
        else return false;
    }, e->form);
}
bool Lower::stable(const ty::Expr* e) {
    if (settled(e)) return true;
    if (const auto* v = std::get_if<ty::VariableE>(&e->form)) return !v->variable->global && !v->variable->in_closure && !v->variable->in_function && !v->variable->by_address && !v->variable->weak && !v->variable->unowned;
    if (const auto* f = std::get_if<ty::FieldE>(&e->form)) return !f->of_class && stable(f->object);
    if (const auto* t = std::get_if<ty::ElementE>(&e->form)) return stable(t->object);
    if (const auto* u = std::get_if<ty::UnwrapE>(&e->form)) return stable(u->of);
    if (const auto* c = std::get_if<ty::ConvertE>(&e->form)) return c->kind == ty::Conversion::Upcast && stable(c->of);
    if (const auto* a = std::get_if<ty::AccessE>(&e->form)) return a->object != nullptr && is(a->object->type, "Array") && stable(a->object);
    return false;
}

Lower::Value Lower::steady(const ty::Expr* e) {
    const Value v = value(e);
    if (v.owned || stable(e) || shape(e->type) == Shape::Trivial) return v;
    return own(take(v, e->type), e->type);
}
std::vector<Lower::Value> Lower::values(const std::vector<const ty::Expr*>& list) {
    std::vector<Value> out;
    std::vector<bool> changes(list.size() + 1, false);
    for (std::size_t i = list.size(); i-- > 0;) changes[i] = changes[i + 1] || !quiet(list[i]);
    for (std::size_t i = 0; i < list.size(); ++i) {
        Value v = value(list[i]);
        if (changes[i + 1] && !v.owned && !settled(list[i]) && ir::get<ir::Lit>(v.node) == nullptr) {
            if (shape(list[i]->type) == Shape::Trivial) v.node = keep(v.node);
            else v = own(take(v, list[i]->type), list[i]->type);
        }
        out.push_back(v);
    }
    return out;
}
N Lower::flag(const ty::Expr* e) {
    open();
    N n = plain(e);
    if (!w->scopes.back().items.empty()) n = keep(n);
    close();
    return n;
}
void Lower::discard(const ty::Expr* e) {
    if (const auto* a = std::get_if<ty::AssignE>(&e->form)) return assign(a->target, a->value);
    if (const auto* u = std::get_if<ty::UpdateE>(&e->form)) return update(*u);
    (void)value(e);
}

// ---- optionals and cases

N Lower::case_of(N v, ty::Type t) {
    switch (enum_form(t)) {
        case EnumForm::Plain: return v;
        case EnumForm::Pointer: return binary("!=", v, null(v->type), int_());
        case EnumForm::Any: return binary("!=", field(v, "box", ptr(named("sw_obj"))), null(ptr(named("sw_obj"))), int_());
        default: return field(v, "tag", int_());
    }
}
N Lower::has(N v, ty::Type t) { return case_of(v, t); }
N Lower::inside(N v, ty::Type t) { return payload(v, t, 1, 0); }
N Lower::wrap(N owned_, ty::Type t) {
    const EnumForm f = enum_form(t);
    if (f == EnumForm::Pointer || f == EnumForm::Any) return owned_;
    return make_case(t, 1, {owned_});
}
N Lower::make_case(ty::Type t, std::size_t c, std::vector<N> owned_) {
    const EnumForm f = enum_form(t);
    if (f == EnumForm::Plain) return num(static_cast<std::int64_t>(c));
    if (owned_.empty() && (c == 0 && is_optional(t))) return zero(t);
    if (f == EnumForm::Pointer || f == EnumForm::Any) return owned_[0];
    N r = fresh(ctype(t), "e");
    set(field(r, "tag", int_()), num(static_cast<std::int64_t>(c)));
    if (!owned_.empty() && sema.layout(t).cases[c].indirect) {
        const std::string part = "P" + tag_of(t) + "_" + std::to_string(c), d = "case_" + tag_of(t) + "_" + std::to_string(c);
        if (made.try_emplace("indirect " + d, d).second) {
            const auto word = [&](const std::string& s) { return make(ir::Lit{.value = s}, ptr(prim(ir::Prim::Char))); };
            N none = num(0);
            const auto held = sema.layout(t).cases[c].values;
            const bool drops = std::ranges::any_of(held, [&](ty::Type x) { return shape(x) != Shape::Trivial; });
            add_variable(d, named("sw_type"), make(ir::NewArray{.init = {word("case"), word("case"), none, make(ir::SizeOf{.of = named("B" + part)}, int_()), num(0), num(5), none, none, drops ? function_name("end_" + d) : none}}, named("sw_type")));
            if (drops)
                work.push_back([this, held, part, d] {
                    writing("end_" + d, ir::void_type(), {param("at", void_ptr())}, [&] {
                        N v = field(deref(cast(name("at", void_ptr()), ptr(named("B" + part)))), "value", named(part));
                        for (std::size_t i = 0; i < held.size(); ++i) drop(field(v, "v" + std::to_string(i), ctype(held[i])), held[i]);
                    });
                });
        }
        set(field(field(r, "u", named("U" + tag_of(t))), "c" + std::to_string(c), ptr(named("sw_obj"))), call("sw_new", {address(name(d, named("sw_type")))}, ptr(named("sw_obj"))));
    }
    for (std::size_t i = 0; i < owned_.size(); ++i) set(payload(r, t, c, i), owned_[i]);
    return r;
}

// ---- places

void Lower::freeze(const ty::Expr* e) {
    if (e == nullptr) return;
    const auto hold = [&](const ty::Expr* x) {
        if (quiet(x)) return;
        Value v = value(x);
        if (!v.owned) v = shape(x->type) == Shape::Trivial ? Value{keep(v.node)} : own(take(v, x->type), x->type);
        frozen[x] = v;
    };
    if (const auto* f = std::get_if<ty::FieldE>(&e->form)) f->of_class ? hold(f->object) : freeze(f->object);
    else if (const auto* t = std::get_if<ty::ElementE>(&e->form)) freeze(t->object);
    else if (const auto* u = std::get_if<ty::UnwrapE>(&e->form)) freeze(u->of);
    else if (const auto* o = std::get_if<ty::ObservedE>(&e->form)) freeze(o->place);
    else if (const auto* a = std::get_if<ty::AccessE>(&e->form)) {
        if (a->object != nullptr) is_class(a->object->type) ? hold(a->object) : freeze(a->object);
        for (const ty::Expr* x : a->args) hold(x);
    }
}

Lower::Held& Lower::held(const ty::Variable* v) {
    if (const auto at = w->places.find(v); at != w->places.end()) return at->second;
    if (!v->global) throw Error("a Swift variable has no place yet: " + v->name);
    std::string& n = top_names[v];
    const ir::TypeP t = v->weak || v->unowned ? ptr(named("sw_obj")) : ctype(v->type);
    if (n.empty()) {
        n = "g_" + readable(v->name) + "_" + std::to_string(v->id);
        add_variable(n, t, nullptr);
        if (!v->weak && !v->unowned) kept_globals.emplace_back(n, v->type);
    }
    return w->places[v] = {name(n, t), Hold::Direct};
}
N Lower::variable(const ty::Variable* v) {
    const Held& h = held(v);
    if (h.hold == Hold::Direct) return h.node;
    if (h.hold == Hold::Address) return deref(h.node);
    return field(deref(h.node), "value", v->weak || v->unowned ? ptr(named("sw_obj")) : ctype(v->type));
}
std::string Lower::box_descriptor(ty::Type t) { return descriptor(t); }
// A weak reference is to an object alone. A protocol's value finds its functions again by what the object is.
N Lower::weak_pointer(N v, ty::Type t) { return cast(is_existential(is_optional(t) ? t->args[0] : t) ? field(v, "box", ptr(named("sw_obj"))) : v, void_ptr()); }
N Lower::from_weak(N object, ty::Type t) {
    const ty::Type of = is_optional(t) ? t->args[0] : t;
    if (!is_existential(of)) return keep(cast(object, ctype(t)));
    const ir::TypeP list = ptr(void_ptr());
    N r = fresh(ctype(t), "strong"), box = field(r, "box", ptr(named("sw_obj"))), table = field(r, "table", list);
    set(box, object);
    set(table, null(list));
    if (!of->protocols.empty()) if_(box, [&] { set(table, call("sw_find_table", {field(deref(box), "type", ptr(named("sw_type"))), num(std::stoll(dynamic_table(of)))}, list)); });
    return r;
}
N Lower::new_box(const ty::Variable* v, N owned_) {
    if (v->weak || v->unowned) {
        N b = keep(cast(call("sw_new", {address(name("sw_weak_box_type", named("sw_type")))}, ptr(named("sw_obj"))), ptr(named("sw_weak_box"))), v->name);
        if (owned_ != nullptr) {
            set(field(deref(b), "value", ptr(named("sw_obj"))), call("sw_weak_make", {weak_pointer(owned_, v->type)}, ptr(named("sw_obj"))));
            run(call("sw_release", {weak_pointer(owned_, v->type)}, ir::void_type()));
        }
        return b;
    }
    // (a class's descriptor is of its objects: a box of a pointer has one of its own)
    std::string d;
    if (is_class(v->type)) {
        std::string& n = made["pointer box " + key(v->type)];
        if (n.empty()) {
            n = "box_" + tag_of(v->type);
            const auto word = [&](const std::string& s) { return make(ir::Lit{.value = s}, ptr(prim(ir::Prim::Char))); };
            N none = num(0);
            add_variable(n, named("sw_type"), make(ir::NewArray{.init = {word("variable"), word("variable"), none, make(ir::SizeOf{.of = named(box_struct(v->type))}, int_()), num(0), num(5), none, none, function_name("sw_drop_pointer_box")}}, named("sw_type")));
        }
        d = n;
    } else d = descriptor(v->type);
    N b = keep(cast(call("sw_new", {address(name(d, named("sw_type")))}, ptr(named("sw_obj"))), ptr(named(box_struct(v->type)))), v->name);
    if (owned_ != nullptr) set(field(deref(b), "value", ctype(v->type)), owned_);
    return b;
}
void Lower::declare(const ty::Variable* v, N owned_) {
    if (v->global) {
        N at = variable(v);
        if (v->weak || v->unowned) {
            if (owned_ == nullptr) return;
            set(at, call("sw_weak_make", {weak_pointer(owned_, v->type)}, at->type));
            return run(call("sw_release", {weak_pointer(owned_, v->type)}, ir::void_type()));
        }
        if (owned_ != nullptr) set(at, owned_);
        return;
    }
    if (boxed(v)) {
        N b = new_box(v, owned_);
        w->places[v] = {b, Hold::Box};
        w->scopes.back().items.push_back({.kind = Cleanup::Kind::Release, .place = b});
        return;
    }
    if (v->weak || v->unowned) {
        N at = fresh(ptr(named("sw_obj")), v->name);
        set(at, owned_ == nullptr ? null(at->type) : call("sw_weak_make", {weak_pointer(owned_, v->type)}, at->type));
        if (owned_ != nullptr) run(call("sw_release", {weak_pointer(owned_, v->type)}, ir::void_type()));
        w->places[v] = {at, Hold::Direct};
        w->scopes.back().items.push_back({.kind = Cleanup::Kind::Weak, .place = at});
        return;
    }
    N at = fresh(ctype(v->type), v->name);
    set(at, owned_ != nullptr ? owned_ : zero(v->type));
    w->places[v] = {at, Hold::Direct};
    if (shape(v->type) != Shape::Trivial) w->scopes.back().items.push_back({.place = at, .type = v->type});
}

N Lower::place(const ty::Expr* e, Later& later, bool brief) {
    if (const auto at = frozen.find(e); at != frozen.end()) return addressable(at->second.node);
    if (const auto* v = std::get_if<ty::VariableE>(&e->form)) {
        if (!v->variable->weak && !v->variable->unowned) return variable(v->variable);
        N at = own(value(e).node, e->type).node;
        N where = variable(v->variable);
        later.push_back([this, at, where, v] { run(call("sw_weak_store", {address(where), weak_pointer(at, v->variable->type)}, ir::void_type())); });
        return at;
    }
    if (const auto* g = std::get_if<ty::GlobalE>(&e->form)) {
        bool direct = false;
        const std::string n = global_place(g->global, direct);
        const ir::TypeP t = ctype(g->global->type);
        return direct ? name(n, t) : deref(keep(call(n, {}, ptr(t)), "g"));
    }
    if (const auto* f = std::get_if<ty::FieldE>(&e->form)) {
        const ty::Field& of = sema.layout(f->object->type).fields[f->index];
        N object;
        if (f->of_class) {
            Value v = brief ? value(f->object) : steady(f->object);
            object = deref(once(v.node));
        } else object = place(f->object, later, brief);
        if (!of.weak && !of.unowned) return field(object, field_name(f->object->type, f->index), ctype(of.type));
        N where = field(object, field_name(f->object->type, f->index), ptr(named("sw_obj")));
        N at = from_weak(call(of.weak ? "sw_weak_load" : "sw_unowned_load", {where}, ptr(named("sw_obj"))), of.type);
        (void)own(at, of.type);
        later.push_back([this, at, where, t = of.type] { run(call("sw_weak_store", {address(where), weak_pointer(at, t)}, ir::void_type())); });
        return at;
    }
    if (const auto* t = std::get_if<ty::ElementE>(&e->form)) return field(place(t->object, later, brief), "v" + std::to_string(t->index), ctype(t->object->type->args[t->index]));
    if (const auto* u = std::get_if<ty::UnwrapE>(&e->form)) {
        N of = place(u->of, later, brief);
        if (!atom(of)) of = deref(keep(address(of)));
        if_(not_(has(of, u->of->type)), [&] { run(call("sw_nil_fault", {}, ir::void_type())); });
        return inside(of, u->of->type);
    }
    if (const auto* o = std::get_if<ty::ObservedE>(&e->form)) {
        const bool plain = shape(e->type) == Shape::Trivial;   // (`take` then gives the place itself, which is about to change)
        N at = own(take(value(o->place), e->type), e->type).node;
        if (plain || !is_place(at)) at = keep(at);
        const ty::ObservedE* what = o;
        later.push_back([this, what, at, e, plain] {
            Later more;
            const auto tell = [&](const ty::Function* f, N given_) { run(call(function(f), what->object != nullptr ? std::vector<N>{self_argument(what->object, f, more), given_} : std::vector<N>{given_}, ir::void_type())); };
            if (what->will != nullptr) tell(what->will, at);
            N where = place(what->place, more, true);
            N old = what->did == nullptr ? nullptr : plain ? keep(where) : own(take({where}, e->type), e->type).node;
            store(where, take({at}, e->type), e->type);
            if (what->did != nullptr) tell(what->did, old);
            finish(more);
        });
        return at;
    }
    if (const auto* a = std::get_if<ty::AccessE>(&e->form)) {
        if (a->address != nullptr) {
            const std::vector<Value> args = values(a->args);
            std::vector<N> all{self_argument(a->object, a->address, later)};
            for (const Value& v : args) all.push_back(v.node);
            return deref(keep(call(function(a->address), std::move(all), ctype(a->address->result)), "at"));
        }
        std::vector<N> args;
        for (const Value& v : values(a->args)) args.push_back(atom(v.node) ? v.node : keep(v.node));
        if (a->set_requirement) {
            N any = place(a->object, later);
            N where = keep(address(any));
            run(call("sw_own_any", {where}, ir::void_type()));
            const auto code = [this, where](const ty::Requirement& r) { return make(ir::Index{.arr = field(deref(where), "table", ptr(void_ptr())), .index = num(r.slot)}, void_ptr()); };
            N box = field(deref(where), "box", ptr(named("sw_obj")));
            N at = keep(call_pointer(code(*a->get_requirement), {box}, ctype(e->type)));
            (void)own(at, e->type);
            const ty::Requirement setter = *a->set_requirement;
            later.push_back([this, code, setter, at, box] { run(call_pointer(code(setter), {box, at}, ir::void_type())); });
            return at;
        }
        std::vector<N> self;
        if (a->object != nullptr) {
            const ty::Function* with = a->set != nullptr ? a->set : a->get;
            self.push_back(self_argument(a->object, with, later));
            if (!atom(self[0])) self[0] = keep(self[0]);
        }
        const auto all = [&](std::vector<N> more) {
            std::vector<N> list = self;
            list.insert(list.end(), args.begin(), args.end());
            list.insert(list.end(), more.begin(), more.end());
            return list;
        };
        const bool dynamic = a->dynamic;
        N dispatch = dynamic ? code_of(a->get, self[0]) : nullptr;
        if (a->get->self != nullptr && !a->get->is_static && a->set != nullptr && a->get->self_by_address != a->set->self_by_address) throw Error("a property's getter and setter are given their object differently");
        N at = keep(dispatch != nullptr ? call_pointer(dispatch, all({}), ctype(e->type)) : call(function(a->get), all({}), ctype(e->type)));
        (void)own(at, e->type);
        if (a->set != nullptr) {
            const auto list = all({at});
            const ty::Function* setter = a->set;
            N object = self.empty() ? nullptr : self[0];
            later.push_back([this, list, setter, dynamic, object] {
                N code = dynamic ? code_of(setter, object) : nullptr;
                run(code != nullptr ? call_pointer(code, list, ir::void_type()) : call(function(setter), list, ir::void_type()));
            });
        }
        return at;
    }
    const Value v = value(e);
    return is_place(v.node) && v.owned ? v.node : own(keep(take(v, e->type)), e->type).node;
}
void Lower::finish(Later& later) {
    while (!later.empty()) {
        const auto f = std::move(later.back());
        later.pop_back();
        f();
    }
}

void Lower::assign(const ty::Expr* target, const ty::Expr* v) {
    if (is_optional(v->type) && !is_optional(target->type)) {   // `self.init(...)`, which may give nil
        const Value made_ = value(v);
        N got = once(made_.node);
        if_(not_(has(got, v->type)), [&] { leave_function(w->function->failable ? zero(w->result) : nullptr); });
        Later later;
        store(place(target, later, true), take({inside(got, v->type), made_.owned, made_.holder}, target->type), target->type);
        return finish(later);
    }
    const auto frozen_before = frozen;
    open();
    freeze(target);
    const bool weak = [&] {
        if (const auto* x = std::get_if<ty::VariableE>(&target->form)) return x->variable->weak || x->variable->unowned;
        if (const auto* f = std::get_if<ty::FieldE>(&target->form)) return sema.layout(f->object->type).fields[f->index].weak || sema.layout(f->object->type).fields[f->index].unowned;
        return false;
    }();
    Later later;
    if (weak) {
        const Value strong = value(v);
        N where;
        if (const auto* x = std::get_if<ty::VariableE>(&target->form)) where = variable(x->variable);
        else {
            const auto& f = std::get<ty::FieldE>(target->form);
            N object = f.of_class ? deref(once(value(f.object).node)) : place(f.object, later, true);
            where = field(object, field_name(f.object->type, f.index), ptr(named("sw_obj")));
        }
        run(call("sw_weak_store", {address(where), weak_pointer(strong.node, target->type)}, ir::void_type()));
    } else if (const auto* o = std::get_if<ty::ObservedE>(&target->form)) {
        N fresh_ = own(owned(v), target->type).node;
        const auto tell = [&](const ty::Function* f, N given_) { run(call(function(f), o->object != nullptr ? std::vector<N>{self_argument(o->object, f, later), given_} : std::vector<N>{given_}, ir::void_type())); };
        if (o->will != nullptr) tell(o->will, fresh_);
        N where = place(o->place, later, true);
        N old = o->did == nullptr ? nullptr : shape(target->type) == Shape::Trivial ? keep(where) : own(take({where}, target->type), target->type).node;
        store(where, take({fresh_, true, fresh_}, target->type), target->type);
        if (o->did != nullptr) tell(o->did, old);
    } else if (const auto* a = std::get_if<ty::AccessE>(&target->form); a != nullptr && a->address == nullptr) {
        std::vector<const ty::Expr*> list = a->args;
        list.push_back(v);
        std::vector<N> args;
        for (const Value& x : values(list)) args.push_back(x.node);
        if (a->set_requirement) {
            N where = keep(address(place(a->object, later)));
            run(call("sw_own_any", {where}, ir::void_type()));
            args.insert(args.begin(), field(deref(where), "box", ptr(named("sw_obj"))));
            run(call_pointer(make(ir::Index{.arr = field(deref(where), "table", ptr(void_ptr())), .index = num(a->set_requirement->slot)}, void_ptr()), std::move(args), ir::void_type()));
        } else {
            N code = nullptr;
            if (a->object != nullptr) {
                args.insert(args.begin(), once(self_argument(a->object, a->set, later)));
                if (a->dynamic) code = code_of(a->set, args[0]);
            }
            run(code != nullptr ? call_pointer(code, std::move(args), ir::void_type()) : call(function(a->set), std::move(args), ir::void_type()));
        }
    } else {
        N fresh_ = owned(v);
        if (!atom(fresh_) && shape(target->type) == Shape::Trivial && !quiet(target)) fresh_ = keep(fresh_);
        store(place(target, later, true), fresh_, target->type);
    }
    finish(later);
    close();
    frozen = frozen_before;
}

void Lower::append(N text, const std::vector<const ty::Expr*>& parts) {
    // every part is worked out before the text changes: it may be read in one
    std::vector<const ty::Expr*> flat;
    std::vector<int> shown;   // 0: a String; 1: described; 2: for debugging
    const std::function<void(const ty::Expr*)> add = [&](const ty::Expr* p) {
        if (const auto* j = std::get_if<ty::JoinE>(&p->form)) {
            for (const ty::Expr* x : j->parts) add(x);
            return;
        }
        if (const auto* i = std::get_if<ty::IntrinsicE>(&p->form); i != nullptr && (i->name == "describe" || i->name == "debug_describe")) {
            flat.push_back(i->args[0]);
            shown.push_back(i->name == "describe" ? 1 : 2);
            return;
        }
        flat.push_back(p);
        shown.push_back(0);
    };
    for (const ty::Expr* p : parts) add(p);
    const std::vector<Value> list = values(flat);
    for (std::size_t i = 0; i < flat.size(); ++i) {
        if (shown[i] == 0) run(call("sw_string_append", {address(text), list[i].node}, ir::void_type()));
        else run(call(show_function(flat[i]->type), {address(text), cast(address(addressable(list[i].node)), void_ptr()), num(shown[i] - 1)}, ir::void_type()));
    }
}
Lower::Value Lower::join(const ty::JoinE& j) {
    N s = fresh(ptr(named("sw_string")), "s");
    // (the parts first: an error thrown in one must not leave `s` behind)
    std::vector<N>* out = w->out;
    std::vector<N> mine;
    w->out = &mine;
    set(s, null(s->type));
    const std::size_t head = mine.size();
    append(s, j.parts);
    w->out = out;
    // `s = 0` belongs before the first append only; it is harmless earlier
    (void)head;
    out->insert(out->end(), mine.begin(), mine.end());
    w->scopes.back().items.push_back({.place = s, .type = sema.named("String")});
    return {s, true, s};
}
Lower::Value Lower::describe(const ty::Expr* of, bool debug) {
    if (!debug && prim_of(of->type) == ty::Prim::String) return value(of);
    const Value v = value(of);
    N s = fresh(ptr(named("sw_string")), "s");
    N at = cast(address(addressable(v.node)), void_ptr());
    set(s, null(s->type));
    run(call(show_function(of->type), {address(s), at, num(debug ? 1 : 0)}, ir::void_type()));
    w->scopes.back().items.push_back({.place = s, .type = sema.named("String")});
    return {s, true, s};
}

void Lower::update(const ty::UpdateE& u) {
    const auto frozen_before = frozen;
    open();
    freeze(u.target);
    const auto is_target = [&](const ty::Expr* e) {
        const auto* v = std::get_if<ty::VariableE>(&e->form);
        return v != nullptr && v->variable == u.place;
    };
    const auto early = [&](const ty::Expr* x) {   // what is added, before the place is held
        if (quiet(x)) return;
        Value v = value(x);
        if (!v.owned) v = shape(x->type) == Shape::Trivial ? Value{keep(v.node)} : own(take(v, x->type), x->type);
        frozen[x] = v;
    };
    Later later;
    const auto* j = std::get_if<ty::JoinE>(&u.value->form);
    if (j != nullptr && is_target(j->parts[0])) {
        for (std::size_t i = 1; i < j->parts.size(); ++i) early(j->parts[i]);
        N at = place(u.target, later);
        if (!atom(at)) at = deref(keep(address(at)));
        append(at, {j->parts.begin() + 1, j->parts.end()});
    } else {
        if (const auto* p = std::get_if<ty::PrimitiveE>(&u.value->form); p != nullptr && p->right != nullptr && is_target(p->left)) early(p->right);
        else if (const auto* c = std::get_if<ty::CallE>(&u.value->form))
            for (const ty::Expr* a : c->args)
                if (!is_target(a)) early(a);
        N at = place(u.target, later);
        if (!atom(at)) at = deref(keep(address(at)));
        w->places[u.place] = {at, Hold::Direct};
        N made_ = owned(u.value);
        store(at, made_, u.target->type);
    }
    finish(later);
    close();
    frozen = frozen_before;
}

// ---- numbers

Lower::Value Lower::arithmetic(ty::Op op, N a, N b, ty::Type t, const ty::Expr* right) {
    const ty::Prim p = prim_of(t);
    const ir::TypeP c = ctype(t);
    const auto* constant = right != nullptr ? std::get_if<ty::IntegerE>(&right->form) : nullptr;
    const auto plain_ = [&](const char* o) { return Value{binary(o, a, b, c)}; };
    if (ty::is_float(p)) {
        const char* o = op == ty::Op::Add ? "+" : op == ty::Op::Sub ? "-" : op == ty::Op::Mul ? "*" : "/";
        N r = binary(o, a, b, c);
        return {p == ty::Prim::F32 ? cast(keep(r), c) : r};   // (kept: so that what the processor holds beyond a Float's bits goes)
    }
    const unsigned bits = ty::bits_of(p);
    const bool is_signed = ty::is_signed(p);
    const ir::TypeP wide = is_signed ? long_() : prim(ir::Prim::U64);
    const ir::TypeP u = prim(bits == 64 ? ir::Prim::U64 : ir::Prim::U32), s = bits == 64 ? long_() : int_();
    const auto unsigned_ = [&](const char* o) { return cast(binary(o, cast(a, u), cast(b, u), u), c); };
    const auto fault = [&](N test) { if_(test, [&] { run(call("sw_overflow", {}, ir::void_type())); }); };
    const auto fits = [&](N v, ir::TypeP in) {   // a value worked out in more bits
        if (bits >= 64) return v;
        const std::int64_t low = is_signed ? -(std::int64_t{1} << (bits - 1)) : 0, high = (std::int64_t{1} << (is_signed ? bits - 1 : bits)) - 1;
        N r = keep(v);
        N over = binary(">", r, num(high, in), int_());
        fault(low == 0 && !is_signed && in != int_() ? over : binary("||", binary("<", r, num(low, in), int_()), over, int_()));
        return cast(r, c);
    };
    switch (op) {
        case ty::Op::AddWrap: return {unsigned_("+")};
        case ty::Op::SubWrap: return {unsigned_("-")};
        case ty::Op::MulWrap: return {unsigned_("*")};
        case ty::Op::And: return plain_("&");
        case ty::Op::Or: return plain_("|");
        case ty::Op::Xor: return plain_("^");
        case ty::Op::Add:
        case ty::Op::Sub: {
            const char* o = op == ty::Op::Add ? "+" : "-";
            if (bits < 32) return {fits(binary(o, cast(a, int_()), cast(b, int_()), int_()), int_())};
            a = once(a);
            b = once(b);
            N r = keep(unsigned_(o), "n");
            if (!is_signed) fault(op == ty::Op::Add ? binary("<", r, a, int_()) : binary("<", a, b, int_()));
            else if (constant != nullptr && static_cast<std::int64_t>(constant->value) >= 0) fault(op == ty::Op::Add ? binary("<", r, a, int_()) : binary(">", r, a, int_()));
            else fault(binary("<", op == ty::Op::Add ? binary("&", binary("^", r, a, c), binary("^", r, b, c), c) : binary("&", binary("^", a, b, c), binary("^", a, r, c), c), num(0, s), int_()));
            return {r};
        }
        case ty::Op::Mul:
            if (bits < 32) return {fits(binary("*", cast(a, long_()), cast(b, long_()), long_()), long_())};
            if (bits == 32) return {fits(binary("*", cast(a, wide), cast(b, wide), wide), wide)};
            return {keep(call(is_signed ? "sw_mul" : "sw_mul_unsigned", {a, b}, c), "n")};
        case ty::Op::Div:
        case ty::Op::Rem: {
            const bool safe = constant != nullptr && constant->value != 0 && (!is_signed || static_cast<std::int64_t>(constant->value) != -1);
            const char* o = op == ty::Op::Div ? "/" : "%";
            if (safe) return {cast(binary(o, a, b, c), c)};
            a = once(a);
            b = once(b);
            if_(binary("==", b, num(0, c), int_()), [&] { run(call(op == ty::Op::Div ? "sw_divide_by_zero" : "sw_remainder_by_zero", {}, ir::void_type())); });
            if (is_signed) {
                N least = num(bits == 64 ? std::numeric_limits<std::int64_t>::min() : -(std::int64_t{1} << (bits - 1)), c);
                fault(binary("&&", binary("==", b, num(-1, c), int_()), binary("==", a, least, int_()), int_()));
            }
            return {keep(cast(binary(o, a, b, c), c), "n")};
        }
        default: break;
    }
    // shifts
    const ty::Type by = right->type;
    const ir::TypeP uc = prim(bits == 8 ? ir::Prim::U8 : bits == 16 ? ir::Prim::U16 : bits == 32 ? ir::Prim::U32 : ir::Prim::U64);
    const auto shift = [&](N n) {
        if (op == ty::Op::Shl || op == ty::Op::ShlWrap) return cast(cast(binary("<<", cast(a, u), n, u), uc), c);
        return cast(binary(">>", a, n, c), c);
    };
    if (constant != nullptr && constant->value < bits) return {shift(num(static_cast<std::int64_t>(constant->value)))};
    if (op == ty::Op::ShlWrap || op == ty::Op::ShrWrap) return {shift(binary("&", cast(b, int_()), num(bits - 1), int_()))};
    N n = cast(b, long_());
    if (prim_of(by) == ty::Prim::U64) n = call("sw_shift_count", {b}, long_());
    return {cast(call(is_signed ? "sw_shift" : "sw_shift_unsigned", {cast(a, wide), op == ty::Op::Shl ? n : unary("-", n, long_()), num(bits)}, wide), c)};
}

N Lower::number(N v, ty::Type from, ty::Type to, bool truncates) {
    const ty::Prim a = prim_of(from), b = prim_of(to);
    const ir::TypeP c = ctype(to);
    if (a == b) return v;
    if (ty::is_float(b)) return b == ty::Prim::F32 && a != ty::Prim::F32 ? cast(keep(cast(v, c)), c) : cast(v, c);
    if (ty::is_float(a)) {
        N r = call(b == ty::Prim::U64 ? "sw_to_unsigned" : "sw_to_integer", {cast(v, prim(ir::Prim::F64))}, b == ty::Prim::U64 ? prim(ir::Prim::U64) : long_());
        if (ty::bits_of(b) == 64) return keep(r);
        return number(keep(r), sema.named("Int"), to, false);
    }
    const unsigned from_bits = ty::bits_of(a), to_bits = ty::bits_of(b);
    const bool from_signed = ty::is_signed(a), to_signed = ty::is_signed(b);
    const bool widens = from_signed == to_signed ? to_bits >= from_bits : !from_signed && to_bits > from_bits;
    if (truncates || widens) return cast(v, c);
    v = once(v);
    const ir::TypeP ac = v->type;
    N wrong = nullptr;
    const auto add = [&](N test) { wrong = wrong == nullptr ? test : binary("||", wrong, test, int_()); };
    if (from_signed && !to_signed) add(binary("<", v, num(0, ac), int_()));
    if (from_signed && to_signed) add(binary("<", v, num(-(std::int64_t{1} << (to_bits - 1)), ac), int_()));
    const unsigned high = to_signed ? to_bits - 1 : to_bits;
    if (high < (from_signed ? from_bits - 1 : from_bits)) add(binary(">", v, num(static_cast<std::int64_t>((std::uint64_t{1} << high) - 1), ac), int_()));
    if (wrong != nullptr) if_(wrong, [&] { run(call("sw_number_fault", {}, ir::void_type())); });
    return cast(v, c);
}

Lower::Value Lower::primitive(const ty::Expr* e, const ty::PrimitiveE& p) {
    using ty::Op;
    const ir::TypeP b = bool_();
    if (p.op == Op::Both || p.op == Op::Either) {
        N left = plain(p.left);
        std::vector<N> more;
        N right = nullptr;
        const std::size_t locals = w->locals.size();
        more = block([&] { right = flag(p.right); });
        if (more.empty()) return {binary(p.op == Op::Both ? "&&" : "||", left, right, b)};
        (void)locals;
        N r = keep(cast(left, b), "ok");
        more.push_back(make(ir::ExprStmt{.expr = make(ir::Assign{.target = r, .value = right}, b)}));
        emit(make(ir::If{.cond = p.op == Op::Both ? r : not_(r), .then = std::move(more)}));
        return {r};
    }
    if (p.op == Op::Not) return {unary("!", plain(p.left), b)};
    if (p.op == Op::Neg || p.op == Op::Complement) {
        const ty::Prim q = prim_of(e->type);
        N v = plain(p.left);
        if (p.op == Op::Complement) return {cast(unary("~", v, v->type), ctype(e->type))};
        if (ty::is_float(q)) {
            const auto* zero_ = ir::get<ir::Lit>(v);   // (OpenWatcom makes `-0.0` 0.0)
            if (zero_ != nullptr && std::holds_alternative<double>(zero_->value) && std::get<double>(zero_->value) == 0) return {cast(call("sw_double_of_bits", {make(ir::Lit{.value = std::uint64_t{1} << 63}, prim(ir::Prim::U64))}, prim(ir::Prim::F64)), v->type)};
            return {unary("-", v, v->type)};
        }
        v = once(v);
        const unsigned bits = ty::bits_of(q);
        if_(binary("==", v, num(bits == 64 ? std::numeric_limits<std::int64_t>::min() : -(std::int64_t{1} << (bits - 1)), v->type), int_()), [&] { run(call("sw_overflow", {}, ir::void_type())); });
        return {cast(unary("-", v, v->type), ctype(e->type))};
    }
    const std::vector<Value> both = values({p.left, p.right});
    N x = both[0].node, y = both[1].node;
    if (p.op == Op::Same || p.op == Op::NotSame) {
        const auto object = [&](N v, ty::Type t) {
            const ty::Type of = is_optional(t) ? t->args[0] : t;
            return cast(is_existential(of) ? field(v, "box", ptr(named("sw_obj"))) : v, void_ptr());
        };
        return {binary(p.op == Op::Same ? "==" : "!=", object(x, p.left->type), object(y, p.right->type), b)};
    }
    static constexpr const char* kCompare[] = {"==", "!=", "<", "<=", ">", ">="};
    if (p.op >= Op::Eq && p.op <= Op::Ge) {
        const char* o = kCompare[static_cast<int>(p.op) - static_cast<int>(Op::Eq)];
        const ty::Prim q = prim_of(p.left->type);
        if (q == ty::Prim::String || q == ty::Prim::Character) {
            if (p.op == Op::Eq || p.op == Op::Ne) {
                N same = call("sw_string_equal", {x, y}, b);
                return {p.op == Op::Eq ? same : unary("!", same, b)};
            }
            const bool turned = p.op == Op::Gt || p.op == Op::Le;
            N less = call("sw_string_less", {turned ? y : x, turned ? x : y}, b);
            return {p.op == Op::Lt || p.op == Op::Gt ? less : unary("!", less, b)};
        }
        return {binary(o, x, y, b)};
    }
    return arithmetic(p.op, x, y, e->type, p.right);
}

// ---- values

Lower::Value Lower::access(const ty::Expr* e, const ty::AccessE& a) {
    if (a.get_requirement) return call_requirement(*a.get_requirement, a.object, a.args, false);
    // an array's element, read where it is
    if (a.object != nullptr && is(a.object->type, "Array") && a.args.size() == 1 && prim_of(a.args[0]->type) == ty::Prim::I64 && sema.of_prelude(a.get)) {
        const std::vector<Value> both = values({a.object, a.args[0]});
        N buffer = once(field(both[0].node, field_name(a.object->type, 0), ptr(named("sw_buffer"))));
        N i = once(both[1].node);
        if_(binary(">=", cast(i, prim(ir::Prim::U64)), call("sw_count", {buffer}, prim(ir::Prim::U64)), int_()), [&] { run(call("sw_index_fault", {}, ir::void_type())); });
        const ir::TypeP t = ctype(e->type);
        return {make(ir::Index{.arr = cast(call("sw_items", {buffer}, void_ptr()), ptr(t)), .index = cast(i, int_())}, t)};
    }
    if (a.object != nullptr && is(a.object->type, "Array") && a.args.empty() && sema.of_prelude(a.get) && a.get->name.ends_with(".count.get")) {
        const Value v = value(a.object);
        return {cast(call("sw_count", {once(field(v.node, field_name(a.object->type, 0), ptr(named("sw_buffer"))))}, long_()), long_())};
    }
    return call_with(a.get, a.object, a.args, a.dynamic, false);
}

N Lower::erase(Value v, ty::Type from, ty::Type to) {
    const ir::TypeP any = named("sw_any"), object = ptr(named("sw_obj")), list = ptr(void_ptr());
    const bool asks = !sema.requirements(to).empty();
    if (is_existential(from)) {
        N x = take(v, from);
        if (from == to) return x;
        N r = fresh(any, "any");
        set(field(r, "box", object), field(x, "box", object));
        set(field(r, "table", list), asks ? call("sw_find_table", {field(deref(field(x, "box", object)), "type", ptr(named("sw_type"))), num(std::stoll(dynamic_table(to)))}, list) : null(list));
        return r;
    }
    N x = take(v, from);
    N r = fresh(any, "any");
    if (is_class(from)) {
        (void)descriptor(from);
        set(field(r, "box", object), cast(x, object));
    } else {
        const std::string b = box_struct(from);
        N box = field(r, "box", object);
        set(box, call("sw_new", {address(name(descriptor(from), named("sw_type")))}, object));
        set(field(deref(cast(box, ptr(named(b)))), "value", ctype(from)), x);
    }
    const std::string t = asks ? table(from, to) : "";
    set(field(r, "table", list), t.empty() ? null(list) : name(t, list));
    return r;
}

Lower::Value Lower::convert(const ty::Expr* e, const ty::ConvertE& c) {
    switch (c.kind) {
        case ty::Conversion::Wrap: {
            const Value v = value(c.of);
            const EnumForm f = enum_form(e->type);
            if (f == EnumForm::Pointer || f == EnumForm::Any) return {v.node, v.owned, v.holder};
            return own(wrap(take(v, c.of->type), e->type), e->type);
        }
        case ty::Conversion::Upcast: {
            const Value v = value(c.of);
            return {cast(v.node, ctype(e->type)), v.owned, v.holder};
        }
        case ty::Conversion::Function:
        case ty::Conversion::Tuple: {
            const Value v = value(c.of);
            return {v.node, v.owned, v.holder};
        }
        case ty::Conversion::Erase: return own(erase(value(c.of), c.of->type, e->type), e->type);
        case ty::Conversion::WrapInside: break;
    }
    const Value v = value(c.of);
    N of = once(v.node);
    N r = fresh(ctype(e->type), "opt");
    set(r, zero(e->type));
    if_(has(of, c.of->type), [&] {
        open(true);
        w->places[c.inside] = {inside(of, c.of->type), Hold::Direct};
        set(r, wrap(owned(c.becomes), e->type));
        close();
    });
    return own(r, e->type);
}

N Lower::class_of(N object) { return field(deref(cast(object, ptr(named("sw_obj")))), "type", ptr(named("sw_type"))); }
N Lower::value_address(N any) { return call("sw_value", {address(any)}, void_ptr()); }

N Lower::is_type(N v, ty::Type from, ty::Type to) {
    if (from == to) return num(1);
    if (is_optional(from) && !is_optional(to)) return binary("&&", has(v, from), is_type(inside(v, from), from->args[0], to), int_());
    if (is_optional(to)) return is_type(v, from, to->args[0]);
    if (is_existential(from) || is_class(from)) {
        N type = is_class(from) ? class_of(v) : field(deref(field(v, "box", ptr(named("sw_obj")))), "type", ptr(named("sw_type")));
        if (is_existential(to)) return to->protocols.empty() ? num(1) : call("sw_conforms", {type, num(std::stoll(dynamic_table(to)))}, int_());
        N wanted = address(name(descriptor(to), named("sw_type")));
        if (is_class(to)) return call("sw_derives", {type, wanted}, int_());
        return binary("==", type, wanted, int_());
    }
    if (is_existential(to)) return num(std::ranges::all_of(to->protocols, [&](const ty::Nominal* p) { return sema.conforms(from, p); }) ? 1 : 0);
    return num(0);
}
N Lower::as_type(N v, ty::Type from, ty::Type to) {
    if (from == to) return take({v}, to);
    if (is_optional(from) && !is_optional(to)) return as_type(inside(v, from), from->args[0], to);
    if (is_optional(to)) return wrap(as_type(v, from, to->args[0]), to);
    if (is_existential(to)) return erase({v}, from, to);
    if (is_existential(from)) {
        N box = field(v, "box", ptr(named("sw_obj")));
        if (is_class(to)) return take({cast(box, ctype(to))}, to);
        return take({field(deref(cast(box, ptr(named(box_struct(to))))), "value", ctype(to))}, to);
    }
    if (is_class(from) && is_class(to)) return take({cast(v, ctype(to))}, to);
    return zero(to);   // (never reached: is_type says no)
}
Lower::Value Lower::cast_to(const ty::Expr* e, const ty::CastE& c) {
    const Value v = value(c.of);
    N of = is_place(v.node) && atom(v.node) ? v.node : keep(v.node);
    const ty::Type from = c.of->type;
    if (c.kind == CastKind::Is) return {cast(is_type(of, from, c.to), bool_())};
    N r = fresh(ctype(e->type), "cast");
    if (c.kind == CastKind::Try) {
        set(r, zero(e->type));
        if_(is_type(of, from, c.to), [&] { set(r, wrap(as_type(of, from, c.to), e->type)); });
    } else {
        if (c.kind != CastKind::As) if_(not_(is_type(of, from, c.to)), [&] { run(call("sw_cast_fault", {make(ir::Lit{.value = ty::to_text(c.to)}, ptr(prim(ir::Prim::Char)))}, ir::void_type())); });
        set(r, as_type(of, from, c.to));
    }
    return own(r, e->type);
}

Lower::Value Lower::value(const ty::Expr* e) {
    if (const auto at = frozen.find(e); at != frozen.end()) return at->second;
    return std::visit([&](const auto& x) -> Value {
        using X = std::decay_t<decltype(x)>;
        const ir::TypeP object = ptr(named("sw_obj"));
        if constexpr (std::is_same_v<X, ty::IntegerE>) return {ty::is_signed(prim_of(e->type)) || x.value <= INT64_MAX ? num(static_cast<std::int64_t>(x.value), ctype(e->type)) : make(ir::Lit{.value = x.value}, ctype(e->type))};
        else if constexpr (std::is_same_v<X, ty::FloatE>) return {make(ir::Lit{.value = x.value}, ctype(e->type))};
        else if constexpr (std::is_same_v<X, ty::BoolE>) return {num(x.value ? 1 : 0, bool_())};
        else if constexpr (std::is_same_v<X, ty::StringE>) {
            const ir::TypeP s = ptr(named("sw_string"));
            if (x.text.empty()) return {null(s)};
            return {cast(address(name(string_literal(x.text), named("sw_text" + std::to_string(x.text.size())))), s)};
        } else if constexpr (std::is_same_v<X, ty::JoinE>) return join(x);
        else if constexpr (std::is_same_v<X, ty::VariableE>) {
            if (x.variable->weak || x.variable->unowned) return own(from_weak(call(x.variable->weak ? "sw_weak_load" : "sw_unowned_load", {variable(x.variable)}, object), e->type), e->type);
            return {variable(x.variable)};
        } else if constexpr (std::is_same_v<X, ty::GlobalE>) {
            Later none;
            return {place(e, none)};
        } else if constexpr (std::is_same_v<X, ty::FieldE>) {
            const ty::Field& of = sema.layout(x.object->type).fields[x.index];
            const Value o = value(x.object);
            N from = x.of_class ? deref(once(o.node)) : o.node;
            const std::string n = field_name(x.object->type, x.index);
            if (of.weak || of.unowned) return own(from_weak(call(of.weak ? "sw_weak_load" : "sw_unowned_load", {field(from, n, object)}, object), of.type), of.type);
            return {field(from, n, ctype(of.type))};
        } else if constexpr (std::is_same_v<X, ty::ElementE>) return {field(value(x.object).node, "v" + std::to_string(x.index), ctype(x.object->type->args[x.index]))};
        else if constexpr (std::is_same_v<X, ty::AccessE>) return access(e, x);
        else if constexpr (std::is_same_v<X, ty::ObservedE>) return value(x.place);
        else if constexpr (std::is_same_v<X, ty::CallE>) return call_function(e, x);
        else if constexpr (std::is_same_v<X, ty::ClosureE>) return closure(e, *x.closure);
        else if constexpr (std::is_same_v<X, ty::FunctionE>) return function_value(e, x);
        else if constexpr (std::is_same_v<X, ty::CaseE>) {
            if (x.args.empty()) return enum_form(e->type) == EnumForm::Plain || is_optional(e->type) ? Value{make_case(e->type, x.index, {})} : own(make_case(e->type, x.index, {}), e->type);
            const std::vector<Value> list = values(x.args);
            std::vector<N> mine;
            for (std::size_t i = 0; i < list.size(); ++i) mine.push_back(take(list[i], x.args[i]->type));
            return own(make_case(e->type, x.index, std::move(mine)), e->type);
        } else if constexpr (std::is_same_v<X, ty::MakeE>) {
            const bool tuple = e->type->form == ty::TypeForm::Tuple;
            if (tuple && x.fields.empty()) return {num(0)};
            std::vector<const ty::Expr*> list;
            std::vector<std::size_t> at;
            for (std::size_t i = 0; i < x.fields.size(); ++i) {
                const ty::Expr* v = x.fields[i];
                if (v == nullptr && !tuple) {
                    v = sema.initial(e->type, static_cast<std::uint32_t>(i));
                    if (v != nullptr) find_boxes(v);
                }
                if (v == nullptr) continue;
                list.push_back(v);
                at.push_back(i);
            }
            const std::vector<Value> made_ = values(list);
            std::vector<N> mine;
            for (std::size_t i = 0; i < list.size(); ++i) mine.push_back(take(made_[i], list[i]->type));
            if ((is(e->type, "Range") || is(e->type, "ClosedRange")) && mine.size() == 2 && prim_of(e->type->args[0]) != ty::Prim::None && prim_of(e->type->args[0]) != ty::Prim::String && prim_of(e->type->args[0]) != ty::Prim::Character) {
                for (N& m : mine) m = once(m);
                if (!(ir::get<ir::Lit>(mine[0]) != nullptr && ir::get<ir::Lit>(mine[1]) != nullptr)) if_(binary(">", mine[0], mine[1], int_()), [&] { run(call("sw_range_fault", {}, ir::void_type())); });
            }
            N r = fresh(ctype(e->type), tuple ? "tuple" : e->type->nominal->name);
            if (!tuple && at.size() != sema.layout(e->type).fields.size()) set(r, zero(e->type));
            for (std::size_t i = 0; i < at.size(); ++i) {
                if (tuple) set(field(r, "v" + std::to_string(at[i]), ctype(e->type->args[at[i]])), mine[i]);
                else {
                    const ty::Field& f = sema.layout(e->type).fields[at[i]];
                    if (!f.weak && !f.unowned) set(field(r, field_name(e->type, at[i]), ctype(f.type)), mine[i]);
                    else {
                        set(field(r, field_name(e->type, at[i]), object), call("sw_weak_make", {weak_pointer(mine[i], f.type)}, object));
                        run(call("sw_release", {weak_pointer(mine[i], f.type)}, ir::void_type()));
                    }
                }
            }
            return own(r, e->type);
        } else if constexpr (std::is_same_v<X, ty::ArrayE>) {
            const ty::Type of = e->type->args[0];
            if (x.elements.empty()) return {zero(e->type)};
            const std::vector<Value> list = values(x.elements);
            N b = keep(call("sw_buffer_make", {address(name(buffer_descriptor(of), named("sw_type"))), num(static_cast<std::int64_t>(list.size()), long_())}, ptr(named("sw_buffer"))), "items");
            const ir::TypeP t = ctype(of);
            for (std::size_t i = 0; i < list.size(); ++i) set(make(ir::Index{.arr = cast(call("sw_items", {b}, void_ptr()), ptr(t)), .index = num(static_cast<std::int64_t>(i))}, t), take(list[i], of));
            set(field(deref(b), "count", int_()), num(static_cast<std::int64_t>(list.size())));
            N r = fresh(ctype(e->type), "array");
            set(field(r, field_name(e->type, 0), b->type), b);
            return own(r, e->type);
        } else if constexpr (std::is_same_v<X, ty::ConvertE>) return convert(e, x);
        else if constexpr (std::is_same_v<X, ty::UnwrapE>) {
            const Value v = value(x.of);
            N of = atom(v.node) ? v.node : is_place(v.node) ? deref(keep(address(v.node))) : keep(v.node);
            if_(not_(has(of, x.of->type)), [&] { run(call("sw_nil_fault", {}, ir::void_type())); });
            return {inside(of, x.of->type), v.owned, v.holder};
        } else if constexpr (std::is_same_v<X, ty::ChainE>) {
            Later later;
            N of;
            if (x.inside->by_address) {
                of = place(x.base, later);
                if (!atom(of)) of = deref(keep(address(of)));
            } else {
                Value v = value(x.base);
                if (!v.owned && !quiet(x.rest) && !stable(x.base)) v = own(take(v, x.base->type), x.base->type);
                of = atom(v.node) ? v.node : is_place(v.node) ? deref(keep(address(v.node))) : keep(v.node);
            }
            const bool nothing = is_void(x.rest->type);
            N r = fresh(ctype(e->type), "chain");
            set(r, zero(e->type));
            if_(has(of, x.base->type), [&] {
                open(true);
                w->places[x.inside] = {inside(of, x.base->type), Hold::Direct};
                if (nothing) {
                    discard(x.rest);
                    set(r, wrap(num(0), e->type));
                } else set(r, x.flat ? owned(x.rest) : wrap(owned(x.rest), e->type));
                close();
            });
            finish(later);
            return own(r, e->type);
        } else if constexpr (std::is_same_v<X, ty::AssignE>) {
            assign(x.target, x.value);
            return {num(0)};
        } else if constexpr (std::is_same_v<X, ty::UpdateE>) {
            update(x);
            return {num(0)};
        } else if constexpr (std::is_same_v<X, ty::AddressE>) {
            Later later;
            return {address(place(x.of, later))};
        } else if constexpr (std::is_same_v<X, ty::PrimitiveE>) return primitive(e, x);
        else if constexpr (std::is_same_v<X, ty::TernaryE>) {
            N c = flag(x.condition);
            const bool counted = shape(e->type) != Shape::Trivial, nothing = is_void(e->type);
            N r = nullptr;
            N a = nullptr, b = nullptr;
            if (!counted && !nothing) {
                auto one = block([&] { a = flag(x.then); });
                auto two = block([&] { b = flag(x.otherwise); });
                if (one.empty() && two.empty()) return {make(ir::Cond{.cond = c, .then = a, .orelse = b}, ctype(e->type))};
                r = fresh(ctype(e->type), "either");
                one.push_back(make(ir::ExprStmt{.expr = make(ir::Assign{.target = r, .value = a}, r->type)}));
                two.push_back(make(ir::ExprStmt{.expr = make(ir::Assign{.target = r, .value = b}, r->type)}));
                emit(make(ir::If{.cond = c, .then = std::move(one), .orelse = std::move(two)}));
                return {r};
            }
            r = nothing ? num(0) : fresh(ctype(e->type), "either");
            const auto side = [&](const ty::Expr* s) {
                open(true);
                if (nothing) discard(s);
                else set(r, owned(s));
                close();
            };
            if_else(c, [&] { side(x.then); }, [&] { side(x.otherwise); });
            return nothing ? Value{r} : own(r, e->type);
        } else if constexpr (std::is_same_v<X, ty::CoalesceE>) {
            const Value v = value(x.of);
            N of = atom(v.node) ? v.node : is_place(v.node) ? deref(keep(address(v.node))) : keep(v.node);
            const bool still = e->type == x.of->type;   // (the result an optional too)
            N r = fresh(ctype(e->type), "value");
            if_else(has(of, x.of->type), [&] {
                open(true);
                set(r, take({still ? of : inside(of, x.of->type)}, e->type));
                close();
            }, [&] {
                open(true);
                set(r, owned(x.otherwise));
                close();
            });
            return own(r, e->type);
        } else if constexpr (std::is_same_v<X, ty::NumberE>) return {number(plain(x.of), x.of->type, e->type, x.truncates)};
        else if constexpr (std::is_same_v<X, ty::CastE>) return cast_to(e, x);
        else if constexpr (std::is_same_v<X, ty::TryE>) {
            if (x.kind == TryKind::Plain) return value(x.of);
            const bool nothing = is_void(x.of->type), force = x.kind != TryKind::Optional;
            N r = force && nothing ? num(0) : fresh(ctype(e->type), "tried");
            if (ir::get<ir::Name>(r) != nullptr) set(r, zero(e->type));
            Target failed = here(), done = here();
            w->catches.push_back(&failed);
            open(true);
            if (nothing) {
                discard(x.of);
                if (!force) set(r, wrap(num(0), e->type));
            } else {
                N v = owned(x.of);
                set(r, force || is_optional(x.of->type) ? v : wrap(v, e->type));
            }
            close();
            w->catches.pop_back();
            if (failed.used) {
                jump(done);
                label(failed);
                run(call(force ? "sw_try_fault" : "sw_forget_error", {}, ir::void_type()));
                label(done);
            }
            return force && nothing ? Value{r} : own(r, e->type);
        } else if constexpr (std::is_same_v<X, ty::IntrinsicE>) return intrinsic(e, x);
        else if constexpr (std::is_same_v<X, ty::TypeE>) return {address(name(descriptor(e->type->args[0]), named("sw_type")))};
        else {
            static_assert(std::is_same_v<X, ty::SequenceE>);
            for (const ty::Stmt* s : x.body) statement(*s);
            if (x.value == nullptr) return {num(0)};
            return value(x.value);
        }
    }, e->form);
}

}  // namespace cb::translate::frontends::swift
