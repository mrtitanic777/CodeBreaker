// translate/rules/java_csharp_lambdas.cpp -- the Java to C# rule set, enums of objects and the lambdas of the program's own interfaces.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- enums of objects ----------------------------------------------------------------------------------------------------------------
//
// A Java enum with fields, methods, constructor arguments or constants with bodies is a class of objects; C#'s enum is a named number. It is
// written as a class of the runtime's JEnum (its JName and JOrdinal), each constant a static field made in order by JLib.EnumMade, a
// constant with a body an object of its hoisted class Const_NAME; values() is the array of them, valueOf JLib.EnumOf, and a switch on
// one switches on its ordinal.

void Pass::enum_members(ir::ClassDecl& c) {
    const std::string qname = c.qname.value_or("");
    runtime_.insert("JavaRt");
    runtime_.insert("JavaCollections");
    const TypeP self = ir::class_type(qname);
    std::vector<Node*> kept;
    std::int64_t ordinal = 0;
    for (Node* mn : c.members) {
        const auto* ec = ir::get<ir::EnumConst>(mn);
        if (ec == nullptr) continue;
        TypeP made_type = self;
        if (ec->body != nullptr) {
            if (const auto own = hoist_of_.find(ec->body); own != hoist_of_.end()) made_type = ir::class_type(own->second->qname.value_or(""));
            else throw Declined{"enum", refused_.contains(ec->body) ? refused_.at(ec->body) : std::string("an enum constant with a body")};
        }
        auto sym = ec->ctor != nullptr ? std::make_shared<ir::Sym>(*ec->ctor) : ir::make_sym(ir::SymKind::Ctor, c.name.value_or(""), qname);
        if (ec->body != nullptr) {
            sym->name = hoist_of_.at(ec->body)->name.value_or(sym->name);
            sym->owner = qual(made_type) != nullptr ? std::optional<std::string>(*qual(made_type)) : std::nullopt;
        }
        Node* made = ir::make(arena_, ir::New{.sym = sym, .args = ec->args}, made_type);
        Node* named = jlib("EnumMade", {made, mk_.text(ec->sym->name), mk_.number(ordinal++)}, self);
        ir::FieldDecl field;
        field.sym = ir::make_sym(ir::SymKind::Field, ec->sym->name, qname, true, self);
        field.type = self;
        field.init = named;
        field.mods = {"public", "static", "final"};
        kept.push_back(ir::make(arena_, std::move(field)));
    }
    for (Node* mn : c.members) {
        const auto* md = ir::get<ir::MethodDecl>(mn);
        if (ir::is<ir::EnumConst>(mn) || (md != nullptr && md->kind != "ctor" && has(md->mods, "IMPLICIT"))) continue;
        kept.push_back(mn);
    }
    c.members = std::move(kept);
    c.kind = "class";
    c.extends = ir::class_type("JEnum");
}

// A call of an enum of objects' own or inherited methods (values, valueOf, name, ordinal ...); null for any other call.
Node* Pass::enum_call(Node* e) {
    auto& call = *ir::get<ir::Call>(e);
    const ir::Sym& s = *call.sym;
    const std::string owner = s.owner.value_or("");
    const ir::ClassDecl* c = class_named(owner);
    const ir::ClassDecl* of = c != nullptr && c->qname && object_enum(*c->qname) != nullptr ? c : nullptr;
    if (of == nullptr && call.target != nullptr) {
        const std::string* tq = qual(call.target->type);
        const ir::ClassDecl* tc = tq != nullptr ? class_named(*tq) : nullptr;
        if (tc != nullptr && object_enum(*tq) != nullptr) of = tc;
    }
    if (of == nullptr && call.target == nullptr && owner == "java.lang.Enum" && cls_ != nullptr && cls_->qname && object_enum(*cls_->qname) != nullptr)
        of = cls_;   // (`name()` inside the enum)
    if (of == nullptr) return nullptr;
    const std::string q = *of->qname;
    const TypeP self = ir::class_type(q);
    const auto receiver = [&]() -> Node* {
        if (call.target != nullptr && !ir::is<ir::TypeName>(call.target)) return expr(call.target);
        return ir::make(arena_, ir::This{}, self);
    };
    if (s.is_static && (s.name == "values" || s.name == "valueOf")) {
        std::vector<Node*> all;
        for (const std::string& n : *object_enum(q)) all.push_back(mk_.field(mk_.type_name(self), n, self, true));
        Node* array = ir::make(arena_, ir::NewArray{.elem = self, .init = std::move(all)}, ir::array_of(self));
        if (s.name == "values") return array;
        return jlib("EnumOf", {array, expr(call.args.at(0))}, self);
    }
    const bool inherited = owner == "java.lang.Enum" || c == nullptr;
    if (!inherited) return nullptr;
    if (s.name == "name" && call.args.empty()) return mk_.field(receiver(), "JName", ir::class_type("java.lang.String"));
    if (s.name == "ordinal" && call.args.empty()) return mk_.field(receiver(), "JOrdinal", ir::i32_type());
    if (s.name == "compareTo" && call.args.size() == 1) return mk_.call(receiver(), "CompareTo", {expr(call.args[0])}, ir::i32_type());
    if (s.name == "toString" && call.args.empty()) return mk_.call(receiver(), "ToString", {}, ir::class_type("java.lang.String"));
    if (s.name == "equals" && call.args.size() == 1) return mk_.call(receiver(), "Equals", {expr(call.args[0])}, ir::bool_type());
    return nullptr;
}

// A switch on an enum of objects: on its ordinal, each constant's label its number (C# cases need constants). The scrutinee as written.
Node* Pass::enum_scrutinee(Node* scrutinee, std::vector<Node*>& cases) {
    const std::string* q = qual(scrutinee->type);
    const std::vector<std::string>* names = q != nullptr ? object_enum(*q) : nullptr;
    if (names == nullptr) return expr(scrutinee);
    for (Node* cn : cases) {
        for (Node*& l : ir::get<ir::Case>(cn)->labels) {
            const auto* sel = ir::get<ir::Select>(strip(l));
            const auto* name = ir::get<ir::Name>(strip(l));
            const std::string label = sel != nullptr && sel->sym ? sel->sym->name : name != nullptr && name->sym ? name->sym->name : std::string();
            const auto at = std::find(names->begin(), names->end(), label);
            if (at == names->end()) throw Declined{"enum", "a case label that is not a constant of " + *q};
            l = mk_.number(at - names->begin());
        }
    }
    return mk_.field(expr(scrutinee), "JOrdinal", ir::i32_type());
}

// ---- lambdas of the program's interfaces --------------------------------------------------------------------------------------------
//
// C#'s lambda converts to a delegate, never to an interface. An interface of the program that a lambda (or a method reference) is made for,
// with one method to implement, gets a class JFn that implements it over a delegate, and the lambda is made as one: `new Op<int>.JFn(x => x
// + 1)`.

// The one method an interface leaves to implement, with what it inherits; null when there are several, or one a generic parent would retype.
const ir::MethodDecl* Pass::single_abstract(const ir::ClassDecl& start) const {
    std::vector<const ir::MethodDecl*> found;
    std::set<std::string> seen;
    bool must_close = false;
    const std::function<bool(const ir::ClassDecl&, bool)> visit = [&](const ir::ClassDecl& k, bool top) {
        if (!k.qname || !seen.insert(*k.qname).second) return true;
        if (!k.typeparams.empty() && !top) return false;
        for (Node* mn : k.members) {
            const auto* m = ir::get<ir::MethodDecl>(mn);
            if (m == nullptr || has(m->mods, "static") || has(m->mods, "default") || has(m->mods, "private") || ir::present(m->body)) continue;
            const std::string name = m->name.value_or("");
            if (object_method(name, m->params.size())) continue;
            const bool again = std::any_of(found.begin(), found.end(), [&](const ir::MethodDecl* x) { return x->name == m->name && x->params.size() == m->params.size(); });
            if (!again) found.push_back(m);
        }
        std::vector<TypeP> parents = k.implements;
        if (k.extends) parents.push_back(k.extends);
        for (const TypeP& parent : parents) {
            const std::string* q = qual(parent);
            if (q == nullptr) return false;
            if (*q == "java.lang.Object") continue;
            if (*q == "java.lang.AutoCloseable" || *q == "java.io.Closeable") {
                must_close = true;
            } else if (const ir::ClassDecl* up = class_named(*q)) {
                if (!visit(*up, false)) return false;
            } else {
                return false;
            }
        }
        return true;
    };
    if (!visit(start, true) || found.size() != 1 || !found[0]->typeparams.empty()) return nullptr;
    if (must_close && !(found[0]->name == "close" && found[0]->params.empty())) return nullptr;
    return found[0];
}

void Pass::prepare_lambda_classes() {
    for (Node* u : java_) {   // the interfaces of the program that lambdas are made for
        for (Node* n : ir::walk(u)) {
            if (!ir::is<ir::Lambda>(n) && !ir::is<ir::MethodRef>(n)) continue;
            const std::string* q = qual(n->type);
            const ir::ClassDecl* target = q != nullptr ? class_named(*q) : nullptr;
            if (target == nullptr || target->kind != "interface" || lambda_interfaces_.contains(*q)) continue;
            if (const ir::MethodDecl* method = single_abstract(*target)) lambda_interfaces_.emplace(*q, method);
        }
    }
    for (const auto& [q, m] : lambda_interfaces_) {
        ir::ClassDecl& face = *class_named(q);
        const std::string fq = q + ".JFn";
        // the delegate it holds: Func<params..., result>, or Action<params...>
        std::vector<TypeP> types;
        for (Node* p : m->params) types.push_back(ir::get<ir::Param>(p)->type);
        const bool returns = m->ret && m->ret->kind() != "void";
        if (returns) types.push_back(m->ret);
        const TypeP fn = ir::class_type(returns ? "System.Func" : "System.Action", std::move(types));
        const ir::SymP field = ir::make_sym(ir::SymKind::Field, "body", fq, false, fn);
        const auto self = [&] { return ir::make(arena_, ir::This{}, ir::class_type(fq)); };
        const auto held = [&] { return ir::make(arena_, ir::Select{.obj = self(), .sym = field}, fn); };
        ir::MethodDecl ctor;
        ctor.sym = ir::make_sym(ir::SymKind::Ctor, "JFn", fq);
        ctor.sym->params = {fn};
        ctor.name = "JFn";
        ctor.kind = "ctor";
        ctor.ret = ir::void_type();
        ctor.mods = {"public"};
        const ir::SymP given = ir::make_sym(ir::SymKind::Param, "body", std::nullopt, false, fn);
        ctor.params = {ir::make(arena_, ir::Param{.sym = given, .type = fn})};
        ctor.body = mk_.block({mk_.expr_stmt(mk_.assign(held(), mk_.name(given, fn)))});
        ir::MethodDecl method;
        method.sym = std::make_shared<ir::Sym>(*m->sym);
        method.sym->owner = fq;
        method.name = m->name;
        method.kind = "method";
        method.ret = m->ret;
        method.mods = {"public"};
        std::vector<Node*> passed;
        for (std::size_t i = 0; i < m->params.size(); ++i) {
            const TypeP type = ir::get<ir::Param>(m->params[i])->type;
            const ir::SymP a = ir::make_sym(ir::SymKind::Param, "a" + std::to_string(i), std::nullopt, false, type);
            method.params.push_back(ir::make(arena_, ir::Param{.sym = a, .type = type}));
            passed.push_back(mk_.name(a, type));
        }
        auto invoke = ir::make_sym(ir::SymKind::Method, "Invoke");
        invoke->flags.push_back("delegate");
        Node* run = ir::make(arena_, ir::Call{.target = held(), .sym = invoke, .args = std::move(passed)}, m->ret);
        method.body = mk_.block({returns ? ir::make(arena_, ir::Return{.expr = run}) : mk_.expr_stmt(run)});
        ir::ClassDecl jfn;
        jfn.kind = "class";
        jfn.name = "JFn";
        jfn.qname = fq;
        jfn.outer = q;
        jfn.mods = {"public", "final"};
        jfn.implements = {own_type(q)};
        jfn.members = {ir::make(arena_, ir::FieldDecl{.sym = field, .type = fn, .mods = {"private", "final"}}), ir::make(arena_, std::move(ctor)),
                       ir::make(arena_, std::move(method))};
        Node* node = ir::make(arena_, std::move(jfn));
        face.members.push_back(node);
        index(node);
    }
}

// A lambda or a method group made for an interface of the program: an object of its JFn over it.
Node* Pass::as_interface(Node* fn, const TypeP& face) {
    const std::string* q = qual(face);
    if (q == nullptr || !lambda_interfaces_.contains(*q)) return fn;
    const auto* c = std::get_if<ir::ClassType>(&face->body);
    const TypeP made = ir::class_type(*q + ".JFn", c != nullptr ? c->args : std::vector<TypeP>{});
    return ir::make(arena_, ir::New{.sym = ir::make_sym(ir::SymKind::Ctor, "JFn", *q + ".JFn"), .args = {fn}}, made);
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
