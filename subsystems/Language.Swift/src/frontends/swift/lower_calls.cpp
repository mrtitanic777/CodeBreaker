#include <algorithm>
#include <limits>

#include "lower_internal.hpp"

namespace cb::translate::frontends::swift {

// ---- going through a body

void walk(const ty::Expr* e, const std::function<void(const ty::Expr*)>& f) {
    if (e == nullptr) return;
    f(e);
    const auto all = [&](const std::vector<const ty::Expr*>& list) {
        for (const ty::Expr* x : list) walk(x, f);
    };
    std::visit([&](const auto& x) {
        using X = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<X, ty::JoinE>) all(x.parts);
        else if constexpr (std::is_same_v<X, ty::FieldE> || std::is_same_v<X, ty::ElementE>) walk(x.object, f);
        else if constexpr (std::is_same_v<X, ty::AccessE>) walk(x.object, f), all(x.args);
        else if constexpr (std::is_same_v<X, ty::ObservedE>) walk(x.place, f);
        else if constexpr (std::is_same_v<X, ty::CallE>) walk(x.value, f), walk(x.self, f), all(x.args);
        else if constexpr (std::is_same_v<X, ty::ClosureE>) {
            for (const auto& t : x.closure->taken) walk(t.value, f);
            walk(x.closure->body, f);
        } else if constexpr (std::is_same_v<X, ty::FunctionE>) walk(x.self, f);
        else if constexpr (std::is_same_v<X, ty::CaseE> || std::is_same_v<X, ty::IntrinsicE>) all(x.args);
        else if constexpr (std::is_same_v<X, ty::MakeE>) all(x.fields);
        else if constexpr (std::is_same_v<X, ty::ArrayE>) all(x.elements);
        else if constexpr (std::is_same_v<X, ty::ConvertE>) walk(x.of, f), walk(x.becomes, f);
        else if constexpr (std::is_same_v<X, ty::UnwrapE> || std::is_same_v<X, ty::AddressE> || std::is_same_v<X, ty::NumberE> || std::is_same_v<X, ty::CastE> || std::is_same_v<X, ty::TryE>) walk(x.of, f);
        else if constexpr (std::is_same_v<X, ty::ChainE>) walk(x.base, f), walk(x.rest, f);
        else if constexpr (std::is_same_v<X, ty::AssignE> || std::is_same_v<X, ty::UpdateE>) walk(x.target, f), walk(x.value, f);
        else if constexpr (std::is_same_v<X, ty::PrimitiveE>) walk(x.left, f), walk(x.right, f);
        else if constexpr (std::is_same_v<X, ty::TernaryE>) walk(x.condition, f), walk(x.then, f), walk(x.otherwise, f);
        else if constexpr (std::is_same_v<X, ty::CoalesceE>) walk(x.of, f), walk(x.otherwise, f);
        else if constexpr (std::is_same_v<X, ty::SequenceE>) walk(x.body, f), walk(x.value, f);
    }, e->form);
}
namespace {
void walk_pattern(const ty::Pattern* p, const std::function<void(const ty::Expr*)>& f) {
    if (p == nullptr) return;
    if (const auto* t = std::get_if<ty::TupleP>(&p->form)) for (const ty::Pattern* x : t->elements) walk_pattern(x, f);
    else if (const auto* c = std::get_if<ty::CaseP>(&p->form)) for (const ty::Pattern* x : c->values) walk_pattern(x, f);
    else if (const auto* k = std::get_if<ty::CastP>(&p->form)) walk_pattern(k->of, f);
    else if (const auto* q = std::get_if<ty::TestP>(&p->form)) walk(q->test, f);
}
}  // namespace
void walk(const ty::Body& body, const std::function<void(const ty::Expr*)>& f) {
    const auto conditions = [&](const std::vector<ty::Condition>& list) {
        for (const ty::Condition& c : list) walk(c.value, f), walk_pattern(c.pattern, f);
    };
    for (const ty::Stmt* s : body)
        std::visit([&](const auto& x) {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, ty::ExprS> || std::is_same_v<X, ty::ReturnS> || std::is_same_v<X, ty::ThrowS>) walk(x.value, f);
            else if constexpr (std::is_same_v<X, ty::VariableS>) walk_pattern(x.pattern, f), walk(x.value, f);
            else if constexpr (std::is_same_v<X, ty::IfS>) conditions(x.conditions), walk(x.then, f), walk(x.otherwise, f);
            else if constexpr (std::is_same_v<X, ty::GuardS>) conditions(x.conditions), walk(x.otherwise, f);
            else if constexpr (std::is_same_v<X, ty::WhileS>) conditions(x.conditions), walk(x.body, f);
            else if constexpr (std::is_same_v<X, ty::RepeatS>) walk(x.body, f), walk(x.condition, f);
            else if constexpr (std::is_same_v<X, ty::RangeS>) walk(x.low, f), walk(x.high, f), walk(x.where, f), walk(x.body, f);
            else if constexpr (std::is_same_v<X, ty::ForS>) walk(x.made, f), walk(x.next, f), walk_pattern(x.pattern, f), walk(x.where, f), walk(x.body, f);
            else if constexpr (std::is_same_v<X, ty::SwitchS>) {
                walk(x.subject, f);
                for (const auto& a : x.arms) {
                    for (const auto& i : a.items) walk_pattern(i.pattern, f), walk(i.where, f);
                    walk(a.body, f);
                }
            } else if constexpr (std::is_same_v<X, ty::DoS>) {
                walk(x.body, f);
                for (const auto& c : x.clauses) walk_pattern(c.pattern, f), walk(c.where, f), walk(c.body, f);
            } else if constexpr (std::is_same_v<X, ty::DeferS>) walk(x.body, f);
        }, s->form);
}

// ---- what closures and inner functions use from around them

std::vector<ty::Variable*> Lower::captures_of(const ty::Function* f) {
    if (!f->local) return {};
    if (const auto at = captured.find(f); at != captured.end()) return at->second;
    std::vector<ty::Variable*> out;
    std::vector<const ty::Function*> seen{f};
    for (std::size_t i = 0; i < seen.size(); ++i) {
        for (ty::Variable* v : seen[i]->uses.variables)
            if (!v->global && v->owner != f && std::ranges::find(out, v) == out.end()) out.push_back(v);
        for (const ty::Function* g : seen[i]->uses.functions)
            if (g->local && std::ranges::find(seen, g) == seen.end()) seen.push_back(g);
    }
    return captured[f] = out;
}
std::vector<ty::Variable*> Lower::captures(const ty::Uses& uses, const void* owner) {
    std::vector<ty::Variable*> out;
    const auto add = [&](ty::Variable* v) {
        if (!v->global && v->owner != owner && std::ranges::find(out, v) == out.end()) out.push_back(v);
    };
    for (ty::Variable* v : uses.variables) add(v);
    for (const ty::Function* f : uses.functions)
        for (ty::Variable* v : captures_of(f)) add(v);
    return out;
}
void Lower::find_boxes(const ty::Expr* e) {
    const std::function<void(const ty::Expr*)> look = [&](const ty::Expr* x) {
        const auto inner = [&](const ty::Function* f) {
            if (f != nullptr && f->local && looked_in.insert(f).second) find_boxes(f->body);
        };
        if (const auto* c = std::get_if<ty::ClosureE>(&x->form)) {
            for (ty::Variable* v : captures(c->closure->uses, c->closure)) v->in_closure = true;
        } else if (const auto* k = std::get_if<ty::CallE>(&x->form)) inner(k->function);
        else if (const auto* f = std::get_if<ty::FunctionE>(&x->form)) {
            inner(f->function);
            for (ty::Variable* v : captures_of(f->function)) v->in_closure = true;
        }
    };
    walk(e, look);
}
void Lower::find_boxes(const ty::Body& b) {
    const ty::Expr whole{{}, nullptr, ty::SequenceE{b, nullptr}};
    find_boxes(&whole);
}

// ---- functions

std::string Lower::function(const ty::Function* f) {
    if (f->role == ty::Role::External) return f->external;
    std::string& n = function_names[f];
    if (n.empty()) {
        n = "f" + std::to_string(f->id) + "_" + readable(f->name);
        const std::string mine = n;
        work.push_back([this, f, mine] { write_function(f, mine); });
    }
    return n;
}
std::vector<N> Lower::capture_params(const ty::Function* f) {
    std::vector<N> out;
    for (const ty::Variable* v : captures_of(f)) out.push_back(param("at_" + readable(v->name) + "_" + std::to_string(v->id), boxed(v) ? ptr(named(v->weak || v->unowned ? "sw_weak_box" : box_struct(v->type))) : ptr(v->weak || v->unowned ? ptr(named("sw_obj")) : ctype(v->type))));
    return out;
}
std::vector<N> Lower::capture_arguments(const ty::Function* f) {
    std::vector<N> out;
    for (const ty::Variable* v : captures_of(f)) {
        const Held& h = held(v);
        out.push_back(boxed(v) ? h.node : address(variable(v)));
    }
    return out;
}

void Lower::write_function(const ty::Function* f, const std::string& cname) {
    sema.check(f);
    find_boxes(f->body);
    const bool init = f->role == ty::Role::Initializer, of_class = init && is_class(f->self);
    const ir::TypeP result = of_class ? (f->failable ? int_() : ir::void_type()) : result_type(f->result);
    std::vector<N> params;
    std::vector<std::pair<const ty::Variable*, Held>> places;
    if (f->self_variable != nullptr && (!init || of_class)) {
        const ir::TypeP t = f->self_by_address ? ptr(ctype(f->self)) : ctype(f->self);
        params.push_back(param("self", t));
        places.push_back({f->self_variable, {name("self", t), f->self_by_address ? Hold::Address : Hold::Direct}});
    }
    if (f->local) {
        const auto list = captures_of(f);
        const auto held_ = capture_params(f);
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& p = std::get<ir::Param>(held_[i]->kind);
            params.push_back(held_[i]);
            places.push_back({list[i], {name(p.sym->name, p.type), boxed(list[i]) ? Hold::Box : Hold::Address}});
        }
    }
    for (const ty::Variable* v : f->params) {
        const ir::TypeP t = v->by_address ? ptr(ctype(v->type)) : ctype(v->type);
        const std::string n = (readable(v->name).empty() ? "p" : readable(v->name)) + "_" + std::to_string(v->id);
        params.push_back(param(n, t));
        places.push_back({v, {name(n, t), v->by_address ? Hold::Address : Hold::Direct}});
    }
    writing(cname, result, std::move(params), [&] {
        w->owner = w->function = f;
        w->result = f->result;
        for (const auto& [v, h] : places) w->places[v] = h;
        if (init) {
            bool passes_on = false;   // to another initialiser, which gives the fields their first values
            walk(f->body, [&](const ty::Expr* e) {
                const auto is_self = [&](const ty::Expr* x) {
                    while (x != nullptr) {
                        if (const auto* c = std::get_if<ty::ConvertE>(&x->form)) x = c->of;
                        else break;
                    }
                    const auto* v = x != nullptr ? std::get_if<ty::VariableE>(&x->form) : nullptr;
                    return v != nullptr && v->variable == f->self_variable;
                };
                if (const auto* a = std::get_if<ty::AssignE>(&e->form)) passes_on |= !of_class && is_self(a->target);
                if (const auto* c = std::get_if<ty::CallE>(&e->form)) passes_on |= of_class && c->function != nullptr && c->function->role == ty::Role::Initializer && c->function->self == f->self && is_self(c->self);
            });
            if (!of_class) declare(f->self_variable, zero(f->self));
            const ty::Layout& l = sema.layout(f->self);
            const std::size_t first = l.base != nullptr ? sema.layout(l.base).fields.size() : 0;
            if (!passes_on)
                for (std::size_t i = first; i < l.fields.size(); ++i) {
                    const ty::Expr* v = sema.initial(f->self, static_cast<std::uint32_t>(i));
                    if (v == nullptr) continue;
                    find_boxes(v);
                    open();
                    N made_ = owned(v);
                    N self = variable(f->self_variable);
                    N object = of_class ? deref(self) : self;
                    if (l.fields[i].weak || l.fields[i].unowned) {
                        run(call("sw_weak_store", {address(field(object, field_name(f->self, i), ptr(named("sw_obj")))), weak_pointer(made_, l.fields[i].type)}, ir::void_type()));
                        run(call("sw_release", {weak_pointer(made_, l.fields[i].type)}, ir::void_type()));
                    } else set(field(object, field_name(f->self, i), ctype(l.fields[i].type)), made_);
                    close();
                }
        }
        body(f->body);
        if (init && !w->dead) return_self();
    });
}
void Lower::return_self() {
    const ty::Function* f = w->function;
    if (is_class(f->self)) return leave_function(f->failable ? num(1) : nullptr);
    N self = variable(f->self_variable);
    const std::vector<Scope> before = w->scopes;
    if (boxed(f->self_variable)) self = take({self}, f->self);
    else if (shape(f->self) != Shape::Trivial)
        for (Scope& s : w->scopes) std::erase_if(s.items, [&](const Cleanup& c) { return c.place == held(f->self_variable).node; });
    leave_function(f->failable ? wrap(self, f->result) : self);
    w->scopes = before;
}

// ---- calls

N Lower::code_of(const ty::Function* f, N self) {
    const auto all = sema.slots(f->self);
    const auto at = std::ranges::find(all, f);
    if (at == all.end()) return nullptr;
    return make(ir::Index{.arr = field(deref(class_of(self)), "slots", ptr(void_ptr())), .index = num(at - all.begin())}, void_ptr());
}
N Lower::self_argument(const ty::Expr* self, const ty::Function* f, Later& later, bool others_quiet) {
    if (f->self_by_address) {
        if (f->mutating) return address(place(self, later));
        Value v = value(self);
        if (!v.owned && !(stable(self) || (trusted(f) && others_quiet))) v = own(take(v, self->type), self->type);
        return address(addressable(v.node));
    }
    Value v = trusted(f) && others_quiet ? value(self) : steady(self);
    return f->self == nullptr ? v.node : cast(v.node, ctype(f->self));
}
std::vector<N> Lower::arguments(const std::vector<const ty::Expr*>& args, Later& later, bool careful) {
    std::vector<const ty::Expr*> plain_;
    for (const ty::Expr* a : args)
        if (!std::holds_alternative<ty::AddressE>(a->form)) plain_.push_back(a);
    const bool changes = plain_.size() != args.size();
    std::vector<Value> made_ = values(plain_);
    for (std::size_t i = 0; i < made_.size(); ++i)
        if (!made_[i].owned && ((careful && !stable(plain_[i])) || (changes && !settled(plain_[i])))) {
            if (shape(plain_[i]->type) != Shape::Trivial) made_[i] = own(take(made_[i], plain_[i]->type), plain_[i]->type);
            else if (changes && ir::get<ir::Lit>(made_[i].node) == nullptr) made_[i].node = keep(made_[i].node);
        }
    std::vector<N> out;
    std::size_t next_ = 0;
    for (const ty::Expr* a : args) {
        if (const auto* x = std::get_if<ty::AddressE>(&a->form)) out.push_back(address(place(x->of, later)));
        else out.push_back(made_[next_++].node);
    }
    return out;
}
void Lower::raise() {
    if (w->catches.empty()) return leave_function(nullptr);
    jump(*w->catches.back());
}
void Lower::look_for_error() {
    if_(field(name("sw_error", named("sw_any")), "box", ptr(named("sw_obj"))), [&] { raise(); });
}
Lower::Value Lower::given(N c, ty::Type t, bool throws, Later* later) {
    const bool nothing = is_void(t) || is_never(t);
    N r = nothing ? num(0) : keep(c, "r");
    if (nothing) run(c);
    if (is_never(t)) {
        w->dead = true;
        return {num(0)};
    }
    if (later != nullptr) finish(*later);
    if (throws) look_for_error();
    return nothing ? Value{r} : own(r, t);
}
Lower::Value Lower::call_with(const ty::Function* f, const ty::Expr* self, const std::vector<const ty::Expr*>& args, bool dynamic, bool throws) {
    Later later;
    const bool careful = !trusted(f);
    std::vector<N> all;
    N code = nullptr;
    const bool first = self != nullptr && !f->is_static && !f->mutating;
    const bool quiet_args = std::ranges::all_of(args, [&](const ty::Expr* a) { return !std::holds_alternative<ty::AddressE>(a->form) && quiet(a); });
    if (first) {
        N s = self_argument(self, f, later, quiet_args);
        if (dynamic || !quiet_args) s = once(s);
        if (!quiet_args && !f->self_by_address && shape(self->type) == Shape::Trivial && !settled(self)) s = keep(s);
        if (dynamic) code = code_of(f, s);
        all.push_back(s);
    }
    if (f->local)
        for (N c : capture_arguments(f)) all.push_back(c);
    for (N a : arguments(args, later, careful)) all.push_back(a);
    if (self != nullptr && !f->is_static && f->mutating) all.insert(all.begin(), self_argument(self, f, later));
    const ir::TypeP result = result_type(f->result);
    return given(code != nullptr ? call_pointer(code, std::move(all), result) : call(function(f), std::move(all), result), f->result, throws, &later);
}
Lower::Value Lower::call_requirement(const ty::Requirement& r, const ty::Expr* self, const std::vector<const ty::Expr*>& args, bool throws) {
    Later later;
    N any;
    if (r.member->mutating) {
        any = deref(keep(address(place(self, later))));
        run(call("sw_own_any", {address(any)}, ir::void_type()));
    } else {
        const Value v = steady(self);
        any = atom(v.node) ? v.node : keep(v.node);
    }
    std::vector<N> all{field(any, "box", ptr(named("sw_obj")))};
    N code = make(ir::Index{.arr = field(any, "table", ptr(void_ptr())), .index = num(r.slot)}, void_ptr());
    for (N a : arguments(args, later, true)) all.push_back(a);
    return given(call_pointer(code, std::move(all), result_type(r.type->result)), r.type->result, throws, &later);
}
Lower::Value Lower::call_function(const ty::Expr* e, const ty::CallE& c) {
    if (c.requirement) return call_requirement(*c.requirement, c.self, c.args, c.throws);
    if (c.value != nullptr) {
        const Value f = steady(c.value);
        N closure_ = once(f.node);
        Later later;
        std::vector<N> all{closure_};
        for (N a : arguments(c.args, later, true)) all.push_back(a);
        return given(call_pointer(field(deref(closure_), "code", void_ptr()), std::move(all), result_type(e->type)), e->type, c.throws, &later);
    }
    if (c.function->role == ty::Role::Initializer) return initialise(e, c);
    const Value v = call_with(c.function, c.self, c.args, c.dynamic, c.throws);
    return v;
}
Lower::Value Lower::initialise(const ty::Expr* e, const ty::CallE& c) {
    const ty::Function* f = c.function;
    if (!is_class(f->self)) {
        Later later;
        std::vector<N> all = arguments(c.args, later, !trusted(f));
        return given(call(function(f), std::move(all), result_type(f->result)), f->result, c.throws, &later);
    }
    Later later;
    std::vector<N> all = arguments(c.args, later, true);
    if (c.self != nullptr) {   // from another initialiser
        all.insert(all.begin(), cast(plain(c.self), ctype(f->self)));
        N made_ = call(function(f), std::move(all), f->failable ? int_() : ir::void_type());
        if (!f->failable) return given(made_, sema.void_type(), c.throws, &later);
        N ok = keep(made_, "ok");
        finish(later);
        if (c.throws) look_for_error();
        if_(not_(ok), [&] { leave_function(num(0)); });
        return {num(0)};
    }
    (void)e;
    N object = keep(cast(call("sw_new", {address(name(descriptor(f->self), named("sw_type")))}, ptr(named("sw_obj"))), ctype(f->self)), "object");
    all.insert(all.begin(), object);
    Value v = own(object, f->self);
    N made_ = call(function(f), std::move(all), f->failable ? int_() : ir::void_type());
    if (f->failable) {
        N ok = keep(made_, "ok");
        finish(later);
        if (c.throws) look_for_error();
        if_(not_(ok), [&] {
            run(call("sw_release", {cast(object, void_ptr())}, ir::void_type()));
            set(object, null(object->type));
        });
        return {object, true, object};
    }
    run(made_);
    finish(later);
    if (c.throws) look_for_error();
    return v;
}

// ---- closures

ir::TypeP Lower::captured_type(const ty::Variable* v) {
    if (boxed(v)) return ptr(named(v->weak || v->unowned ? "sw_weak_box" : box_struct(v->type)));
    if (v->weak || v->unowned) return ptr(named("sw_obj"));
    return by_pointer(v) ? ptr(ctype(v->type)) : ctype(v->type);
}
static std::string captured_name(const ty::Variable* v) { return "c_" + (readable(v->name).empty() ? "value" : readable(v->name)) + "_" + std::to_string(v->id); }

void Lower::capture(N k, const std::vector<ty::Variable*>& list) {
    for (const ty::Variable* v : list) {
        const ir::TypeP t = captured_type(v);
        N to = field(k, captured_name(v), t);
        if (boxed(v)) {
            set(to, held(v).node);
            run(call("sw_retain", {cast(to, void_ptr())}, ir::void_type()));
        } else if (v->weak || v->unowned) {
            set(to, variable(v));
            run(call("sw_weak_retain", {cast(to, void_ptr())}, ir::void_type()));
        } else if (by_pointer(v)) set(to, address(variable(v)));
        else {
            set(to, variable(v));
            retain(to, v->type);
        }
    }
}
void Lower::open_captures(N k, const std::vector<ty::Variable*>& list) {
    for (const ty::Variable* v : list) w->places[v] = {field(k, captured_name(v), captured_type(v)), boxed(v) ? Hold::Box : !v->weak && !v->unowned && by_pointer(v) ? Hold::Address : Hold::Direct};
}
std::string Lower::closure_descriptor(const std::string& k, const std::vector<ty::Variable*>& list, ty::Type self) {
    const std::string d = "of_" + k;
    const auto word = [&](const std::string& s) { return make(ir::Lit{.value = s}, ptr(prim(ir::Prim::Char))); };
    N none = num(0);
    const bool drops = (self != nullptr && shape(self) != Shape::Trivial) || std::ranges::any_of(list, [&](const ty::Variable* v) { return boxed(v) || v->weak || v->unowned || (!by_pointer(v) && shape(v->type) != Shape::Trivial); });
    add_variable(d, named("sw_type"), make(ir::NewArray{.init = {word("(Function)"), word("(Function)"), none, make(ir::SizeOf{.of = named(k)}, int_()), num(0), num(5), none, none, drops ? function_name("end_" + k) : none}}, named("sw_type")));
    if (drops)
        work.push_back([this, k, list, self] {
            writing("end_" + k, ir::void_type(), {param("at", void_ptr())}, [&] {
                N c = deref(keep(cast(name("at", void_ptr()), ptr(named(k))), "c"));
                if (self != nullptr) drop(field(c, "self", ctype(self)), self);
                for (const ty::Variable* v : list) {
                    N at = field(c, captured_name(v), captured_type(v));
                    if (boxed(v)) run(call("sw_release", {cast(at, void_ptr())}, ir::void_type()));
                    else if (v->weak || v->unowned) run(call("sw_weak_release", {cast(at, void_ptr())}, ir::void_type()));
                    else if (!by_pointer(v)) drop(at, v->type);
                }
            });
        });
    return d;
}

Lower::Value Lower::closure(const ty::Expr* e, const ty::Closure& c) {
    const ir::TypeP kind = ptr(named("sw_closure"));
    std::vector<ty::Variable*> list = captures(c.uses, &c);
    const std::vector<ty::Variable*> outside = list;
    for (const auto& t : c.taken) list.push_back(t.variable);
    std::string& n = closure_names[&c];
    const bool first = n.empty();
    if (first) n = "K" + std::to_string(c.id);
    const std::string k = n, code = "code_" + k;
    if (first) {
        if (!list.empty()) {
            std::vector<std::pair<std::string, ir::TypeP>> fields{{"head", named("sw_obj")}, {"code", void_ptr()}};
            for (const ty::Variable* v : list) fields.emplace_back(captured_name(v), captured_type(v));
            add_struct(k, "struct", fields);
            (void)closure_descriptor(k, list, nullptr);
        } else add_variable("it_" + k, named("sw_closure"), make(ir::NewArray{.init = {make(ir::NewArray{.init = {address(name("sw_function_type", named("sw_type"))), num(0x40000000), num(0), num(0)}}, named("sw_obj")), function_name(code)}}, named("sw_closure")));
        const ty::Closure* what = &c;
        const ty::Type type = c.type;
        work.push_back([this, what, type, list, k, code, kind] {
            std::vector<N> params{param("closure", kind)};
            for (const ty::Variable* v : what->params) params.push_back(param((readable(v->name).empty() ? "p" : readable(v->name)) + "_" + std::to_string(v->id), v->by_address ? ptr(ctype(v->type)) : ctype(v->type)));
            const std::vector<N> given_ = params;
            writing(code, result_type(type->result), std::move(params), [&] {
                w->owner = what;
                w->result = type->result;
                if (!list.empty()) open_captures(deref(keep(cast(name("closure", kind), ptr(named(k))), "c")), list);
                for (std::size_t i = 0; i < what->params.size(); ++i) {
                    const auto& p = std::get<ir::Param>(given_[i + 1]->kind);
                    w->places[what->params[i]] = {name(p.sym->name, p.type), what->params[i]->by_address ? Hold::Address : Hold::Direct};
                }
                body(what->body);
            });
        });
    }
    if (list.empty()) return {address(name("it_" + k, named("sw_closure")))};
    std::vector<N> taken;
    for (const auto& t : c.taken) taken.push_back(owned(t.value));
    N it = keep(cast(call("sw_new", {address(name("of_" + k, named("sw_type")))}, ptr(named("sw_obj"))), ptr(named(k))), "closure");
    set(field(deref(it), "code", void_ptr()), function_name(code));
    capture(deref(it), outside);
    for (std::size_t i = 0; i < taken.size(); ++i) {
        const ty::Variable* v = c.taken[i].variable;
        N to = field(deref(it), captured_name(v), captured_type(v));
        if (boxed(v)) set(to, new_box(v, taken[i]));
        else if (v->weak || v->unowned) {
            set(to, call("sw_weak_make", {weak_pointer(taken[i], v->type)}, to->type));
            run(call("sw_release", {weak_pointer(taken[i], v->type)}, ir::void_type()));
        } else set(to, taken[i]);
    }
    return own(keep(cast(it, kind), "f"), e->type);
}

std::string Lower::function_adapter(const ty::Function* f) {
    std::string& n = made["adapter " + function(f)];
    if (!n.empty()) return n;
    n = "as_value_" + function(f);
    const std::string mine = n;
    work.push_back([this, f, mine] {
        std::vector<N> params{param("closure", ptr(named("sw_closure")))}, args;
        for (std::size_t i = 0; i < f->params.size(); ++i) {
            const ty::Variable* v = f->params[i];
            const ir::TypeP t = v->by_address ? ptr(ctype(v->type)) : ctype(v->type);
            params.push_back(param("a" + std::to_string(i), t));
            args.push_back(name("a" + std::to_string(i), t));
        }
        const ir::TypeP result = result_type(f->result);
        writing("code_" + mine, result, std::move(params), [&] {
            if (result->kind() == "void") run(call(function(f), args, result));
            else leave_function(call(function(f), args, result));
        });
    });
    add_variable(mine, named("sw_closure"), make(ir::NewArray{.init = {make(ir::NewArray{.init = {address(name("sw_function_type", named("sw_type"))), num(0x40000000), num(0), num(0)}}, named("sw_obj")), function_name("code_" + mine)}}, named("sw_closure")));
    return mine;
}
Lower::Value Lower::function_value(const ty::Expr* e, const ty::FunctionE& x) {
    const ty::Function* f = x.function;
    const ir::TypeP kind = ptr(named("sw_closure"));
    const auto list = captures_of(f);
    if (x.self == nullptr && list.empty()) return {address(name(function_adapter(f), named("sw_closure")))};
    const ty::Type self = x.self != nullptr ? x.self->type : nullptr;
    std::string& k = made["bound " + function(f)];
    if (k.empty()) {
        k = "KF" + std::to_string(f->id);
        const std::string mine = k;
        std::vector<std::pair<std::string, ir::TypeP>> fields{{"head", named("sw_obj")}, {"code", void_ptr()}};
        if (self != nullptr) fields.emplace_back("self", ctype(self));
        for (const ty::Variable* v : list) fields.emplace_back(captured_name(v), captured_type(v));
        add_struct(mine, "struct", fields);
        (void)closure_descriptor(mine, list, self);
        work.push_back([this, f, self, list, mine, kind] {
            std::vector<N> params{param("closure", kind)}, args;
            for (std::size_t i = 0; i < f->params.size(); ++i) {
                const ty::Variable* v = f->params[i];
                const ir::TypeP t = v->by_address ? ptr(ctype(v->type)) : ctype(v->type);
                params.push_back(param("a" + std::to_string(i), t));
                args.push_back(name("a" + std::to_string(i), t));
            }
            const ir::TypeP result = result_type(f->result);
            writing("code_" + mine, result, std::move(params), [&] {
                N c = deref(keep(cast(name("closure", kind), ptr(named(mine))), "c"));
                open_captures(c, list);
                std::vector<N> all;
                N code = nullptr;
                if (self != nullptr) {
                    N at = field(c, "self", ctype(self));
                    all.push_back(f->self_by_address ? address(at) : cast(at, ctype(f->self)));
                    if (is_class(f->self)) code = code_of(f, all[0]);
                }
                for (N a : capture_arguments(f)) all.push_back(a);
                all.insert(all.end(), args.begin(), args.end());
                N r = code != nullptr ? call_pointer(code, std::move(all), result) : call(function(f), std::move(all), result);
                if (result->kind() == "void") run(r);
                else leave_function(keep(r));
            });
        });
    }
    N mine_self = x.self != nullptr ? owned(x.self) : nullptr;
    N it = keep(cast(call("sw_new", {address(name("of_" + k, named("sw_type")))}, ptr(named("sw_obj"))), ptr(named(k))), "closure");
    set(field(deref(it), "code", void_ptr()), function_name("code_" + k));
    if (mine_self != nullptr) set(field(deref(it), "self", ctype(self)), mine_self);
    capture(deref(it), list);
    return own(keep(cast(it, kind), "f"), e->type);
}

// ---- the calls that are the compiler's

Lower::Value Lower::intrinsic(const ty::Expr* e, const ty::IntrinsicE& i) {
    const std::string& n = i.name;
    const auto is_it = [&](const char* s) { return n == s; };
    const ir::TypeP bytes = ptr(prim(ir::Prim::Char));
    if (is_it("describe") || is_it("debug_describe")) return describe(i.args[0], n[1] == 'e' && n[2] == 'b');
    if (is_it("print")) {
        const bool several = i.args.size() > 2;
        std::vector<const ty::Expr*> parts;
        for (std::size_t k = several ? 2 : 1; k < i.args.size(); ++k) {
            if (k > 2) parts.push_back(i.args[1]);
            parts.push_back(i.args[k]);
        }
        parts.push_back(i.args[0]);
        const auto* text = std::get_if<ty::StringE>(&parts.back()->form);
        if (parts.size() == 2 && text != nullptr && text->text == "\n" && prim_of(parts[0]->type) == ty::Prim::String && !std::holds_alternative<ty::JoinE>(parts[0]->form) && !std::holds_alternative<ty::IntrinsicE>(parts[0]->form)) {
            run(call("sw_print_line", {plain(parts[0])}, ir::void_type()));
            return {num(0)};
        }
        ty::JoinE all{std::move(parts)};
        run(call("sw_print", {join(all).node}, ir::void_type()));
        return {num(0)};
    }
    if (is_it("type_of")) {
        const ty::Type t = i.args[0]->type;
        const Value v = value(i.args[0]);
        if (is_class(t)) return {keep(class_of(once(v.node)))};
        if (is_existential(t)) return {keep(field(deref(field(once(v.node), "box", ptr(named("sw_obj")))), "type", ptr(named("sw_type"))))};
        return {address(name(descriptor(t), named("sw_type")))};
    }
    if (is_it("swap")) {
        Later later;
        N a = keep(address(place(std::get<ty::AddressE>(i.args[0]->form).of, later)));
        N b = keep(address(place(std::get<ty::AddressE>(i.args[1]->form).of, later)));
        N t = keep(deref(a));
        set(deref(a), deref(b));
        set(deref(b), t);
        finish(later);
        return {num(0)};
    }
    if (is_it("is_nil")) return {unary("!", has(value(i.args[0]).node, i.args[0]->type), bool_())};
    if (is_it("raw_value")) {
        const ty::Type t = i.args[0]->type;
        const ty::Layout& l = sema.layout(t);
        N v = once(plain(i.args[0]));
        const auto raw = [&](const ty::Case& c) -> N {
            if (const auto* s = std::get_if<std::string>(&*c.raw)) return s->empty() ? null(ctype(e->type)) : cast(address(name(string_literal(*s), named("sw_text" + std::to_string(s->size())))), ctype(e->type));
            if (const auto* d = std::get_if<double>(&*c.raw)) return make(ir::Lit{.value = *d}, ctype(e->type));
            return num(std::get<std::int64_t>(*c.raw), ctype(e->type));
        };
        // (`0, 1, 2 ...` is the case's number)
        bool counts = true;
        for (std::size_t c = 0; c < l.cases.size(); ++c) counts &= l.cases[c].raw && std::holds_alternative<std::int64_t>(*l.cases[c].raw) && std::get<std::int64_t>(*l.cases[c].raw) == static_cast<std::int64_t>(c);
        if (counts) return {cast(v, ctype(e->type))};
        std::string& table_ = made["raw " + key(t)];
        if (table_.empty()) {
            table_ = "raw_" + tag_of(t);
            std::vector<N> list;
            for (const ty::Case& c : l.cases) list.push_back(raw(c));
            const ir::TypeP type = ir::make_type(ir::ArrayType{.elem = ctype(e->type), .count = list.size()});
            add_variable(table_, type, make(ir::NewArray{.init = std::move(list)}, type));
        }
        return {make(ir::Index{.arr = name(table_, ptr(ctype(e->type))), .index = v}, ctype(e->type))};
    }
    if (is_it("from_raw")) {
        const ty::Type t = e->type->args[0];
        const ty::Layout& l = sema.layout(t);
        const Value v = value(i.args[0]);
        N x = once(v.node);
        N r = fresh(ctype(e->type), "case");
        set(r, zero(e->type));
        for (std::size_t c = 0; c < l.cases.size(); ++c) {
            N same;
            if (const auto* s = std::get_if<std::string>(&*l.cases[c].raw)) same = call("sw_string_equal", {x, s->empty() ? null(x->type) : cast(address(name(string_literal(*s), named("sw_text" + std::to_string(s->size())))), x->type)}, int_());
            else if (const auto* d = std::get_if<double>(&*l.cases[c].raw)) same = binary("==", x, make(ir::Lit{.value = *d}, x->type), int_());
            else same = binary("==", x, num(std::get<std::int64_t>(*l.cases[c].raw), x->type), int_());
            if_(same, [&] { set(r, wrap(make_case(t, c, {}), e->type)); });
        }
        return own(r, e->type);
    }
    if (is_it("case_index")) return {cast(case_of(once(plain(i.args[0])), i.args[0]->type), long_())};
    if (is_it("never")) {
        (void)value(i.args[0]);
        w->dead = true;
        return {is_void(e->type) || is_never(e->type) ? num(0) : zero(e->type)};
    }
    if (is_it("discard")) {
        (void)value(i.args[0]);
        return {num(0)};
    }
    if (is_it("equal")) {
        const std::vector<Value> both = values(i.args);
        const ty::Type t = i.type != nullptr ? i.type : i.args[0]->type;
        N a = once(both[0].node), b = once(both[1].node);
        if (is_optional(t)) {   // against nil
            const auto nil = [](const ty::Expr* x) { const auto* c = std::get_if<ty::CaseE>(&x->form); return c != nullptr && c->index == 0; };
            if (nil(i.args[1])) return {unary("!", has(a, t), bool_())};
            if (nil(i.args[0])) return {unary("!", has(b, t), bool_())};
        }
        if (enum_form(t) == EnumForm::Plain && sema.method(t, "==", 2) == nullptr) return {binary("==", a, b, bool_())};
        return {keep(cast(call(equal_function(t), {cast(address(addressable(a)), void_ptr()), cast(address(addressable(b)), void_ptr())}, int_()), bool_()))};
    }
    if (is_it("hashOf")) return {keep(call(hash_function(i.args[0]->type), {cast(address(addressable(value(i.args[0]).node)), void_ptr())}, long_()))};
    if (is_it("bufferMake")) return own(keep(call("sw_buffer_make", {address(name(buffer_descriptor(i.type), named("sw_type"))), plain(i.args[0])}, ptr(named("sw_buffer"))), "items"), e->type);
    if (is_it("bufferCount")) return {cast(call("sw_count", {once(plain(i.args[0]))}, int_()), long_())};
    if (is_it("bufferCapacity")) return {cast(call("sw_capacity", {once(plain(i.args[0]))}, int_()), long_())};
    if (is_it("bufferSetCount")) {
        run(call("sw_set_count", {plain(i.args[0]), plain(i.args[1])}, ir::void_type()));
        return {num(0)};
    }
    if (is_it("bufferAt")) {
        const std::vector<Value> both = values(i.args);
        const ir::TypeP t = ctype(e->type);
        return {address(make(ir::Index{.arr = cast(call("sw_items", {both[0].node}, void_ptr()), t), .index = cast(both[1].node, int_())}, std::get<ir::PtrType>(t->body).to))};
    }
    if (is_it("bufferUnique")) return {call("sw_unique", {once(plain(i.args[0]))}, bool_())};
    if (is_it("bufferMove")) {
        const ty::Type of = i.args[0]->type->args[0];
        std::vector<N> all;
        for (const Value& v : values(i.args)) all.push_back(v.node);
        all.push_back(make(ir::SizeOf{.of = ctype(of)}, int_()));
        run(call("sw_move", std::move(all), ir::void_type()));
        return {num(0)};
    }
    if (is_it("load")) return {deref(once(plain(i.args[0])))};
    if (is_it("take")) return own(keep(deref(plain(i.args[0]))), e->type);
    if (is_it("store") || is_it("initialize")) {
        const std::vector<Value> both = values(i.args);
        N x = take(both[1], i.args[1]->type);
        N at = once(both[0].node);
        if (is_it("store")) store(deref(at), x, i.args[1]->type);
        else set(deref(at), x);
        return {num(0)};
    }
    if (is_it("same")) {
        const std::vector<Value> both = values(i.args);
        return {binary("==", both[0].node, both[1].node, bool_())};
    }
    if (is_it("cast")) {
        const Value v = value(i.args[0]);
        return {cast(v.node, ctype(e->type)), v.owned, v.holder};
    }
    if (is_it("typeName")) {
        const std::string text = type_name(i.type);
        return {cast(address(name(string_literal(text), named("sw_text" + std::to_string(text.size())))), ptr(named("sw_string")))};
    }
    if (is_it("allCases")) {
        const ty::Type t = i.type;
        const ty::Layout& l = sema.layout(t);
        N b = keep(call("sw_buffer_make", {address(name(buffer_descriptor(t), named("sw_type"))), num(static_cast<std::int64_t>(l.cases.size()), long_())}, ptr(named("sw_buffer"))), "items");
        const ir::TypeP c = ctype(t);
        for (std::size_t k = 0; k < l.cases.size(); ++k) set(make(ir::Index{.arr = cast(call("sw_items", {b}, void_ptr()), ptr(c)), .index = num(static_cast<std::int64_t>(k))}, c), make_case(t, k, {}));
        run(call("sw_set_count", {b, num(static_cast<std::int64_t>(l.cases.size()), long_())}, ir::void_type()));
        N r = fresh(ctype(e->type), "array");
        set(field(r, field_name(e->type, 0), b->type), b);
        return own(r, e->type);
    }
    if (is_it("minOf") || is_it("maxOf")) {
        const ty::Prim p = prim_of(e->type);
        const ir::TypeP t = ctype(e->type);
        const unsigned bits = ty::bits_of(p);
        if (!ty::is_signed(p)) return {is_it("minOf") ? num(0, t) : bits == 64 ? make(ir::Lit{.value = std::numeric_limits<std::uint64_t>::max()}, t) : num((std::int64_t{1} << bits) - 1, t)};
        const std::int64_t least = bits == 64 ? std::numeric_limits<std::int64_t>::min() : -(std::int64_t{1} << (bits - 1));
        return {num(is_it("minOf") ? least : -(least + 1), t)};
    }
    if (is_it("bitWidth")) return {num(ty::bits_of(prim_of(i.type != nullptr ? i.type : i.args[0]->type)), long_())};
    if (is_it("objectNumber")) return {keep(call("sw_object_number", {cast(plain(i.args[0]), void_ptr())}, ctype(e->type)))};
    (void)bytes;
    throw Error("the compiler does not know its own '_" + n + "'");
}

}  // namespace cb::translate::frontends::swift
