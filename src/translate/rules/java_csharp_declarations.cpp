// translate/rules/java_csharp_declarations.cpp -- the Java to C# rule set, declarations: modifiers, names, the members Java's construction order moves, and a class's rewrite.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- declarations ---------------------------------------------------------------------------------------------------------------------

std::vector<std::string> Pass::class_mods(const ir::ClassDecl& c) const {
    std::vector<std::string> out;
    for (const std::string& m : c.mods) {
        if (m == "public" || m == "protected" || m == "private" || m == "abstract") out.push_back(m);
        else if (m == "final" && c.kind == "class") out.push_back("sealed");
    }
    if (c.kind == "record") out.push_back("sealed");
    if (!c.outer && !has(out, "public")) out.insert(out.begin(), "internal");
    if (c.outer && !has(out, "public") && !has(out, "protected")) {
        std::erase(out, "private");
        out.insert(out.begin(), "internal");
    }
    return out;
}

std::vector<std::string> Pass::access(const std::vector<std::string>& mods, const ir::ClassDecl& c) const {
    std::vector<std::string> acc;
    for (const std::string& m : mods) {
        if (m == "public" || m == "protected" || m == "private") acc.push_back(m);
    }
    if (acc == std::vector<std::string>{"private"} && c.outer) acc = {"internal"};
    if (acc.empty() && c.kind != "interface") acc = {"internal"};
    if (acc == std::vector<std::string>{"protected"}) acc = {"protected", "internal"};
    return acc;
}

bool Pass::is_const(const ir::FieldDecl& f) const {
    if (f.init == nullptr) return false;
    const auto* lit = ir::get<ir::Lit>(strip(f.init));
    return lit != nullptr && !std::holds_alternative<std::monostate>(lit->value) && f.type && (f.type->is_prim() || is_java_string(f.type));
}

std::vector<std::string> Pass::field_mods(const ir::FieldDecl& f, const ir::ClassDecl& c) const {
    const std::vector<std::string>& mods = f.mods;
    if (c.kind == "interface") return is_const(f) ? std::vector<std::string>{"public", "const"} : std::vector<std::string>{"public", "static", "readonly"};
    std::vector<std::string> out = access(mods, c);
    if (has(mods, "static") && has(mods, "final") && is_const(f)) {
        out.push_back("const");
        return out;
    }
    if (has(mods, "static")) out.push_back("static");
    if (has(mods, "final") && f.init != nullptr && !moved_.contains(&f)) out.push_back("readonly");
    if (has(mods, "volatile")) out.push_back("volatile");
    return out;
}

// Whether the type names a class of the program that C# keeps internal.
bool hides(const Pass*, const std::function<ir::ClassDecl*(const std::string&)>& named, const TypeP& t) {
    if (!t) return false;
    if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) return hides(nullptr, named, a->elem);
    const auto* c = std::get_if<ir::ClassType>(&t->body);
    if (c == nullptr) return false;
    if (const ir::ClassDecl* own = named(c->name); own != nullptr && !own->outer && !has(own->mods, "public")) return true;
    return std::any_of(c->args.begin(), c->args.end(), [&](const TypeP& x) { return hides(nullptr, named, x); });
}

std::vector<std::string> Pass::method_mods(const ir::MethodDecl& m, const ir::ClassDecl& c) const {
    std::vector<std::string> out = method_mods_plain(m, c);
    const bool open = has(out, "public") || has(out, "protected");
    if (!open || c.kind == "interface" || has(out, "override")) return out;
    const auto named = [&](const std::string& q) { return class_named(q); };
    bool hidden = hides(this, named, m.ret);
    for (Node* p : m.params) hidden = hidden || hides(this, named, ir::get<ir::Param>(p)->type);
    if (!hidden) return out;
    for (const TypeP& i : c.implements) {
        const std::string* q = qual(i);
        const ir::ClassDecl* face = q != nullptr ? class_named(*q) : nullptr;
        if (face == nullptr) continue;
        for (Node* member : face->members) {
            const auto* d = ir::get<ir::MethodDecl>(member);
            if (d != nullptr && jname(*d) == jname(m) && d->params.size() == m.params.size()) return out;
        }
    }
    std::vector<std::string> lowered{"internal"};
    for (const std::string& x : out) {
        if (x != "public" && x != "protected" && x != "internal") lowered.push_back(x);
    }
    return lowered;
}

std::vector<std::string> Pass::method_mods_plain(const ir::MethodDecl& m, const ir::ClassDecl& c) const {
    const std::vector<std::string>& mods = m.mods;
    if (c.kind == "interface") return has(mods, "static") ? std::vector<std::string>{"static"} : std::vector<std::string>{};
    std::vector<std::string> out = access(mods, c);
    if (m.kind == "ctor") return out;
    if (m.name == "equals" && m.params.size() == 1 && !has(mods, "static")) {   // equals(Thing) is an overload: it overrides nothing of Object's
        const std::string* compared = qual(ir::get<ir::Param>(m.params[0])->type);
        if (compared == nullptr || *compared != "java.lang.Object") {
            if (has(mods, "abstract")) out.push_back("abstract");
            return out;
        }
    }
    if (has(mods, "static")) {
        out.push_back("static");
        return out;
    }
    const bool overrides = object_method(m.name.value_or(""), m.params.size()).has_value() || overrides_base(c, m);
    if (has(mods, "abstract")) {
        out.push_back("abstract");
        if (overrides) out.push_back("override");
        return out;
    }
    if (overrides) {
        for (const ir::ClassDecl* up = base_of(c); up != nullptr; up = base_of(*up)) {   // Java may widen what it overrides; C# wants the base's own access
            for (Node* member : up->members) {
                const auto* d = ir::get<ir::MethodDecl>(member);
                if (d != nullptr && d->kind == "method" && jname(*d) == jname(m) && d->params.size() == m.params.size() && !has(d->mods, "static")) out = access(d->mods, *up);
            }
        }
        out.push_back("override");
        if (has(mods, "final")) out.push_back("sealed");
        return out;
    }
    if (has(mods, "private") || has(mods, "final") || has(c.mods, "final") || has(c.mods, "sealed") || c.kind == "record") return out;
    out.push_back("virtual");
    return out;
}

std::string Pass::method_name(const ir::MethodDecl& m, const ir::ClassDecl& c) const {
    const std::string name = m.name.value_or("");
    const std::size_t n = m.params.size();
    const std::string* compared = name == "equals" && n == 1 ? qual(ir::get<ir::Param>(m.params[0])->type) : nullptr;
    if (name == "equals" && n == 1 && (compared == nullptr || *compared != "java.lang.Object")) return name;
    if (const auto object_name = object_method(name, n)) return std::string(*object_name);
    if (name == "main" && has(m.mods, "static") && n == 1) return "Main";
    if (name == "compareTo" && n == 1 && std::any_of(c.implements.begin(), c.implements.end(), [](const TypeP& i) {
            const std::string* q = qual(i);
            return q != nullptr && *q == "java.lang.Comparable";
        }))
        return "CompareTo";
    if (name == "close" && n == 0 && closeable(c)) return "Dispose";
    if (m.name == c.name) return name + "_";
    return name;
}

std::optional<std::string> Pass::member_name(const ir::Sym& s) const {
    if (s.kind == ir::SymKind::Method) {
        const std::size_t n = s.params.size();
        const ir::ClassDecl* c = s.owner ? class_named(*s.owner) : nullptr;
        if (c != nullptr && s.name == "equals" && n == 1) {
            const std::string* compared = qual(s.params[0]);
            if (compared == nullptr || *compared != "java.lang.Object") return std::nullopt;
        }
        if (const auto object_name = object_method(s.name, n)) return std::string(*object_name);
        if (c != nullptr) {
            if (s.name == "compareTo" && n == 1) return "CompareTo";
            if (s.name == "close" && n == 0 && closeable(*c)) return "Dispose";
            if (c->name && s.name == *c->name) return s.name + "_";
            if (s.name == "main" && s.is_static && n == 1) return "Main";
        }
    }
    if (s.kind == ir::SymKind::Field && s.owner) {   // Java keeps fields and methods apart; C# forbids a field named as a method of its class
        if (const ir::ClassDecl* c = class_named(*s.owner)) {
            const bool method_too = std::any_of(c->members.begin(), c->members.end(), [&](Node* m) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                return md != nullptr && jname(*md) == s.name;
            });
            if (method_too) return s.name + "_";
        }
    }
    return std::nullopt;
}

ir::SymP renamed(const ir::SymP& s, const std::string& name) {
    auto copy = std::make_shared<ir::Sym>(*s);
    copy->name = name;
    return copy;
}

// Java's initialisation order: instance initialisers after the base constructor (moved into the constructors, where the base is one of
// the program's classes), statics in one textual order (in a static constructor, when there is a static block).
std::vector<Node*> Pass::arrange_members(ir::ClassDecl& c) {
    const std::string qname = c.qname.value_or("");
    std::vector<Node*> out, statics, moves;
    bool has_block = false;
    const std::string* base = qual(c.extends);
    const bool base_is_ours = c.extends && base != nullptr && class_named(*base) != nullptr;
    const bool init_needs_this = std::any_of(c.members.begin(), c.members.end(), [&](Node* mn) {
        const auto* f = ir::get<ir::FieldDecl>(mn);
        if (f == nullptr || f->init == nullptr || has(f->mods, "static")) return false;
        for (Node* n : own_nodes(f->init)) {
            if (ir::is<ir::This>(n)) return true;
            if (const auto* read = ir::get<ir::Name>(n); read != nullptr && read->sym && read->sym->kind == ir::SymKind::Field && !read->sym->is_static) return true;
            if (const auto* call = ir::get<ir::Call>(n); call != nullptr && call->target == nullptr && call->sym && !call->sym->is_static) return true;
            const auto* made = ir::get<ir::New>(n);
            if (made == nullptr) continue;
            const ir::ClassDecl* target = nullptr;
            if (made->body != nullptr) {
                const auto found = hoist_of_.find(made->body);
                target = found != hoist_of_.end() ? found->second : nullptr;
            } else if (const std::string* q = qual(n->type)) {
                target = class_named(*q);
            }
            if (target != nullptr && needs_outer(*target)) return true;
        }
        return false;
    });
    for (Node* mn : c.members) {
        const auto* md = ir::get<ir::MethodDecl>(mn);
        if (md != nullptr && md->kind == "static_init") {
            has_block = true;
            statics.push_back(mn);
            continue;
        }
        if (md != nullptr && md->kind == "init") {
            moves.push_back(mn);
            continue;
        }
        if (const auto* f = ir::get<ir::FieldDecl>(mn)) {
            if (has(f->mods, "static") && f->init != nullptr && !is_const(*f)) statics.push_back(mn);
            if (!has(f->mods, "static") && f->init != nullptr && (base_is_ours || needs_outer(c) || has_captures(c) || init_needs_this)) moves.push_back(mn);
        }
        out.push_back(mn);
    }
    const auto assignment = [&](ir::FieldDecl& f, Node* object) {
        Node* target = ir::make(arena_, ir::Select{.obj = object, .sym = f.sym}, f.type);
        return mk_.expr_stmt(ir::make(arena_, ir::Assign{.target = target, .value = f.init}, f.type));
    };
    const auto move_out = [&](Node* node) {
        auto& f = *ir::get<ir::FieldDecl>(node);
        moved_[&f] = true;
        return &f;
    };
    if (has_block) {
        std::vector<Node*> body;
        for (Node* mn : statics) {
            if (ir::get<ir::FieldDecl>(mn) != nullptr) {
                ir::FieldDecl* f = move_out(mn);
                body.push_back(assignment(*f, mk_.type_name(qname)));
                f->init = nullptr;
            } else {
                const std::vector<Node*> s = body_statements(ir::get<ir::MethodDecl>(mn)->body);
                body.insert(body.end(), s.begin(), s.end());
            }
        }
        ir::MethodDecl cctor;
        cctor.name = "<clinit>";
        cctor.kind = "cctor";
        cctor.ret = ir::void_type();
        cctor.body = mk_.block(std::move(body));
        cctor.mods = {"static"};
        out.push_back(ir::make(arena_, std::move(cctor)));
    }
    if (!moves.empty()) {
        std::vector<Node*> prologue;
        for (Node* mn : moves) {
            if (ir::get<ir::FieldDecl>(mn) != nullptr) {
                ir::FieldDecl* f = move_out(mn);
                prologue.push_back(assignment(*f, ir::make(arena_, ir::This{}, ir::class_type(qname))));
                f->init = nullptr;
            } else {
                const std::vector<Node*> s = body_statements(ir::get<ir::MethodDecl>(mn)->body);
                prologue.insert(prologue.end(), s.begin(), s.end());
            }
        }
        prologue_[qname] = std::move(prologue);
    }
    return out;
}

void Pass::rewrite_class(ir::ClassDecl& c) {
    struct Restore {
        ir::ClassDecl*& slot;
        ir::ClassDecl* saved;
        ~Restore() { slot = saved; }
    } restore{cls_, cls_};
    cls_ = &c;
    if (needs_outer(c) || has_captures(c)) {   // Java sets these before the base constructor runs, C# only after it
        const ir::ClassDecl* base = base_of(c);
        if (base != nullptr && !base_construction_is_closed(base))
            throw Declined{"inner-class", "a class whose base constructor may call back into it before its outer instance and captured locals are set (" +
                                              c.name.value_or("") + ")"};
    }
    TypeP comparator, iterable;   // a Comparator converts to the delegate that stands for one; an Iterable gives .NET's enumerator
    for (const TypeP& i : c.implements) {
        const std::string* q = qual(i);
        if (q != nullptr && *q == "java.util.Comparator") comparator = i;
        if (q != nullptr && *q == "java.lang.Iterable") iterable = i;
    }
    std::erase_if(c.implements, [](const TypeP& i) {
        const std::string* q = qual(i);
        return q != nullptr && (*q == "java.io.Serializable" || *q == "java.lang.Cloneable" || *q == "java.util.RandomAccess" || *q == "java.util.Comparator");
    });
    c.mods = class_mods(c);
    struct Record {
        ir::ClassDecl& c;
        ~Record() {
            if (c.kind == "record") c.kind = "class";
        }
    } record{c};
    if (c.kind == "enum" && c.qname && object_enum(*c.qname) != nullptr) enum_members(c);
    if (c.kind == "enum") {   // javac's values, valueOf and constructor of a plain enum: C#'s enum has its own
        std::erase_if(c.members, [](Node* m) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            return md != nullptr && has(md->mods, "IMPLICIT");
        });
    }
    c.members = arrange_members(c);
    const std::string qname = c.qname.value_or("");
    for (Node*& mn : c.members) {
        if (auto* nested = ir::get<ir::ClassDecl>(mn)) {
            if (const auto why = refused_class(*nested)) {
                mn = mk_.unsupported("class", *why + " (" + nested->name.value_or("") + ")");
                continue;
            }
            try {
                rewrite_class(*nested);
            } catch (const Declined& d) {
                mn = mk_.unsupported(d.kind, d.why);
            }
            continue;
        }
        try {
            if (auto* f = ir::get<ir::FieldDecl>(mn)) {
                const std::vector<std::string> mods = field_mods(*f, c);
                if (auto n = member_name(*f->sym)) f->sym = renamed(f->sym, *n);
                if (f->init != nullptr) f->init = to(f->init, f->type);
                f->mods = mods;
                continue;
            }
            auto* m = ir::get<ir::MethodDecl>(mn);
            if (m == nullptr) continue;
            if (m->kind == "cctor" || m->kind == "static_init") {
                suite(m->body);
                continue;
            }
            const std::vector<std::string> mods = m->kind == "ctor" ? access(m->mods, c) : method_mods(*m, c);
            if (m->kind == "method") {
                java_names_.emplace(m, m->name.value_or(""));
                m->name = method_name(*m, c);
            }
            if (m->kind == "ctor") {
                const bool implicit = has(m->mods, "IMPLICIT");
                const auto pro = prologue_.find(qname);
                const bool needed = c.kind == "record" || (pro != prologue_.end() && !pro->second.empty()) || needs_outer(c) || has_captures(c);
                m->mods = mods;
                if (m->sym != nullptr && m->sym->varargs && !m->params.empty()) {   // Java's T... is C#'s params T[]
                    if (auto* last = ir::get<ir::Param>(m->params.back()); last != nullptr && !has(last->mods, "params")) last->mods.push_back("params");
                }
                if (implicit && !needed) m->mods.push_back("IMPLICIT");
                labels_.clear();
                ret_ = TypeP{};
                m->body = mk_.block(body_statements(m->body));
                suite(m->body);
                if (pro != prologue_.end() && prologue_done_.insert(qname).second) stmts(pro->second);   // (rewritten once, copied into each)
                // the statements Java runs after the base call: in each constructor that does not call another of its own
                std::vector<Node*> body = body_statements(m->body);
                const auto* first = body.empty() ? nullptr : ir::get<ir::CtorCall>(body[0]);
                if (!(first != nullptr && first->kind == "this")) {
                    std::vector<Node*> copies;
                    const auto set_field = [&](const ir::SymP& field, std::size_t at) {
                        const auto* given = ir::get<ir::Param>(m->params.at(at));
                        Node* self = ir::make(arena_, ir::This{}, ir::class_type(qname));
                        copies.push_back(mk_.expr_stmt(mk_.assign(ir::make(arena_, ir::Select{.obj = self, .sym = field}, field->type), mk_.name(given->sym, field->type))));
                    };
                    if (needs_outer(c) && !m->params.empty()) set_field(inner_.at(qname), 0);   // the outer instance first: what follows may use it
                    if (const Hoisted* h = hoisted(c)) {   // then the locals it read, which follow the outer instance among the parameters
                        const std::size_t at = needs_outer(c) ? 1 : 0;
                        for (std::size_t i = 0; i < h->fields.size(); ++i) set_field(h->fields[i], at + i);
                    }
                    if (pro != prologue_.end()) {
                        for (Node* s : pro->second) copies.push_back(ir::clone(arena_, s));
                    }
                    body.insert(body.begin() + (first != nullptr ? 1 : 0), copies.begin(), copies.end());
                }
                m->body = mk_.block(std::move(body));
                continue;
            }
            m->mods = mods;
            if (m->sym != nullptr && m->sym->varargs && !m->params.empty()) {   // Java's T... is C#'s params T[]
                if (auto* last = ir::get<ir::Param>(m->params.back()); last != nullptr && !has(last->mods, "params")) last->mods.push_back("params");
            }
            labels_.clear();
            ret_ = m->ret;
            suite(m->body);
        } catch (const Declined& d) {
            if (auto* m = ir::get<ir::MethodDecl>(mn)) {
                m->body = mk_.block({mk_.expr_stmt(mk_.unsupported(d.kind, d.why))});
            } else {
                mn = mk_.unsupported(d.kind, d.why);
            }
        }
    }
    const auto item_of = [](const TypeP& t) {
        const auto& args = std::get<ir::ClassType>(t->body).args;
        return args.empty() ? obj_type() : args[0];
    };
    const auto method = [&](const std::string& name, const TypeP& ret, std::vector<std::string> mods, std::vector<Node*> params, Node* result) {
        ir::MethodDecl m;
        m.sym = mk_.method(name, qname);
        m.name = name;
        m.kind = "method";
        m.ret = ret;
        m.mods = std::move(mods);
        m.params = std::move(params);
        m.body = mk_.block({ir::make(arena_, ir::Return{.expr = result})});
        c.members.push_back(ir::make(arena_, std::move(m)));
    };
    if (comparator && c.kind != "interface") {   // handed over wherever Java wants a Comparator: `public static implicit operator Comparison<T>(C by) => by.compare;`
        const TypeP self = own_type(qname);
        const TypeP to = ir::class_type("System.Comparison", {item_of(comparator)});
        const ir::SymP by = ir::make_sym(ir::SymKind::Param, "by", std::nullopt, false, self);
        Node* group = ir::make(arena_, ir::MethodRef{.target = mk_.name(by, self), .sym = mk_.method("compare", qname)}, to);
        method("op_Implicit", to, {"public", "static", "operator"}, {ir::make(arena_, ir::Param{.sym = by, .type = self})}, group);
    }
    if (iterable && c.kind != "interface") {   // `foreach` walks its iterator()
        const TypeP item = item_of(iterable);
        Node* walk = mk_.call(nullptr, "iterator", {}, ir::class_type("java.util.Iterator", {item}));
        method("GetEnumerator", ir::class_type("System.Collections.Generic.IEnumerator", {item}), {"public"}, {},
               jlib("Walk", {walk}, ir::class_type("System.Collections.Generic.IEnumerator", {item})));
        method("System.Collections.IEnumerable.GetEnumerator", ir::class_type("System.Collections.IEnumerator"), {}, {},
               mk_.call(nullptr, "GetEnumerator", {}, ir::class_type("System.Collections.Generic.IEnumerator", {item})));
    }
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
