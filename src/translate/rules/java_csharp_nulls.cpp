// translate/rules/java_csharp_nulls.cpp -- the Java to C# rule set, boxes that may hold a null (`int?`), where a read of one is unboxed.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- boxes that may hold a null ---------------------------------------------------------------------------------------------------
//
// A Java box is a reference: it may be null where the number it holds is read, and reading it then throws. The translation writes a box as
// the number unless a null can reach it. What can is found by a flow over the program (prepare_boxed_nulls): a local, field, parameter or
// result that a null literal, a missing map key, a read of a collection or array that holds nulls, or another such place can be given;
// such a place is `int?`, a collection or array that holds a null is of `int?`. Each read of one (null_reads_) is `JLib.Unbox(x)` where
// Java reads the number, and is kept as it is where Java keeps the reference (a comparison with null, the text of it, a place that is
// itself `int?` or an Object).

bool is_null_box(const TypeP& t) { return is_box(t) && std::get<ir::ClassType>(t->body).nullable; }

TypeP null_box(const TypeP& t) {
    ir::ClassType c = std::get<ir::ClassType>(t->body);
    c.nullable = true;
    return ir::make_type(std::move(c));
}

TypeP plain_box(const TypeP& t) {
    if (!is_box(t)) return t;
    ir::ClassType c = std::get<ir::ClassType>(t->body);
    c.nullable = false;
    return ir::make_type(std::move(c));
}

// `map.get(k)` of a map whose values are boxes: a key it does not hold gives a null.
bool map_get(const Node* x) {
    const auto* c = ir::get<ir::Call>(x);
    if (c == nullptr || c->sym == nullptr || c->sym->name != "get" || c->args.size() != 1 || !is_box(x->type)) return false;
    const auto fam = family_table().find(c->sym->owner.value_or(""));
    return fam != family_table().end() && fam->second == "Map";
}

void Pass::prepare_boxed_nulls(const std::vector<Node*>& classes) {
    for (Node* cn : classes) {   // a call whose result is dropped reads no number
        for (Node* n : ir::walk(cn)) {
            if (const auto* s = ir::get<ir::ExprStmt>(n)) read_as_is_.insert(strip(s->expr));
        }
    }
    std::unordered_set<std::string> may;    // what may hold a null: L:scope:name, F:class.field, R:name/n, P:name/n:i
    std::unordered_set<std::string> held;   // the kinds of box some collection or array holds a null of: all of that kind are `T?` there
    std::function<bool(const TypeP&)> holds = [&](const TypeP& t) -> bool {
        if (!t) return false;
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) return (is_box(a->elem) && held.contains(*qual(a->elem))) || holds(a->elem);
        if (const auto* c = std::get_if<ir::ClassType>(&t->body))
            return std::any_of(c->args.begin(), c->args.end(), [&](const TypeP& x) { return (is_box(x) && held.contains(*qual(x))) || holds(x); });
        return false;
    };
    const auto of_sym = [](const ir::SymP& s, const std::string& scope) -> std::string {
        if (s == nullptr) return {};
        if (s->kind == ir::SymKind::Field) return "F:" + s->owner.value_or("") + "." + s->name;
        if (s->kind == ir::SymKind::Local || s->kind == ir::SymKind::Param) return "L:" + scope + ":" + s->name;
        return {};
    };
    const auto of_result = [](const ir::Sym& s) { return "R:" + s.name + "/" + std::to_string(s.params.size()); };
    const auto of_param = [](const std::string& method, std::size_t arity, std::size_t i) {
        return "P:" + method + "/" + std::to_string(arity) + ":" + std::to_string(i);
    };
    const auto own_method = [&](const ir::Sym& s) { return s.owner && class_named(*s.owner) != nullptr; };
    std::function<bool(Node*, const std::string&)> nullish = [&](Node* e, const std::string& scope) -> bool {
        if (e == nullptr) return false;
        Node* x = strip(e);
        if (null_lit(x) || map_get(x)) return true;
        if (const auto* i = ir::get<ir::Index>(x)) return is_box(x->type) && holds(i->arr->type);
        if (const auto* cast = ir::get<ir::Cast>(x); cast != nullptr && is_box(x->type)) {   // (Integer)o: a null stays a null
            Node* inner = strip(cast->x);
            return is_box(inner->type) ? nullish(inner, scope) : inner->type && !inner->type->is_prim();
        }
        if (const auto* c = ir::get<ir::Call>(x); c != nullptr && c->target != nullptr && is_box(x->type) && holds(c->target->type)) return true;
        if (const auto* n = ir::get<ir::Name>(x)) return is_box(x->type) && may.contains(of_sym(n->sym, scope));
        if (const auto* s = ir::get<ir::Select>(x)) return is_box(x->type) && may.contains(of_sym(s->sym, scope));
        if (const auto* c = ir::get<ir::Call>(x)) return c->sym != nullptr && is_box(x->type) && own_method(*c->sym) && may.contains(of_result(*c->sym));
        if (const auto* c = ir::get<ir::Cond>(x)) return is_box(x->type) && (nullish(c->then, scope) || nullish(c->orelse, scope));
        if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && !a->op) return nullish(a->value, scope);
        return false;
    };
    bool grew = false;
    const auto mark = [&](std::string key) {
        if (!key.empty() && may.insert(std::move(key)).second) grew = true;
    };
    const auto mark_args = [&](const std::string& method, const std::vector<Node*>& args, const ir::Sym& s, const std::string& scope) {
        for (std::size_t i = 0; i < args.size() && i < s.params.size(); ++i) {
            if (is_box(s.params[i]) && nullish(args[i], scope)) mark(of_param(method, s.params.size(), i));
        }
    };
    const auto hold = [&](const TypeP& box) {
        if (is_box(box) && held.insert(*qual(box)).second) grew = true;
    };
    // what one node says: `ret` is the method's result while its own body is walked (a lambda's return is the lambda's)
    std::function<void(Node*, const std::string&, const std::string&)> look = [&](Node* n, const std::string& scope, const std::string& ret) {
        if (n == nullptr) return;
        if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->sym != nullptr && c->target != nullptr && c->target->type && !own_method(*c->sym)) {   // a null stored
            static const std::unordered_set<std::string_view> stores = {"add", "addFirst", "addLast", "offer", "push", "put", "putIfAbsent", "replace", "set"};
            if (const auto* into = std::get_if<ir::ClassType>(&c->target->type->body); into != nullptr && stores.contains(c->sym->name)) {
                if (std::any_of(c->args.begin(), c->args.end(), [&](Node* a) { return nullish(a, scope); })) {
                    for (const TypeP& x : into->args) hold(x);
                }
            }
        }
        if (const auto* a = ir::get<ir::NewArray>(n)) {   // a Java array of boxes starts full of nulls
            const auto* made = n->type ? std::get_if<ir::ArrayType>(&n->type->body) : nullptr;
            if (made != nullptr) {
                TypeP inner = made->elem;
                while (inner && std::holds_alternative<ir::ArrayType>(inner->body)) inner = std::get<ir::ArrayType>(inner->body).elem;
                if (!a->dims.empty()) hold(inner);
                if (std::any_of(a->init.begin(), a->init.end(), [&](Node* item) { return nullish(item, scope); })) hold(inner);
            }
        }
        if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op && ir::is<ir::Index>(strip(a->target)) && nullish(a->value, scope)) hold(a->target->type);
        if (const auto* each = ir::get<ir::ForEach>(n); each != nullptr && holds(each->iterable->type)) {
            if (const auto* v = ir::get<ir::Local>(each->var); v != nullptr && is_box(v->type)) mark(of_sym(v->sym, scope));
        }
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && is_box(l->type) && nullish(l->init, scope)) mark(of_sym(l->sym, scope));
        if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op && is_box(a->target->type) && nullish(a->value, scope)) {
            Node* t = strip(a->target);
            if (const auto* name = ir::get<ir::Name>(t)) mark(of_sym(name->sym, scope));
            if (const auto* sel = ir::get<ir::Select>(t)) mark(of_sym(sel->sym, scope));
        }
        if (const auto* r = ir::get<ir::Return>(n); r != nullptr && !ret.empty() && nullish(r->expr, scope)) mark(ret);
        if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->sym != nullptr && own_method(*c->sym)) mark_args(c->sym->name, c->args, *c->sym, scope);
        if (const auto* w = ir::get<ir::New>(n); w != nullptr && w->sym != nullptr && own_method(*w->sym))
            mark_args("<init>" + w->sym->owner.value_or(""), w->args, *w->sym, scope);
        const std::string inner = ir::is<ir::Lambda>(n) ? std::string() : ret;
        for (Node* child : ir::children(*n)) look(child, scope, inner);
    };
    const auto method_id = [](const ir::ClassDecl& c, const ir::MethodDecl& m) { return m.kind == "ctor" ? "<init>" + c.qname.value_or("") : m.name.value_or(""); };
    const auto scope_of = [](const ir::ClassDecl& c, const Node* m) { return c.qname.value_or("") + "#" + std::to_string(reinterpret_cast<std::uintptr_t>(m)); };
    do {
        grew = false;
        for (Node* cn : classes) {
            const ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
            for (Node* x : c.members) {
                if (const auto* f = ir::get<ir::FieldDecl>(x); f != nullptr && is_box(f->type) && (f->init == nullptr || nullish(f->init, ""))) mark(of_sym(f->sym, ""));
                const auto* m = ir::get<ir::MethodDecl>(x);
                if (m == nullptr) {
                    if (ir::is<ir::FieldDecl>(x)) look(x, "", "");
                    continue;
                }
                const std::string scope = scope_of(c, x);
                for (std::size_t i = 0; i < m->params.size(); ++i) {
                    const auto* p = ir::get<ir::Param>(m->params[i]);
                    if (p != nullptr && is_box(p->type) && may.contains(of_param(method_id(c, *m), m->params.size(), i))) mark(of_sym(p->sym, scope));
                }
                look(x, scope, m->kind == "method" && is_box(m->ret) && m->sym != nullptr ? of_result(*m->sym) : std::string());
            }
        }
    } while (grew);
    if (may.empty() && held.empty()) return;
    // the element types of what holds nulls: List<Integer> is List<int?>, Integer[] is int?[]
    std::function<TypeP(const TypeP&)> holding = [&](const TypeP& t) -> TypeP {
        if (!t || held.empty()) return t;
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
            ir::ArrayType next = *a;
            next.elem = is_box(a->elem) && held.contains(*qual(a->elem)) ? null_box(a->elem) : holding(a->elem);
            return ir::make_type(std::move(next));
        }
        if (const auto* c = std::get_if<ir::ClassType>(&t->body); c != nullptr && !c->args.empty()) {
            ir::ClassType next = *c;
            for (TypeP& x : next.args) x = is_box(x) && held.contains(*qual(x)) ? null_box(x) : holding(x);
            return ir::make_type(std::move(next));
        }
        return t;
    };
    if (!held.empty()) {
        for (Node* cn : classes) {
            for (Node* m : ir::get<ir::ClassDecl>(cn)->members) {
                for (Node* n : own_nodes(m)) {
                    ir::visit(*n, [&](auto& k) {
                        using K = std::decay_t<decltype(k)>;
                        if constexpr (std::is_same_v<K, ir::Local> || std::is_same_v<K, ir::Param> || std::is_same_v<K, ir::FieldDecl>) k.type = holding(k.type);
                        if constexpr (std::is_same_v<K, ir::MethodDecl>) k.ret = holding(k.ret);
                        if constexpr (std::is_same_v<K, ir::NewArray>) k.elem = holding(k.elem);
                    });
                    n->type = holding(n->type);
                }
            }
        }
    }
    // the declarations become `T?`, and each read of one is known
    std::function<void(Node*, const std::string&)> rewrite = [&](Node* n, const std::string& scope) {
        if (n == nullptr) return;
        for (Node* child : ir::children(*n)) rewrite(child, scope);
        if (is_box(n->type) && !is_null_box(n->type)) {   // a read out of what holds nulls
            const auto* index = ir::get<ir::Index>(n);
            const auto* from = ir::get<ir::Call>(n);
            const auto* cast = ir::get<ir::Cast>(n);
            const bool cast_may = cast != nullptr && nullish(n, scope);
            if (cast_may || (index != nullptr && holds(index->arr->type)) || (from != nullptr && from->target != nullptr && holds(from->target->type))) {
                n->type = null_box(n->type);
                null_reads_.insert(n);
            }
        }
        if (auto* l = ir::get<ir::Local>(n); l != nullptr && is_box(l->type) && may.contains(of_sym(l->sym, scope))) {
            l->type = null_box(l->type);
        } else if (const auto* name = ir::get<ir::Name>(n); name != nullptr && is_box(n->type) && may.contains(of_sym(name->sym, scope))) {
            n->type = null_box(n->type);
            null_reads_.insert(n);
        } else if (const auto* sel = ir::get<ir::Select>(n); sel != nullptr && is_box(n->type) && may.contains(of_sym(sel->sym, scope))) {
            n->type = null_box(n->type);
            null_reads_.insert(n);
        } else if (auto* call = ir::get<ir::Call>(n); call != nullptr && call->sym != nullptr && own_method(*call->sym)) {
            auto sym = std::make_shared<ir::Sym>(*call->sym);
            for (std::size_t i = 0; i < sym->params.size(); ++i) {
                if (is_box(sym->params[i]) && may.contains(of_param(sym->name, sym->params.size(), i))) sym->params[i] = null_box(sym->params[i]);
            }
            call->sym = std::move(sym);
            if (is_box(n->type) && may.contains(of_result(*call->sym))) {
                n->type = null_box(n->type);
                null_reads_.insert(n);
            }
        } else if (auto* made = ir::get<ir::New>(n); made != nullptr && made->sym != nullptr && own_method(*made->sym)) {
            const std::string id = "<init>" + made->sym->owner.value_or("");
            auto sym = std::make_shared<ir::Sym>(*made->sym);
            for (std::size_t i = 0; i < sym->params.size(); ++i) {
                if (is_box(sym->params[i]) && may.contains(of_param(id, sym->params.size(), i))) sym->params[i] = null_box(sym->params[i]);
            }
            made->sym = std::move(sym);
        } else if (ir::is<ir::Cond>(n) && is_box(n->type) && nullish(n, scope)) {
            n->type = null_box(n->type);
        }
        // what is assigned to, and a call whose result is dropped, is not a read of the number
        if (const auto* a = ir::get<ir::Assign>(n)) read_as_is_.insert(strip(a->target));
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--")) read_as_is_.insert(strip(u->x));
    };
    for (Node* cn : classes) {
        ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
        for (Node* x : c.members) {
            if (auto* f = ir::get<ir::FieldDecl>(x)) {
                rewrite(x, "");
                if (is_box(f->type) && may.contains(of_sym(f->sym, ""))) f->type = null_box(f->type);
                continue;
            }
            auto* m = ir::get<ir::MethodDecl>(x);
            if (m == nullptr) continue;
            const std::string scope = scope_of(c, x);
            rewrite(x, scope);
            for (std::size_t i = 0; i < m->params.size(); ++i) {
                auto* p = ir::get<ir::Param>(m->params[i]);
                if (p != nullptr && is_box(p->type) && may.contains(of_sym(p->sym, scope))) p->type = null_box(p->type);
            }
            if (m->kind == "method" && is_box(m->ret) && m->sym != nullptr && may.contains(of_result(*m->sym))) m->ret = null_box(m->ret);
        }
    }
}

bool Pass::may_be_null(Node* e) const {
    Node* x = strip(e);
    if (null_reads_.contains(x) || map_get(x)) return true;
    return ir::is<ir::Cond>(x) && is_null_box(x->type);
}

// `e` with the null it may hold kept (not unboxed).
Node* Pass::kept(Node* e) {
    Node* x = strip(e);
    if (null_lit(x)) return expr(e);
    if (null_reads_.contains(x)) {
        const bool already = !read_as_is_.insert(x).second;
        Node* out = expr(e);
        if (!already) read_as_is_.erase(x);
        return out;
    }
    if (map_get(x)) {
        auto& c = *ir::get<ir::Call>(x);
        runtime_.insert("JavaCollections");
        return mk_.static_call("JLib", "GetBox", {expr(c.target), expr(c.args[0])}, null_box(x->type));
    }
    if (auto* c = ir::get<ir::Cond>(x); c != nullptr && is_box(x->type)) {
        c->cond = expr(c->cond);
        c->then = mk_.cast(null_box(x->type), kept(c->then));
        c->orelse = kept(c->orelse);
        x->type = null_box(x->type);
        return x;
    }
    return expr(e);
}

// `e` where a value of type `t` is wanted (an initialiser, an argument, a return, an assignment): a place that holds the null keeps it.
Node* Pass::to(Node* e, const TypeP& t) {
    if (e == nullptr || !t) return expr(e);
    if (is_null_box(t)) return kept(e);
    if (is_box(t) && null_lit(strip(e)))   // (a type argument of a collection stays a value)
        throw Declined{"boxed-null", "a null " + t->simple() + " held in a collection or an array: the translation keeps those values"};
    const std::string* q = qual(t);
    if (q != nullptr && *q == "java.lang.Object" && may_be_null(e)) return mk_.cast(ir::class_type("java.lang.Object"), kept(e));
    return expr(e);
}

// `x += v`, `x++` of a box that may be null: Java unboxes, so a null throws; C#'s lifted operators would leave it null. Null when `e` is
// not one.
Node* Pass::update(Node* e) {
    Node* target = nullptr;
    std::string op;
    Node* value = nullptr;
    bool postfix = false;
    if (const auto* a = ir::get<ir::Assign>(e); a != nullptr && a->op) {
        target = strip(a->target);
        op = *a->op;
        if (op.ends_with('=')) op.pop_back();
        value = a->value;
    } else if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) {
        target = strip(u->x);
        op = u->op == "++" ? "+" : "-";
        postfix = u->postfix;
    }
    if (target == nullptr || !null_reads_.contains(target)) return nullptr;
    for (Node* part : ir::walk(target)) {   // (the place is written twice below: what finds it must not run twice)
        const auto* step = ir::get<ir::Unary>(part);
        if (ir::is<ir::Call>(part) || ir::is<ir::Assign>(part) || ir::is<ir::New>(part) || (step != nullptr && (step->op == "++" || step->op == "--")))
            throw Declined{"boxed-null", "changing a box that may be null, at a place found by a call"};
    }
    runtime_.insert("JavaCollections");
    const TypeP plain = plain_box(target->type);
    Node* place = expr(target);   // (a target is written as it is)
    const auto unboxed = [&] { return mk_.static_call("JLib", "Unbox", {ir::clone(arena_, place)}, plain); };
    Node* right = value != nullptr ? expr(value) : mk_.number(1);
    Node* sum = ir::make(arena_, ir::Binary{.op = op, .left = unboxed(), .right = right}, plain);
    Node* next = mk_.assign(place, mk_.cast(plain, sum));
    if (postfix) return mk_.static_call("JLib", "Before", {unboxed(), next}, plain);
    return next;
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
