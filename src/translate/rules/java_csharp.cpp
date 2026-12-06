// translate/rules/java_csharp.cpp -- the rule set java of the C# back end (see the header).
//
// One Pass per call. It clones the units, then rewrites each class: its declarations (modifiers, names, the members Java's construction
// order moves), its statements and its expressions, each rewritten from the Java node with the Java facts still on it (the types are
// Java's until the last walk restates them as .NET's). A library call's C# template is parsed into L2 (TemplateReader) with the call's
// own target and arguments in its holes.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {


void Pass::index(Node* class_node) {
    auto* cd = ir::get<ir::ClassDecl>(class_node);
    if (cd == nullptr) return;
    if (cd->qname) classes_[*cd->qname] = cd;
    for (Node* m : cd->members) index(m);
}

bool Pass::overrides_base(const ir::ClassDecl& c, const ir::MethodDecl& m) const {
    const auto signature = [](const ir::MethodDecl& md) {
        std::vector<TypeP> sig;
        for (Node* p : md.params) {
            if (const auto* pp = ir::get<ir::Param>(p)) sig.push_back(pp->type);
        }
        return sig;
    };
    const auto mine = signature(m);
    std::set<std::string> seen;
    for (const ir::ClassDecl* b = base_of(c); b != nullptr && b->qname && seen.insert(*b->qname).second; b = base_of(*b)) {
        for (Node* xn : b->members) {
            const auto* x = ir::get<ir::MethodDecl>(xn);
            if (x != nullptr && x->kind == "method" && jname(*x) == jname(m) && signature(*x) == mine && !has(x->mods, "static") && !has(x->mods, "private")) return true;
        }
    }
    return false;
}

bool Pass::closeable(const ir::ClassDecl& start) const {
    std::set<std::string> seen;
    std::vector<const ir::ClassDecl*> todo{&start};   // (its bases, and the interfaces of the program they implement)
    while (!todo.empty()) {
        const ir::ClassDecl* c = todo.back();
        todo.pop_back();
        if (c == nullptr || !c->qname || !seen.insert(*c->qname).second) continue;
        for (const TypeP& i : c->implements) {
            const std::string* q = qual(i);
            if (q != nullptr && (*q == "java.lang.AutoCloseable" || *q == "java.io.Closeable")) return true;
            if (q != nullptr) todo.push_back(class_named(*q));
        }
        todo.push_back(base_of(*c));
    }
    return false;
}

// What of this class the rule set does not carry yet (each named in the header): the reason, or nothing.
std::optional<std::string> Pass::refused_class(ir::ClassDecl& c) {
    if (const auto why = refused_decl_.find(&c); why != refused_decl_.end()) return why->second;
    return std::nullopt;
}

// ---- before the rewrite: what the whole program says ---------------------------------------------------------------------------------

void Pass::prepare(std::vector<Node*>& classes) {
    for (Node* cn : classes) {   // CodeBreaker's Class and Constructor are of no type in C#: what Java types T is an object, cast where it is used
        ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
        if (c.qname != "java.lang.Class" && c.qname != "java.lang.reflect.Constructor") continue;
        c.typeparams.clear();
        c.tparams.clear();
        const auto plain = [&](const TypeP& t) { return t && t->kind() == "typevar" ? obj_type() : t; };
        for (Node* m : c.members) {
            for (Node* n : ir::walk(m)) {
                n->type = plain(n->type);
                ir::visit(*n, [&](auto& k) {
                    using K = std::decay_t<decltype(k)>;
                    if constexpr (std::is_same_v<K, ir::Local> || std::is_same_v<K, ir::Param> || std::is_same_v<K, ir::FieldDecl>) k.type = plain(k.type);
                    if constexpr (std::is_same_v<K, ir::MethodDecl>) k.ret = plain(k.ret);
                });
            }
        }
    }
    for (Node* cn : classes) {   // an enum of objects is a class: a plain one stays a C# enum
        ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
        if (c.kind != "enum" || !c.qname) continue;
        bool rich = false, bodies = false;
        std::vector<std::string> names;
        for (Node* m : c.members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (const auto* ec = ir::get<ir::EnumConst>(m)) {
                names.push_back(ec->sym->name);
                rich = rich || !ec->args.empty();
                bodies = bodies || ec->body != nullptr;
            } else if (ir::is<ir::FieldDecl>(m) || (md != nullptr && !has(md->mods, "IMPLICIT"))) {
                rich = true;
            }
        }
        if (rich || bodies) object_enums_[*c.qname] = std::move(names);
        if (bodies) {   // what a constant's body must give makes the enum's class abstract
            const bool open = std::any_of(c.members.begin(), c.members.end(), [](Node* m) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                return md != nullptr && has(md->mods, "abstract");
            });
            if (open && !has(c.mods, "abstract")) c.mods.push_back("abstract");
            std::erase(c.mods, "final");
        }
    }
    prepare_local_classes(java_, classes);
    prepare_inner_classes(classes);
    prepare_lambda_classes();
    for (Node* u : java_) {
        for (Node* n : ir::walk(u)) {
            if (const auto* caught = ir::get<ir::Catch>(n)) {
                for (const TypeP& t : caught->types) catches_negative_size_ = catches_negative_size_ || (qual(t) != nullptr && *qual(t) == "java.lang.NegativeArraySizeException");
            }
        }
    }
    for (Node* cn : classes) {   // an abstract class that leaves an interface's method to its subclasses declares it abstract (C# requires it)
        ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
        if (c.kind != "class" || !has(c.mods, "abstract")) continue;
        std::set<std::pair<std::string, std::size_t>> have;
        std::set<std::string> seen;
        for (ir::ClassDecl* k = &c; k != nullptr && k->qname && seen.insert(*k->qname).second; k = base_of(*k)) {
            for (Node* m : k->members) {
                if (const auto* md = ir::get<ir::MethodDecl>(m)) have.emplace(md->name.value_or(""), md->params.size());
            }
        }
        std::vector<TypeP> todo = c.implements;
        std::set<std::string> faces;
        std::vector<Node*> added;
        while (!todo.empty()) {
            const TypeP t = todo.back();
            todo.pop_back();
            const std::string* q = qual(t);
            ir::ClassDecl* i = q != nullptr ? class_named(*q) : nullptr;
            if (i == nullptr || !i->qname || !faces.insert(*i->qname).second) continue;
            todo.insert(todo.end(), i->implements.begin(), i->implements.end());
            for (Node* mn : i->members) {
                const auto* m = ir::get<ir::MethodDecl>(mn);
                if (m == nullptr || ir::present(m->body) || has(m->mods, "static")) continue;
                const std::pair<std::string, std::size_t> key{m->name.value_or(""), m->params.size()};
                if (have.contains(key)) continue;
                ir::MethodDecl copy;
                copy.sym = m->sym;
                copy.name = m->name;
                copy.kind = "method";
                copy.params = m->params;
                copy.ret = m->ret;
                copy.mods = {"public", "abstract"};
                copy.typeparams = m->typeparams;
                added.push_back(ir::make(arena_, std::move(copy), TypeP{}, mn->line, mn->col));
                have.insert(key);
            }
        }
        c.members.insert(c.members.end(), added.begin(), added.end());
    }
    for (Node* cn : classes) {   // the arrays something stores into: a list made over one (Arrays.asList) would have to see it
        for (Node* n : ir::walk(cn)) {
            const auto stored = [&](Node* target) {
                const auto* at = target != nullptr ? ir::get<ir::Index>(strip(target)) : nullptr;
                if (at != nullptr && at->arr != nullptr && at->arr->type) stored_arrays_.insert(ir::to_text(*at->arr->type));
            };
            if (const auto* a = ir::get<ir::Assign>(n)) stored(a->target);
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->sym != nullptr && c->sym->owner == "java.util.Arrays" && c->sym->name == "asList" &&
                                                      c->args.size() == 1 && c->args[0]->type && c->args[0]->type->kind() == "array")
                list_over_array_ = true;
        }
    }
    prepare_boxed_nulls(classes);
}

Result Pass::run(std::span<Node* const> units) {
    Result result;
    std::vector<Node*> java;
    for (Node* u : units) {
        const auto* unit = ir::get<ir::Unit>(u);
        if (unit == nullptr || unit->lang != "java") {
            result.units.push_back(u);
            continue;
        }
        Node* copy = ir::clone(arena_, u);
        result.units.push_back(copy);
        java.push_back(copy);
        for (Node* t : ir::get<ir::Unit>(copy)->types) index(t);
    }
    std::vector<Node*> classes;
    const std::function<void(Node*)> collect = [&](Node* n) {
        if (auto* cd = ir::get<ir::ClassDecl>(n)) {
            classes.push_back(n);
            for (Node* m : cd->members) collect(m);
        }
    };
    for (Node* u : java) {
        for (Node* t : ir::get<ir::Unit>(u)->types) collect(t);
    }
    java_ = java;
    prepare(classes);
    for (Node* u : java) {
        for (Node*& t : ir::get<ir::Unit>(u)->types) {
            auto* cd = ir::get<ir::ClassDecl>(t);
            if (cd == nullptr) continue;
            if (const auto why = refused_class(*cd)) {
                t = mk_.unsupported("class", *why + " (" + cd->name.value_or("") + ")");
                continue;
            }
            try {
                rewrite_class(*cd);
            } catch (const Declined& d) {
                t = mk_.unsupported(d.kind, d.why);
            }
        }
    }
    for (Node* u : java) {   // the types last, once every unit is rewritten: the rules above read Java's (of other units' classes too)
        for (Node*& t : ir::get<ir::Unit>(u)->types) {
            auto* cd = ir::get<ir::ClassDecl>(t);
            if (cd == nullptr) continue;
            try {
                for (Node*& m : cd->members) {
                    try {
                        retype(m);
                    } catch (const Declined& d) {
                        if (auto* md = ir::get<ir::MethodDecl>(m); md != nullptr && ir::present(md->body)) {
                            md->body = mk_.block({mk_.expr_stmt(mk_.unsupported(d.kind, d.why))});
                            retype(m);
                        } else {
                            throw;
                        }
                    }
                }
                ir::ClassDecl shell = *cd;
                shell.members.clear();
                Node* head = ir::make(arena_, std::move(shell));
                retype(head);
                const auto& h = *ir::get<ir::ClassDecl>(head);
                cd->extends = h.extends;
                cd->implements = h.implements;
                cd->tparams = h.tparams;
            } catch (const Declined& d) {
                t = mk_.unsupported(d.kind, d.why + " (" + cd->name.value_or("") + ")");
                continue;
            }
            note_runtime(t);
        }
    }
    result.runtime = runtime_;
    return result;
}

}  // namespace jcs


Result lower(Arena& arena, std::span<ir::Node* const> units, const cb::java::apimap::Registry& registry) {
    jcs::Pass pass(arena, registry);
    return pass.run(units);
}

cb::dotnet::decompiler::csharp::JavaRestater csharp_restater(const cb::java::apimap::Registry& registry) {
    return [&registry](Arena& arena, std::span<ir::Node* const> units) {
        Result r = lower(arena, units, registry);
        return cb::dotnet::decompiler::csharp::JavaRestated{std::move(r.units), std::move(r.runtime)};
    };
}

}  // namespace cb::translate::rules::java_csharp
