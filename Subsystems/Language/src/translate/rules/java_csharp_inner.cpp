// translate/rules/java_csharp_inner.cpp -- the Java to C# rule set, classes declared in methods, anonymous classes and inner classes.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- classes in methods, anonymous classes, inner classes ---------------------------------------------------------------------------
//
// C# has neither classes declared in a method nor anonymous ones, and its nested classes hold no outer instance. Each class declared in a
// method or anonymous is hoisted to a member of the class around it (an anonymous one named Anon1, Anon2 ..., an enum constant's body
// Const_NAME), with a field `cap_x` for each local of the methods around it that it reads, given to its constructor (`cap_x_arg`); an
// inner class that reaches its outer instance gets a field `outer_`, given first. `Outer.this` is then the path of outer_ fields from
// the class that names it, and a class that needs them is made with them.

// Is `q` this class or one it extends (among the program's classes)?
bool Pass::is_a(const ir::ClassDecl* c, const std::string& q) const {
    std::set<std::string> seen;
    for (; c != nullptr && c->qname && seen.insert(*c->qname).second; c = base_of(*c)) {
        if (*c->qname == q) return true;
    }
    return false;
}

// A class as its own members name it: a generic one with its own type variables.
TypeP Pass::own_type(const std::string& qname) const {
    const ir::ClassDecl* c = class_named(qname);
    if (c == nullptr || c->typeparams.empty()) return ir::class_type(qname);
    ir::ClassType own;
    own.name = qname;
    for (const std::string& t : c->typeparams) own.args.push_back(ir::typevar_type(t));
    return ir::make_type(std::move(own));
}

bool is_inner(const ir::ClassDecl& c) { return c.kind == "class" && c.outer && !has(c.mods, "static"); }

// Does anything in `c` reach an instance of a class around it?
bool Pass::reaches_outer(const ir::ClassDecl& c) const {
    const auto around = [&](const std::string& q) {
        if (is_a(&c, q)) return false;
        for (const ir::ClassDecl* k = c.outer ? class_named(*c.outer) : nullptr; k != nullptr; k = k->outer ? class_named(*k->outer) : nullptr) {
            if (is_a(k, q)) return true;
        }
        return false;
    };
    for (Node* m : c.members) {
        if (const auto* nested = ir::get<ir::ClassDecl>(m); nested != nullptr && has(nested->mods, "static")) continue;
        for (Node* n : ir::walk(m)) {
            if (const auto* th = ir::get<ir::This>(n)) {
                const std::string* q = qual(th->qualifier ? th->qualifier : n->type);
                if (q != nullptr && around(*q)) return true;
            }
            if (const auto* call = ir::get<ir::Call>(n);
                call != nullptr && call->target == nullptr && call->sym != nullptr && !call->sym->is_static && call->sym->owner && around(*call->sym->owner))
                return true;
            if (const auto* made = ir::get<ir::New>(n); made != nullptr && made->outer == nullptr && made->body == nullptr) {
                const std::string* q = qual(n->type);
                if (q != nullptr && inner_.contains(*q)) {
                    const ir::ClassDecl* other = class_named(*q);
                    if (other != nullptr && other->outer && around(*other->outer)) return true;
                }
            }
        }
    }
    return false;
}

const Pass::Hoisted* Pass::hoisted(const ir::ClassDecl& c) const {
    if (!c.qname) return nullptr;
    const auto it = hoisted_.find(*c.qname);
    return it != hoisted_.end() && it->second.decl == &c ? &it->second : nullptr;
}

bool Pass::has_captures(const ir::ClassDecl& c) const {
    const Hoisted* h = hoisted(c);
    return h != nullptr && !h->captures.empty();
}

// The locals and parameters these nodes declare.
std::set<std::string> declared_in(const std::vector<Node*>& nodes) {
    std::set<std::string> out;
    for (Node* n : nodes) {
        if (ir::is<ir::Name>(n)) continue;
        ir::visit(*n, [&](auto& k) {
            if constexpr (requires { k.sym; }) {
                const ir::Sym* s = k.sym.get();
                if (s != nullptr && (s->kind == ir::SymKind::Local || s->kind == ir::SymKind::Param)) out.insert(s->name);
            }
        });
    }
    return out;
}

void Pass::prepare_local_classes(std::span<Node* const> units, std::vector<Node*>& classes) {
    const jmodel::Model model(units);
    std::map<std::string, int> local_names;   // (Java may reuse a local class's name in another method; a member's must be unique)
    for (Node* u : units) {
        for (Node* n : ir::walk(u)) {
            if (const auto* lc = ir::get<ir::LocalClass>(n)) ++local_names[ir::get<ir::ClassDecl>(lc->decl)->qname.value_or("")];
        }
    }
    int anonymous = 0;
    for (const auto& entry : model.classes()) {
        const jmodel::ClassInfo& ci = *entry.second;
        if (!(ci.local || ci.anon) || ci.outer == nullptr) continue;
        const auto refuse = [&](std::string why) { refused_[ci.node] = std::move(why); };
        ir::ClassDecl* around = ci.outer->decl;
        if (ci.outer->local || ci.outer->anon) {
            const auto found = hoist_of_.find(ci.outer->node);
            around = found != hoist_of_.end() ? found->second : nullptr;
        }
        if (around == nullptr || !around->qname) {
            refuse("a class inside a class that could not be written");
            continue;
        }
        ir::ClassDecl copy = *ci.decl;
        std::string name, q;
        Hoisted made;
        const auto forwarding_ctor = [&](const ir::SymP& base, const std::vector<Node*>& given, const std::vector<TypeP>& types) {
            ir::MethodDecl ctor;
            ctor.sym = ir::make_sym(ir::SymKind::Ctor, name, q);
            ctor.name = name;
            ctor.kind = "ctor";
            ctor.ret = ir::void_type();
            std::vector<Node*> forwarded;
            for (std::size_t i = 0; i < given.size(); ++i) {
                const TypeP type = types[i];
                const ir::SymP param = ir::make_sym(ir::SymKind::Param, "a" + std::to_string(i), std::nullopt, false, type);
                ctor.params.push_back(ir::make(arena_, ir::Param{.sym = param, .type = type}));
                forwarded.push_back(mk_.name(param, type));
                ctor.sym->params.push_back(type);
            }
            std::vector<Node*> body;
            if (!forwarded.empty()) body.push_back(ir::make(arena_, ir::CtorCall{.kind = "super", .sym = base, .args = std::move(forwarded)}));
            ctor.body = mk_.block(std::move(body));
            return ir::make(arena_, std::move(ctor));
        };
        if (const auto* constant = ir::get<ir::EnumConst>(ci.enum_const)) {   // a constant with a body: a class of the enum's, made with the constant's arguments
            name = "Const_" + constant->sym->name;
            q = *around->qname + "." + name;
            copy.kind = "class";
            copy.extends = ir::class_type(*around->qname);
            copy.implements.clear();
            std::erase_if(copy.members, [](Node* m) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                return md != nullptr && md->kind == "ctor";
            });
            std::vector<TypeP> types;
            for (std::size_t i = 0; i < constant->args.size(); ++i) {
                const bool typed = constant->ctor != nullptr && i < constant->ctor->params.size() && static_cast<bool>(constant->ctor->params[i]);
                types.push_back(typed ? constant->ctor->params[i] : constant->args[i]->type);
            }
            copy.members.push_back(forwarding_ctor(constant->ctor, constant->args, types));
        } else if (ci.anon) {
            const auto& creation = *ir::get<ir::New>(ci.creation);
            if (creation.outer != nullptr) {
                refuse("an anonymous class made on an outer instance");
                continue;
            }
            if (creation.sym != nullptr && creation.sym->varargs) {
                refuse("an anonymous class with a varargs base constructor");
                continue;
            }
            if (std::any_of(copy.members.begin(), copy.members.end(), [](Node* m) { return ir::is<ir::ClassDecl>(m); })) {
                refuse("an anonymous class with a class inside it");
                continue;
            }
            do {
                name = "Anon" + std::to_string(++anonymous);
                q = *around->qname + "." + name;
            } while (class_named(q) != nullptr);
            const bool is_interface = !ci.ifaces.empty();
            const std::string target = is_interface ? ci.ifaces[0] : ci.base.value_or("java.lang.Object");
            const TypeP written = copy.extends ? copy.extends : ci.creation->type;
            copy.extends = TypeP{};
            copy.implements.clear();
            if (model.info(target) != nullptr) {
                if (is_interface) copy.implements.push_back(written);
                else copy.extends = written;
            } else if (function_table().contains(target) || target == "java.lang.Runnable") {
                const jmodel::Signature* single = jmodel::library_functional(target);
                if (single == nullptr) {
                    refuse("an anonymous " + target);
                    continue;
                }
                made.delegate_method = single->name;
                const std::string* typed = qual(ci.creation->type);
                made.delegate_type = typed != nullptr && *typed == target ? ci.creation->type : written;
            } else if (target == "java.lang.Comparable" || target == "java.lang.AutoCloseable" || target == "java.io.Closeable" || target == "java.util.Iterator" ||
                       target == "java.lang.Iterable") {
                copy.implements.push_back(written);
            } else if (const auto mapped = class_table().find(target); mapped != class_table().end() && mapped->second.ends_with("Exception")) {
                copy.extends = written;
            } else if (!is_interface && generic_table().contains(target)) {   // `new ArrayList<>() {{ add(1); }}`: a collection filled as it is made
                const bool overrides = std::any_of(copy.members.begin(), copy.members.end(), [](Node* m) {
                    const auto* md = ir::get<ir::MethodDecl>(m);
                    return md != nullptr && md->kind == "method" && !has(md->mods, "IMPLICIT");
                });
                if (overrides) {
                    refuse("an anonymous class overriding methods of the library type " + target);
                    continue;
                }
                copy.extends = written;
                for (Node* member : copy.members) {   // what the block calls by name alone is the collection's own
                    for (Node* n : own_nodes(member)) {
                        auto* call = ir::get<ir::Call>(n);
                        if (call == nullptr || call->target != nullptr || call->sym == nullptr || call->sym->is_static) continue;
                        if (class_named(call->sym->owner.value_or("")) == nullptr) call->target = ir::make(arena_, ir::This{}, written);
                    }
                }
            } else if (target != "java.lang.Object") {
                refuse("an anonymous class of the library type " + target);
                continue;
            }
            std::erase_if(copy.members, [](Node* m) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                return md != nullptr && md->kind == "ctor";
            });
            // its one constructor hands its arguments to the base's
            std::vector<TypeP> types;
            for (std::size_t i = 0; i < creation.args.size(); ++i) {
                const bool typed = creation.sym != nullptr && i < creation.sym->params.size() && creation.sym->params[i] && creation.sym->params[i]->kind() != "typevar";
                types.push_back(typed ? creation.sym->params[i] : creation.args[i]->type);
            }
            copy.members.push_back(forwarding_ctor(creation.sym, creation.args, types));
        } else {
            q = ci.decl->qname.value_or("");
            name = ci.decl->name.value_or("");
            if (local_names[q] > 1 || class_named(q) != nullptr) {
                refuse("two classes named " + name + " where C# needs one");
                continue;
            }
        }
        copy.name = name;
        copy.qname = q;
        copy.outer = *around->qname;
        if (!ci.needs_outer && copy.kind == "class" && !has(copy.mods, "static")) copy.mods.push_back("static");   // (declared where there is no `this`)
        for (Node* member : copy.members) {   // javac leaves the owner of what such a class declares empty
            for (Node* n : own_nodes(member)) {
                ir::visit(*n, [&](auto& k) {
                    if constexpr (requires { k.sym; }) {
                        ir::Sym* s = k.sym.get();
                        if (s != nullptr && s->owner && s->owner->empty() && (s->kind == ir::SymKind::Field || s->kind == ir::SymKind::Method || s->kind == ir::SymKind::Ctor))
                            s->owner = q;
                    }
                });
                if (ir::is<ir::This>(n)) {
                    const std::string* t = qual(n->type);
                    if (t != nullptr && t->empty()) n->type = ir::class_type(q);
                }
            }
        }
        Node* node = ir::make(arena_, std::move(copy), TypeP{}, ci.node->line, ci.node->col);
        made.decl = ir::get<ir::ClassDecl>(node);
        around->members.push_back(node);
        index(node);
        hoist_of_[ci.node] = made.decl;
        hoisted_[q] = std::move(made);
        const std::function<void(Node*)> collect = [&](Node* n) {
            if (auto* cd = ir::get<ir::ClassDecl>(n)) {
                classes.push_back(n);
                for (Node* m : cd->members) collect(m);
            }
        };
        collect(node);
    }
    find_local_captures();
    add_capture_fields();
}

// What each class reads from the methods around it: the names its members do not declare, then whatever a class it makes needs from there.
void Pass::find_local_captures() {
    const auto add = [](Hoisted& h, const std::string& name, const TypeP& type) {
        if (std::any_of(h.captures.begin(), h.captures.end(), [&](const auto& c) { return c.first == name; })) return false;
        h.captures.emplace_back(name, type);
        return true;
    };
    struct Part {
        Hoisted* owner;
        std::vector<Node*> nodes;
        std::set<std::string> declared;
    };
    std::vector<Part> parts;
    for (auto& [q, h] : hoisted_) {
        for (Node* member : h.decl->members) {
            Part part{&h, own_nodes(member), {}};
            part.declared = declared_in(part.nodes);
            for (Node* n : part.nodes) {
                const auto* read = ir::get<ir::Name>(n);
                if (read == nullptr || !read->sym || part.declared.contains(read->sym->name)) continue;
                add(h, read->sym->name, n->type);
                capture_names_[n] = "cap_" + read->sym->name;
            }
            parts.push_back(std::move(part));
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (Part& part : parts) {
            for (Node* n : part.nodes) {
                const auto* made = ir::get<ir::New>(n);
                if (made == nullptr) continue;
                const Hoisted* target = nullptr;
                if (made->body != nullptr) {
                    if (const auto found = hoist_of_.find(made->body); found != hoist_of_.end()) target = hoisted(*found->second);
                } else if (const std::string* q = qual(n->type)) {
                    if (const auto found = hoisted_.find(*q); found != hoisted_.end()) target = &found->second;
                }
                if (target == nullptr) continue;
                const std::vector<std::pair<std::string, TypeP>> wanted = target->captures;   // (it may be this class)
                for (const auto& [name, type] : wanted) {
                    if (part.declared.contains(name)) continue;
                    via_field_[n].insert(name);
                    if (add(*part.owner, name, type)) changed = true;
                }
            }
        }
    }
}

void Pass::add_capture_fields() {
    for (auto& [q, h] : hoisted_) {
        if (h.captures.empty()) continue;
        std::sort(h.captures.begin(), h.captures.end(), [](const auto& a, const auto& b) { return a.first < b.first; });   // (the map's order is no order)
        for (const auto& [name, type] : h.captures) {
            if (!type) {
                refused_decl_[h.decl] = "a captured local with no type (" + name + ")";
                continue;
            }
            const ir::SymP field = ir::make_sym(ir::SymKind::Field, "cap_" + name, q, false, type);
            h.fields.push_back(field);
            h.decl->members.push_back(ir::make(arena_, ir::FieldDecl{.sym = field, .type = type, .mods = {}}));
        }
        for (Node* mn : h.decl->members) {
            auto* m = ir::get<ir::MethodDecl>(mn);
            if (m == nullptr || m->kind != "ctor") continue;
            if (m->sym && m->sym->varargs) {
                refused_decl_[h.decl] = "a local class with a varargs constructor (" + h.decl->name.value_or("") + ")";
                continue;
            }
            std::vector<Node*> params, passed;
            std::vector<TypeP> types;
            for (const auto& [name, type] : h.captures) {
                const ir::SymP given = ir::make_sym(ir::SymKind::Param, "cap_" + name + "_arg", std::nullopt, false, type);
                params.push_back(ir::make(arena_, ir::Param{.sym = given, .type = type}));
                passed.push_back(mk_.name(given, type));
                types.push_back(type);
            }
            m->params.insert(m->params.begin(), params.begin(), params.end());
            if (m->sym) {
                auto shifted = std::make_shared<ir::Sym>(*m->sym);
                shifted->params.insert(shifted->params.begin(), types.begin(), types.end());
                m->sym = std::move(shifted);
            }
            for (Node* st : body_statements(m->body)) {
                auto* chained = ir::get<ir::CtorCall>(st);
                if (chained == nullptr) continue;
                for (Node* arg : chained->args) {   // (C# has no `this` in a constructor's initialiser: these read its parameters)
                    for (Node* n : own_nodes(arg)) {
                        if (const auto held = capture_names_.find(n); held != capture_names_.end()) held->second += "_arg";
                        if (ir::is<ir::New>(n)) before_base_.insert(n);
                    }
                }
                if (chained->kind != "this") continue;
                chained->args.insert(chained->args.begin(), passed.begin(), passed.end());
                if (chained->sym) {   // (its parameters line up with its arguments)
                    auto shifted = std::make_shared<ir::Sym>(*chained->sym);
                    shifted->params.insert(shifted->params.begin(), types.begin(), types.end());
                    if (!shifted->refs.empty()) shifted->refs.insert(shifted->refs.begin(), types.size(), shifted->refs.front());
                    chained->sym = std::move(shifted);
                }
            }
        }
    }
}

void Pass::prepare_inner_classes(const std::vector<Node*>& classes) {
    // which inner classes need their instance: one that makes another that does needs its own, so until nothing changes
    for (bool changed = true; changed;) {
        changed = false;
        for (Node* cn : classes) {
            const ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
            if (!is_inner(c) || !c.qname || inner_.contains(*c.qname) || !reaches_outer(c)) continue;
            inner_[*c.qname] = ir::make_sym(ir::SymKind::Field, "outer_", *c.qname, false, own_type(*c.outer));
            changed = true;
        }
    }
    for (Node* cn : classes) {   // `outer.new Inner()` hands it one whether it reads it or not
        for (Node* n : ir::walk(cn)) {
            const auto* made = ir::get<ir::New>(n);
            const std::string* q = made != nullptr && made->outer != nullptr ? qual(n->type) : nullptr;
            const ir::ClassDecl* c = q != nullptr ? class_named(*q) : nullptr;
            if (c != nullptr && c->outer && !inner_.contains(*q)) inner_[*q] = ir::make_sym(ir::SymKind::Field, "outer_", *q, false, own_type(*c->outer));
        }
    }
    for (Node* cn : classes) {
        ir::ClassDecl& c = *ir::get<ir::ClassDecl>(cn);
        if (!needs_outer(c)) continue;
        const ir::SymP& field = inner_.at(*c.qname);
        c.members.push_back(ir::make(arena_, ir::FieldDecl{.sym = field, .type = field->type, .mods = {}}));
        for (Node* mn : c.members) {
            auto* m = ir::get<ir::MethodDecl>(mn);
            if (m == nullptr || m->kind != "ctor") continue;
            if (m->sym && m->sym->varargs) {
                refused_decl_[&c] = "an inner class with a varargs constructor (" + c.name.value_or("") + ")";
                continue;
            }
            const ir::SymP given = ir::make_sym(ir::SymKind::Param, "outer_arg", std::nullopt, false, field->type);
            m->params.insert(m->params.begin(), ir::make(arena_, ir::Param{.sym = given, .type = field->type}));
            if (m->sym) {
                auto shifted = std::make_shared<ir::Sym>(*m->sym);
                shifted->params.insert(shifted->params.begin(), field->type);
                m->sym = std::move(shifted);
            }
            for (Node* st : body_statements(m->body)) {
                auto* chained = ir::get<ir::CtorCall>(st);
                if (chained == nullptr || chained->kind != "this") continue;
                chained->args.insert(chained->args.begin(), mk_.name(given, field->type));
                if (chained->sym) {   // (its parameters line up with its arguments)
                    auto shifted = std::make_shared<ir::Sym>(*chained->sym);
                    shifted->params.insert(shifted->params.begin(), field->type);
                    if (!shifted->refs.empty()) shifted->refs.insert(shifted->refs.begin(), shifted->refs.front());
                    chained->sym = std::move(shifted);
                }
            }
        }
    }
}

// The path of outer_ fields from the class being rewritten to its instance of `qname`: null when it is not one it holds.
Node* Pass::outer_path(const std::string& qname) {
    const ir::ClassDecl* k = cls_;
    Node* path = nullptr;
    while (k != nullptr && !is_a(k, qname)) {
        if (!needs_outer(*k)) return nullptr;   // (not an instance it holds: as written)
        const ir::SymP& field = inner_.at(*k->qname);
        Node* from = path != nullptr ? path : ir::make(arena_, ir::This{}, ir::class_type(*k->qname));
        path = ir::make(arena_, ir::Select{.obj = from, .sym = field}, field->type);
        k = k->outer ? class_named(*k->outer) : nullptr;
    }
    return k != nullptr ? path : nullptr;
}

// `this`, `Outer.this`: the path to the instance it names.
Node* Pass::this_node(Node* e) {
    auto& th = *ir::get<ir::This>(e);
    const std::string* q = qual(th.qualifier ? th.qualifier : e->type);
    if (q == nullptr) return e;
    if (Node* path = outer_path(*q)) return path;
    if (th.qualifier && cls_ != nullptr && is_a(cls_, *q)) {   // (`Self.this`)
        th.qualifier = TypeP{};
        e->type = ir::class_type(cls_->qname.value_or(""));
    }
    return e;
}

// A class that needs its outer instance or the locals it read, made: those first, then its own arguments.
Node* Pass::new_inner(Node* e, const ir::ClassDecl& c) {
    auto& made = *ir::get<ir::New>(e);
    std::vector<Node*> args;
    std::vector<TypeP> types;
    if (needs_outer(c)) {
        Node* outer = nullptr;
        const TypeP type = inner_.at(*c.qname)->type;
        if (made.outer != nullptr) {
            outer = jlib("NonNull", {expr(made.outer)}, type);   // (Java throws on `null.new Inner()`)
        } else {
            outer = outer_path(*c.outer);
            if (outer == nullptr) outer = ir::make(arena_, ir::This{}, cls_ != nullptr ? ir::class_type(cls_->qname.value_or("")) : type);
        }
        args.push_back(outer);
        types.push_back(type);
    }
    const Hoisted* local = hoisted(c);
    if (local != nullptr) {
        const auto from_field = via_field_.find(e);
        for (const auto& [name, type] : local->captures) {
            types.push_back(type);
            if (from_field != via_field_.end() && from_field->second.contains(name)) {
                if (before_base_.contains(e)) {
                    args.push_back(mk_.name(ir::make_sym(ir::SymKind::Param, "cap_" + name + "_arg", std::nullopt, false, type), type));
                } else {
                    const std::string owner = cls_ != nullptr ? cls_->qname.value_or("") : std::string();
                    args.push_back(mk_.field(ir::make(arena_, ir::This{}, ir::class_type(owner)), "cap_" + name, type));
                }
                continue;
            }
            args.push_back(expr(mk_.name(ir::make_sym(ir::SymKind::Local, name, std::nullopt, false, type), type)));
        }
    }
    for (std::size_t i = 0; i < made.args.size(); ++i) {
        const bool typed = made.sym != nullptr && i < made.sym->params.size() && made.sym->params[i] && made.sym->params[i]->kind() != "typevar";
        args.push_back(typed ? to(made.args[i], made.sym->params[i]) : expr(made.args[i]));
        types.push_back(typed ? made.sym->params[i] : made.args[i]->type);
    }
    auto sym = ir::make_sym(ir::SymKind::Ctor, c.name.value_or(""), c.qname);
    sym->params = std::move(types);
    const TypeP type = made.body != nullptr ? ir::class_type(c.qname.value_or("")) : e->type;   // (made inside the class around it, whose T it shares)
    Node* object = ir::make(arena_, ir::New{.sym = sym, .args = std::move(args)}, type);
    if (local != nullptr && !local->delegate_method.empty()) {   // a library functional interface is a delegate here: to this object's one method
        const auto method = ir::make_sym(ir::SymKind::Method, local->delegate_method, c.qname);
        Node* group = ir::make(arena_, ir::MethodRef{.target = object, .sym = method}, local->delegate_type);
        return ir::make(arena_, ir::New{.sym = ir::make_sym(ir::SymKind::Ctor, "delegate"), .args = {group}}, local->delegate_type);
    }
    return object;
}

// Can constructing this class (and the program classes above it) run nothing of a subclass? True when no constructor, instance
// initialiser or field initialiser calls an instance method or lets `this` go anywhere but a field access.
bool Pass::base_construction_is_closed(const ir::ClassDecl* base) const {
    std::set<std::string> seen;
    for (; base != nullptr && base->qname && seen.insert(*base->qname).second; base = base_of(*base)) {
        for (Node* m : base->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            const auto* f = ir::get<ir::FieldDecl>(m);
            const bool runs = (md != nullptr && (md->kind == "ctor" || md->kind == "init")) || (f != nullptr && !has(f->mods, "static") && f->init != nullptr);
            if (!runs) continue;
            std::size_t thises = 0, field_reads = 0;
            for (Node* n : own_nodes(m)) {
                if (ir::is<ir::This>(n)) ++thises;
                if (const auto* sel = ir::get<ir::Select>(n); sel != nullptr && ir::is<ir::This>(sel->obj)) ++field_reads;
                if (const auto* call = ir::get<ir::Call>(n); call != nullptr && call->target == nullptr && (call->sym == nullptr || !call->sym->is_static)) return false;
            }
            if (thises > field_reads) return false;
        }
    }
    return true;
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
