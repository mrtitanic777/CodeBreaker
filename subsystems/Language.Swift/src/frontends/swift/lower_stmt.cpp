#include <algorithm>

#include "lower_internal.hpp"

namespace cb::translate::frontends::swift {

void Lower::leave_function(N result) {
    if (w->dead) return;
    if (result == nullptr && w->result_type->kind() != "void") result = zero_result();
    unwind(0);
    emit(make(ir::Return{.expr = result}));
    w->dead = true;
}

void Lower::body(const ty::Body& b) {
    open();
    for (const ty::Stmt* s : b) statement(*s);
    close();
}

void Lower::return_(const ty::Expr* e) {
    if (w->function != nullptr && w->function->role == ty::Role::Initializer) {
        if (e == nullptr) return return_self();
        return leave_function(is_class(w->function->self) ? num(0) : zero(w->result));   // `return nil`
    }
    if (e == nullptr) return leave_function(nullptr);
    if (is_void(e->type) || is_never(e->type)) {
        open();
        discard(e);
        close();
        return leave_function(nullptr);
    }
    // a variable of the function's own is given away, not copied
    if (const auto* v = std::get_if<ty::VariableE>(&e->form); v != nullptr && !v->variable->global && !v->variable->weak && !v->variable->unowned && !boxed(v->variable) && shape(e->type) != Shape::Trivial) {
        if (const auto at = w->places.find(v->variable); at != w->places.end() && at->second.hold == Hold::Direct) {
            const N place_ = at->second.node;
            for (Scope& s : w->scopes) {
                const auto c = std::ranges::find_if(s.items, [&](const Cleanup& k) { return k.kind == Cleanup::Kind::Drop && k.place == place_; });
                if (c == s.items.end()) continue;
                const std::vector<Scope> before = w->scopes;
                const bool defers = std::ranges::any_of(before, [](const Scope& x) { return std::ranges::any_of(x.items, [](const Cleanup& k) { return k.kind == Cleanup::Kind::Defer; }); });
                if (defers) break;
                s.items.erase(c);
                leave_function(place_);
                w->scopes = before;
                return;
            }
        }
    }
    open();
    N r = owned(e);
    if (ir::get<ir::Lit>(r) == nullptr) r = keep(r, "result");
    leave_function(r);
    close();
}

// ---- patterns

void Lower::match(const ty::Pattern* p, N v, Target& otherwise, Bindings& b) {
    if (std::holds_alternative<ty::AnyP>(p->form)) return;
    if (const auto* x = std::get_if<ty::BindP>(&p->form)) {
        b.emplace_back(x->variable, v);
        return;
    }
    if (!atom(v)) v = is_place(v) ? deref(keep(address(v))) : keep(v);
    if (const auto* t = std::get_if<ty::TupleP>(&p->form)) {
        for (std::size_t i = 0; i < t->elements.size(); ++i) match(t->elements[i], field(v, "v" + std::to_string(i), ctype(p->type->args[i])), otherwise, b);
        return;
    }
    if (const auto* c = std::get_if<ty::CaseP>(&p->form)) {
        if (is_optional(p->type)) jump_if(c->index == 1 ? not_(has(v, p->type)) : has(v, p->type), otherwise);
        else if (sema.layout(p->type).cases.size() > 1) jump_if(binary("!=", case_of(v, p->type), num(c->index), int_()), otherwise);
        for (std::size_t i = 0; i < c->values.size(); ++i) match(c->values[i], payload(v, p->type, c->index, i), otherwise, b);
        return;
    }
    if (const auto* k = std::get_if<ty::CastP>(&p->form)) {
        jump_if(not_(is_type(v, p->type, k->to)), otherwise);
        if (k->of == nullptr) return;
        const Value got = own(as_type(v, p->type, k->to), k->to);
        N at = got.node;
        match(k->of, at, otherwise, b);
        return;
    }
    const auto& t = std::get<ty::TestP>(p->form);
    w->places[t.subject] = {v, Hold::Direct};
    jump_if(not_(flag(t.test)), otherwise);
}
std::vector<std::pair<const ty::Variable*, N>> Lower::copies(const Bindings& b) {
    std::vector<std::pair<const ty::Variable*, N>> out;
    for (const auto& [v, n] : b) {
        // the only value held by something of ours: it is moved
        N holder = nullptr;
        if (b.size() == 1 && shape(v->type) != Shape::Trivial)
            for (const Cleanup& c : w->scopes.back().items)
                if (c.kind == Cleanup::Kind::Drop && c.place == n) holder = n;
        out.emplace_back(v, take({n, holder != nullptr, holder}, v->type));
    }
    return out;
}
void Lower::bind(const Bindings& b) {
    for (const auto& [v, n] : copies(b)) declare(v, n);
}
void Lower::bind_pattern(const ty::Pattern* p, N owned_) {
    if (const auto* x = std::get_if<ty::BindP>(&p->form)) return declare(x->variable, owned_);
    if (std::holds_alternative<ty::AnyP>(p->form)) {
        (void)own(owned_, p->type);
        return;
    }
    if (const auto* t = std::get_if<ty::TupleP>(&p->form)) {   // each part goes where it is named
        N all = once(owned_);
        for (std::size_t i = 0; i < t->elements.size(); ++i) bind_pattern(t->elements[i], keep(field(all, "v" + std::to_string(i), ctype(p->type->args[i]))));
        return;
    }
    Target never = here();
    Bindings b;
    match(p, own(keep(owned_), p->type).node, never, b);
    bind(b);
    if (never.used) {
        Target over = here();
        jump(over);
        label(never);
        run(call("sw_nil_fault", {}, ir::void_type()));
        label(over);
    }
}
void Lower::conditions(const std::vector<ty::Condition>& list, Target& otherwise) {
    for (const ty::Condition& c : list) {
        if (c.pattern == nullptr) {
            jump_if(not_(flag(c.value)), otherwise);
            continue;
        }
        open();
        const Value v = value(c.value);
        Bindings b;
        match(c.pattern, v.node, otherwise, b);
        // `if let x = f()`: what f gave is x
        std::vector<std::pair<const ty::Variable*, N>> made_;
        const auto* whole = std::get_if<ty::CaseP>(&c.pattern->form);
        if (v.owned && b.size() == 1 && whole != nullptr && is_optional(c.value->type) && whole->values.size() == 1 && std::holds_alternative<ty::BindP>(whole->values[0]->form)) made_.emplace_back(b[0].first, take({b[0].second, true, v.holder}, b[0].first->type));
        else made_ = copies(b);
        for (auto& [x, n] : made_) n = ir::get<ir::Lit>(n) != nullptr ? n : keep(n);
        close();
        for (const auto& [x, n] : made_) declare(x, n);
    }
}

// ---- statements

void Lower::if_statement(const ty::Stmt& s, const ty::IfS& i) {
    if (!s.label && i.conditions.size() == 1 && i.conditions[0].pattern == nullptr) {
        N c = flag(i.conditions[0].value);
        const auto side = [&](const ty::Body& b) {
            return [&] {
                open(true);
                body(b);
                close();
            };
        };
        if (i.otherwise.empty()) if_(c, side(i.then));
        else if_else(c, side(i.then), side(i.otherwise));
        return;
    }
    Target otherwise = here(), done = here();
    if (s.label) w->leaves.push_back({.name = s.label, .on_break = &done, .only_named = true});
    open(true);
    conditions(i.conditions, otherwise);
    body(i.then);
    close();
    if (!i.otherwise.empty() && otherwise.used) {
        jump(done);
        label(otherwise);
        open(true);
        body(i.otherwise);
        close();
    } else label(otherwise);
    if (s.label) w->leaves.pop_back();
    label(done);
}
void Lower::guard(const ty::GuardS& g) {
    Target otherwise = here();
    open(true);
    conditions(g.conditions, otherwise);
    Scope inner = std::move(w->scopes.back());
    w->scopes.pop_back();
    if (otherwise.used) {
        Target over = here();
        over.used = true;
        emit(make(ir::Goto{.label = over.label}));
        label(otherwise);
        open(true);
        body(g.otherwise);
        close();
        label(over);
    }
    w->scopes.back().items.insert(w->scopes.back().items.end(), inner.items.begin(), inner.items.end());
}

void Lower::loop(const ty::Stmt& s, const std::function<void(Target& end, Target& next)>& head, const ty::Body& b, const std::function<void(Target& end)>& tail) {
    Target end = here(), next_ = here();
    auto all = block([&] {
        open(true);
        if (head) head(end, next_);
        w->leaves.push_back({.name = s.label, .on_break = &end, .on_continue = &next_});
        body(b);
        w->leaves.pop_back();
        close();
        label(next_);
        if (tail) {
            open(true);
            tail(end);
            close();
        }
    });
    emit(make(ir::While{.cond = num(1), .body = std::move(all)}));
    label(end);
}
void Lower::range(const ty::Stmt& s, const ty::RangeS& r) {
    open();
    const ty::Type t = r.low->type;
    const std::vector<Value> ends = values({r.low, r.high});
    N low = ends[0].node, high = ir::get<ir::Lit>(ends[1].node) != nullptr ? ends[1].node : keep(ends[1].node, "end");
    N i = keep(low, r.variable != nullptr ? r.variable->name : "i");
    if (!(ir::get<ir::Lit>(low) != nullptr && ir::get<ir::Lit>(high) != nullptr)) if_(binary(">", i, high, int_()), [&] { run(call("sw_range_fault", {}, ir::void_type())); });
    // the program may change its own `i`, or keep it: it is then given a copy
    const bool own_copy = r.variable != nullptr && (boxed(r.variable) || r.variable->assigned);
    loop(s, [&](Target& end, Target& next_) {
        if (!r.closed) jump_if(binary(">=", i, high, int_()), end);
        if (r.variable != nullptr) {
            if (own_copy) declare(r.variable, i);
            else w->places[r.variable] = {i, Hold::Direct};
        }
        if (r.where != nullptr) jump_if(not_(flag(r.where)), next_);
    }, r.body, [&](Target& end) {
        if (r.closed) jump_if(binary(">=", i, high, int_()), end);
        set(i, cast(binary("+", i, num(1, ctype(t)), ctype(t)), ctype(t)));
    });
    close();
}
void Lower::for_(const ty::Stmt& s, const ty::ForS& f) {
    open();
    const auto* c = std::get_if<ty::CallE>(&f.made->form);
    if (c != nullptr && c->self != nullptr && is(c->self->type, "Array") && c->function != nullptr && sema.of_prelude(c->function)) {   // an array: by place
        const ty::Type array = c->self->type, of = array->args[0];
        const Value v = value(c->self);
        N held_ = v.owned || settled(c->self) ? v.node : own(take(v, array), array).node;
        N items = keep(field(held_, field_name(array, 0), ptr(named("sw_buffer"))), "items");
        N count = keep(call("sw_count", {items}, int_()), "count"), i = keep(num(0), "i");
        const ir::TypeP t = ctype(of);
        loop(s, [&](Target& end, Target& next_) {
            jump_if(binary(">=", i, count, int_()), end);
            N element = make(ir::Index{.arr = cast(call("sw_items", {items}, void_ptr()), ptr(t)), .index = i}, t);
            Bindings b;
            const auto* x = std::get_if<ty::BindP>(&f.pattern->form);
            if (x != nullptr && x->variable->constant && !x->variable->in_closure) w->places[x->variable] = {shape(of) == Shape::Trivial ? keep(element, x->variable->name) : deref(keep(address(element), x->variable->name)), Hold::Direct};
            else {
                match(f.pattern, element, next_, b);
                bind(b);
            }
            if (f.where != nullptr) jump_if(not_(flag(f.where)), next_);
        }, f.body, [&](Target&) { set(i, binary("+", i, num(1), int_())); });
        close();
        return;
    }
    declare(f.iterator, owned(f.made));
    loop(s, [&](Target& end, Target& next_) {
        open();
        const Value v = value(f.next);
        const ty::Type t = f.next->type;
        N got = once(v.node);
        jump_if(not_(has(got, t)), end);
        N x = take({inside(got, t), v.owned, v.holder}, t->args[0]);
        if (shape(t->args[0]) != Shape::Trivial) x = keep(x);
        close();
        if (std::holds_alternative<ty::BindP>(f.pattern->form) || std::holds_alternative<ty::AnyP>(f.pattern->form) || std::holds_alternative<ty::TupleP>(f.pattern->form)) {
            // (a tuple's parts may themselves be cases, which not every element is)
            const auto* tuple = std::get_if<ty::TupleP>(&f.pattern->form);
            const bool all = tuple == nullptr || std::ranges::all_of(tuple->elements, [](const ty::Pattern* p) { return std::holds_alternative<ty::BindP>(p->form) || std::holds_alternative<ty::AnyP>(p->form) || std::holds_alternative<ty::TupleP>(p->form); });
            if (all) {
                bind_pattern(f.pattern, x);
                if (f.where != nullptr) jump_if(not_(flag(f.where)), next_);
                return;
            }
        }
        Bindings b;
        match(f.pattern, own(x, t->args[0]).node, next_, b);
        bind(b);
        if (f.where != nullptr) jump_if(not_(flag(f.where)), next_);
    }, f.body);
    close();
}

void Lower::switch_(const ty::Stmt& s, const ty::SwitchS& k) {
    open();
    const Value v = steady(k.subject);
    N of = ir::get<ir::Lit>(v.node) != nullptr || (atom(v.node) && settled(k.subject)) ? v.node : shape(k.subject->type) == Shape::Trivial ? keep(v.node) : is_place(v.node) ? (atom(v.node) ? v.node : deref(keep(address(v.node)))) : keep(v.node);
    Target done = here();
    std::vector<Target> bodies;
    for (std::size_t i = 0; i <= k.arms.size(); ++i) bodies.push_back(here());
    for (std::size_t i = 0; i < k.arms.size(); ++i) {
        const ty::SwitchS::Arm& arm = k.arms[i];
        Target next_ = here();
        open(true);
        const bool several = arm.items.size() > 1;
        if (several) {
            Target matched = here();
            std::vector<const ty::Variable*> shared;
            const std::function<void(const ty::Pattern*)> find = [&](const ty::Pattern* p) {
                if (const auto* b = std::get_if<ty::BindP>(&p->form)) {
                    if (std::ranges::find(shared, b->variable) == shared.end()) shared.push_back(b->variable);
                } else if (const auto* t = std::get_if<ty::TupleP>(&p->form)) std::ranges::for_each(t->elements, find);
                else if (const auto* c = std::get_if<ty::CaseP>(&p->form)) std::ranges::for_each(c->values, find);
                else if (const auto* x = std::get_if<ty::CastP>(&p->form); x != nullptr && x->of != nullptr) find(x->of);
            };
            for (const auto& item : arm.items) find(item.pattern);
            for (const ty::Variable* x : shared) declare(x, nullptr);
            for (const auto& item : arm.items) {
                Target other = here();
                open(true);
                Bindings b;
                match(item.pattern, of, other, b);
                for (const auto& [x, n] : copies(b)) store(variable(x), n, x->type);
                if (item.where != nullptr) jump_if(not_(flag(item.where)), other);
                jump(matched);
                close();
                label(other);
            }
            jump(next_);
            label(matched);
        } else if (!arm.items.empty()) {
            open();
            Bindings b;
            match(arm.items[0].pattern, of, next_, b);
            auto made_ = copies(b);
            for (auto& [x, n] : made_) n = keep(n);
            close();
            for (const auto& [x, n] : made_) declare(x, n);
            if (arm.items[0].where != nullptr) jump_if(not_(flag(arm.items[0].where)), next_);
        }
        label(bodies[i]);
        w->leaves.push_back({.name = s.label, .on_break = &done, .on_fallthrough = &bodies[i + 1]});
        body(arm.body);
        w->leaves.pop_back();
        close();
        if (i + 1 < k.arms.size() || next_.used) jump(done);
        label(next_);
    }
    label(done);
    close();
}

void Lower::do_(const ty::Stmt& s, const ty::DoS& d) {
    Target done = here(), caught = here();
    if (s.label) w->leaves.push_back({.name = s.label, .on_break = &done, .only_named = true});
    if (!d.clauses.empty()) w->catches.push_back(&caught);
    open(true);
    body(d.body);
    close();
    if (!d.clauses.empty()) w->catches.pop_back();
    if (caught.used) {
        jump(done);
        label(caught);
        open(true);
        N error = keep(name("sw_error", named("sw_any")), "error");
        set(name("sw_error", named("sw_any")), zero(d.error));
        (void)own(error, d.error);
        bool all = false;
        for (const ty::DoS::Clause& c : d.clauses) {
            Target next_ = here();
            open(true);
            Bindings b;
            if (c.pattern != nullptr) match(c.pattern, error, next_, b);
            bind(b);
            if (c.where != nullptr) jump_if(not_(flag(c.where)), next_);
            body(c.body);
            close();
            jump(done);
            label(next_);
            if (!next_.used) {
                all = true;
                break;
            }
        }
        if (!all) {   // nobody here: on to the next
            set(name("sw_error", named("sw_any")), take({error, true, error}, d.error));
            raise();
        }
        close();
    }
    if (s.label) w->leaves.pop_back();
    label(done);
}

void Lower::statement(const ty::Stmt& s) {
    if (w->dead) return;
    std::visit([&](const auto& x) {
        using X = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<X, ty::ExprS>) {
            open();
            discard(x.value);
            close();
        } else if constexpr (std::is_same_v<X, ty::VariableS>) {
            if (x.value == nullptr) return bind_pattern(x.pattern, nullptr);
            open();
            N v = owned(x.value);
            if (!w->scopes.back().items.empty() && ir::get<ir::Lit>(v) == nullptr && !(ir::get<ir::Name>(v) != nullptr && shape(x.value->type) != Shape::Trivial)) v = keep(v);
            close();
            bind_pattern(x.pattern, v);
        } else if constexpr (std::is_same_v<X, ty::IfS>) if_statement(s, x);
        else if constexpr (std::is_same_v<X, ty::GuardS>) guard(x);
        else if constexpr (std::is_same_v<X, ty::WhileS>) loop(s, [&](Target& end, Target&) { conditions(x.conditions, end); }, x.body);
        else if constexpr (std::is_same_v<X, ty::RepeatS>) loop(s, nullptr, x.body, [&](Target& end) { jump_if(not_(flag(x.condition)), end); });
        else if constexpr (std::is_same_v<X, ty::RangeS>) range(s, x);
        else if constexpr (std::is_same_v<X, ty::ForS>) for_(s, x);
        else if constexpr (std::is_same_v<X, ty::SwitchS>) switch_(s, x);
        else if constexpr (std::is_same_v<X, ty::DoS>) do_(s, x);
        else if constexpr (std::is_same_v<X, ty::DeferS>) w->scopes.back().items.push_back({.kind = Cleanup::Kind::Defer, .body = &x.body});
        else if constexpr (std::is_same_v<X, ty::ReturnS>) return_(x.value);
        else if constexpr (std::is_same_v<X, ty::ThrowS>) {
            open();
            N v = owned(x.value);
            set(name("sw_error", named("sw_any")), v);
            raise();
            close();
        } else {
            static_assert(std::is_same_v<X, ty::LeaveS>);
            for (auto l = w->leaves.rbegin(); l != w->leaves.rend(); ++l) {
                if (x.label ? l->name != x.label : l->only_named) continue;
                Target* t = x.kind == ty::LeaveS::Kind::Break ? l->on_break : x.kind == ty::LeaveS::Kind::Continue ? l->on_continue : l->on_fallthrough;
                if (t != nullptr) return jump(*t);
            }
            throw Error("there is nothing here to leave");
        }
    }, s.form);
}

}  // namespace cb::translate::frontends::swift
