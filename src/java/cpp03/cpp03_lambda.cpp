// java/cpp03/cpp03_lambda.cpp -- the C++03 back end's lambdas and method references (see cpp03.hpp). C++03 has no lambda: each one
// is a local class deriving from its functional interface (the runtime's Functional.h, Runnable, or the program's own interface),
// written just before the statement that makes it. What the lambda reads of the code around it is copied into the class's fields
// when it is made -- Java only lets a lambda capture what never changes after, and an array (a JArray) is shared, not copied, so
// `n[0]++` in the lambda is the caller's -- and `this`, when the body uses it, is held as `cbj_this`.

#include <algorithm>
#include <format>

#include "core/text.hpp"
#include "java/emit/ownership.hpp"
#include "java/cpp03/cpp03_internal.hpp"

namespace cb::java::cpp03 {

namespace ownership = cb::java::emit::ownership;
namespace typemap = cb::java::typemap;
using detail::class_type;

namespace {
namespace lambda_impl {

// java.util.function's interfaces: the method, its parameters and its result. A digit is that type argument (as C++ writes it);
// anything else is the C++ type itself.
struct SamRow {
    std::string_view java;
    std::string_view method;
    std::vector<std::string_view> params;
    std::string_view ret;
};
const std::vector<SamRow>& sam_rows() {
    static const std::vector<SamRow> kRows = {
        {"Function", "apply", {"0"}, "1"},           {"BiFunction", "apply", {"0", "1"}, "2"},
        {"UnaryOperator", "apply", {"0"}, "0"},      {"BinaryOperator", "apply", {"0", "0"}, "0"},
        {"Supplier", "get", {}, "0"},                {"Consumer", "accept", {"0"}, "void"},
        {"BiConsumer", "accept", {"0", "1"}, "void"}, {"Predicate", "test", {"0"}, "bool"},
        {"BiPredicate", "test", {"0", "1"}, "bool"},  {"IntFunction", "apply", {"int"}, "0"},
        {"ToIntFunction", "applyAsInt", {"0"}, "int"}, {"IntUnaryOperator", "applyAsInt", {"int"}, "int"},
        {"IntBinaryOperator", "applyAsInt", {"int", "int"}, "int"}, {"IntPredicate", "test", {"int"}, "bool"},
        {"IntSupplier", "getAsInt", {}, "int"},      {"IntConsumer", "accept", {"int"}, "void"},
        {"Runnable", "run", {}, "void"},
    };
    return kRows;
}

// A captured value is held by value: `const JavaString&` is a JavaString field.
std::string held(std::string_view ctype) { return detail::strip_const_ref(ctype); }

}  // namespace lambda_impl
}  // namespace

Writer::Sam Writer::sam_of(const ir::TypeP& type) const {
    const ir::ClassType* ct = class_type(type);
    if (ct == nullptr) throw Decline("lambda without a functional interface type");
    const std::string simple = type->simple();
    Sam out;
    for (const lambda_impl::SamRow& row : lambda_impl::sam_rows()) {
        if (row.java != simple) continue;
        const auto pick = [&](std::string_view p) -> std::string {
            if (p.size() != 1 || p[0] < '0' || p[0] > '9') return std::string(p);
            const std::size_t at = static_cast<std::size_t>(p[0] - '0');
            if (at >= ct->args.size()) throw Decline("raw functional interface " + simple);
            const jir::JType arg = jtype(ct->args[at]);
            std::string c = r_.cpp_type(arg, cb::java::types::Use::Element);
            if (r_.is_pointer(arg) && !c.ends_with('*')) c += '*';
            return c;
        };
        out.base = ctype(type);
        if (out.base.ends_with('*')) out.base.pop_back();
        out.method = std::string(row.method);
        for (const std::string_view p : row.params) out.params.push_back(pick(p));
        out.ret = pick(row.ret);
        return out;
    }
    // the program's own interface with one abstract method (its own or one it extends)
    const jir::JClass* pc = ctx_.parsed_class(simple);
    if (pc == nullptr || !pc->is_interface) throw Decline("not a functional interface: " + simple);
    if (!ct->args.empty()) throw Decline("generic functional interface " + simple);
    const jir::Method* only = nullptr;
    std::string only_owner;
    std::set<std::string, std::less<>> seen;
    std::vector<const jir::JClass*> todo = {pc};
    while (!todo.empty()) {
        const jir::JClass* c = todo.back();
        todo.pop_back();
        if (!seen.insert(c->name).second) continue;
        for (const jir::Method& m : c->methods) {
            if (m.is_static || !m.is_abstract || m.is_ctor) continue;
            if (only != nullptr && only->name != m.name) throw Decline("not a functional interface: " + simple);
            only = &m;
            only_owner = c->name;
        }
        for (const std::string& up : c->interfaces) {
            if (const jir::JClass* u = ctx_.parsed_class(up)) todo.push_back(u);
        }
        if (c->parent) {   // (an interface's `extends` is read as its parent)
            if (const jir::JClass* u = ctx_.parsed_class(*c->parent)) todo.push_back(u);
        }
    }
    if (only == nullptr) throw Decline("not a functional interface: " + simple);
    out.base = simple;
    out.method = r_.renamed_method(only_owner, only->name);
    for (const auto& [t, n] : split_params(ownership::params_str(*only, r_))) out.params.push_back(t);
    out.ret = ownership::return_cpp_type(*only, r_);
    return out;
}

Code Writer::local_class(std::string_view prefix, const std::string& base, const Captures& caps, const Lines& members) {
    const std::string cls = std::format("{}{}", prefix, ++lambdas_);
    Lines out;
    out.push_back(std::format("struct {} : public {} {{", cls, base));
    std::vector<std::string> ctor_params;
    std::vector<std::string> inits;
    for (const auto& [n, t] : caps.fields) {
        out.push_back(std::format("\t{} {};", t, n));
        ctor_params.push_back(std::format("{} {}_", t, n));
        inits.push_back(std::format("{}({}_)", n, n));
    }
    if (!caps.fields.empty()) out.push_back(std::format("\t{}({}) : {} {{}}", cls, detail::join_commas(ctor_params), detail::join_commas(inits)));
    out.insert(out.end(), members.begin(), members.end());
    out.push_back("};");
    pending_.insert(pending_.end(), out.begin(), out.end());
    return {std::format("new {}({})", cls, detail::join_commas(caps.values)), base + "*"};
}

Writer::Captures Writer::captures(const ir::Node* root, std::set<std::string, std::less<>> own, bool with_this) {
    std::vector<const ir::Node*> walked;
    detail::for_each_node(root, [&](const ir::Node* x) { walked.push_back(x); });
    for (const ir::Node* x : walked) {   // the names it declares itself: locals, and the parameters of lambdas and methods inside it
        if (const auto* lo = ir::get<ir::Local>(x); lo != nullptr && lo->sym) own.insert(name(lo->sym->name));
        if (const auto* p = ir::get<ir::Param>(x); p != nullptr && p->sym) own.insert(name(p->sym->name));
    }
    Captures out;
    for (const ir::Node* x : walked) {
        const auto* nm = ir::get<ir::Name>(x);
        if (nm == nullptr || !nm->sym) continue;
        const std::string n = name(nm->sym->name);
        if (own.contains(n)) continue;
        const auto it = vars.find(n);
        if (it == vars.end()) continue;   // (unknown here too: the body's own write declines it)
        if (alias.contains(n)) throw Decline("a local class capturing " + n + ", which is written as something else");
        own.insert(n);
        out.fields.emplace_back(n, lambda_impl::held(it->second));
        out.values.push_back(n);
    }
    if (with_this) {
        out.fields.emplace_back("cbj_this", cname_ + "*");
        out.values.push_back(self_);
    }
    return out;
}

Lines Writer::inner(const std::vector<std::pair<std::string, std::string>>& locals, const std::string& result, const std::string& self,
                    const std::function<void(Lines&)>& write) {
    auto saved_vars = vars;
    std::string saved_ret = ret;
    std::string saved_self = self_;
    const bool saved_owning = owning_;
    const bool saved_two_phase = two_phase;
    Lines saved_pending = std::move(pending_);
    const bool saved_order = order_;
    const auto saved_fin = fin_;
    const int saved_loops = loops_;
    const int saved_npe = npe_;
    const auto saved_cont = cont_next_;
    const auto saved_caught = caught_;
    caught_.clear();   // (the body runs where it is called, not inside these tries)
    pending_.clear();
    fin_.clear();
    loops_ = 0;
    npe_ = 0;
    cont_next_.reset();
    ++lambda_depth_;
    const auto restore = [&] {
        --lambda_depth_;
        vars = std::move(saved_vars);
        ret = std::move(saved_ret);
        self_ = std::move(saved_self);
        owning_ = saved_owning;
        two_phase = saved_two_phase;
        pending_ = std::move(saved_pending);
        order_ = saved_order;
        fin_ = saved_fin;
        loops_ = saved_loops;
        npe_ = saved_npe;
        cont_next_ = saved_cont;
        caught_ = saved_caught;
    };
    Lines body;
    try {
        for (const auto& [n, t] : locals) vars[n] = t;
        ret = result;
        self_ = self;
        owning_ = false;
        two_phase = false;
        write(body);
    } catch (...) {
        restore();
        throw;
    }
    restore();
    return body;
}

namespace {
namespace lambda_impl {

// A function-interface method's lines: its signature, its statements, its end.
Lines method_lines(const std::string& ret, const std::string& method, const std::vector<std::string>& types,
                   const std::vector<std::string>& params, const Lines& body) {
    std::vector<std::string> sig;
    for (std::size_t i = 0; i < params.size(); ++i) sig.push_back(types[i] + " " + params[i]);
    Lines out = {std::format("\t{} {}({}) {{", ret, method, detail::join_commas(sig))};
    out.insert(out.end(), body.begin(), body.end());
    out.push_back("\t}");
    return out;
}

// Whether a tree uses the object it is in: `this`, `super`, or a call of one of its methods with no receiver.
bool uses_this(const ir::Node* root) {
    return detail::any_node(root, [](const ir::Node* x) {
        if (ir::is<ir::This>(x) || ir::is<ir::Super>(x)) return true;
        const auto* call = ir::get<ir::Call>(x);
        return call != nullptr && call->target == nullptr && call->sym && !call->sym->is_static;
    });
}

}  // namespace lambda_impl
}  // namespace

Code Writer::write_lambda(const ir::Node& e, const ir::Lambda& k) {
    if (stmt_depth_ == 0) throw Decline("a lambda outside a statement");
    const Sam sam = sam_of(e.type);
    if (k.params.size() != sam.params.size()) throw Decline("a lambda of another arity than its interface");
    std::vector<std::string> params;
    std::set<std::string, std::less<>> own;
    for (const ir::Node* p : k.params) {
        const auto* param = ir::get<ir::Param>(p);
        if (param == nullptr) throw Decline("a lambda parameter that is no Param");
        params.push_back(name(detail::need_sym(param->sym, "lambda parameter").name));
        own.insert(params.back());
    }
    const bool with_this = lambda_impl::uses_this(k.body);
    const Captures caps = captures(k.body, own, with_this);
    std::vector<std::pair<std::string, std::string>> locals = caps.fields;
    for (std::size_t i = 0; i < params.size(); ++i) locals.emplace_back(params[i], sam.params[i]);
    const Lines body = inner(locals, sam.ret, with_this ? "cbj_this" : self_, [&](Lines& out) {
        if (ir::is<ir::Block>(k.body)) {
            stmts(detail::block_stmts(k.body), out, "\t\t");
            return;
        }
        order_ = true;
        const Code c = expr(k.body);
        for (const std::string& d : pending_) out.push_back("\t\t" + d);
        pending_.clear();
        if (sam.ret == "void") out.push_back("\t\t" + c.code + ";");
        else out.push_back("\t\treturn " + unbox(coerce(c.code, sam.ret), c.ctype, sam.ret) + ";");
    });
    return local_class("cbjLambda", sam.base, caps, lambda_impl::method_lines(sam.ret, sam.method, sam.params, params, body));
}

Code Writer::write_method_ref(const ir::Node& e, const ir::MethodRef& r) {
    if (stmt_depth_ == 0) throw Decline("a method reference outside a statement");
    const Sam sam = sam_of(e.type);
    if (!r.sym || r.sym->kind != ir::SymKind::Method) throw Decline("a constructor reference");
    const ir::Sym& m = *r.sym;
    const bool on_type = r.target == nullptr || ir::is<ir::TypeName>(r.target);
    const bool unbound = on_type && !m.is_static;   // String::length: the first argument is the receiver
    if (sam.params.size() != m.params.size() + (unbound ? 1 : 0)) throw Decline("a method reference of another arity than its interface");

    std::vector<std::string> params;
    for (std::size_t i = 0; i < sam.params.size(); ++i) params.push_back(std::format("cbj_a{}", i));
    Captures caps;
    ir::Node* target = nullptr;
    if (!on_type) {   // m::shift: the receiver as it is now, held
        if (ir::is<ir::This>(r.target)) {
            caps.fields.emplace_back("cbj_this", cname_ + "*");
            caps.values.push_back(self_);
            target = ir::make(synthetic_, ir::This{}, ir::class_type(cname_));
        } else {
            const Code recv = expr(r.target);
            caps.fields.emplace_back("cbj_recv", lambda_impl::held(recv.ctype));
            caps.values.push_back(recv.code);
            target = ir::make(synthetic_, ir::Name{ir::make_sym(ir::SymKind::Local, "cbj_recv")}, r.target->type);
        }
    } else if (unbound) {
        target = ir::make(synthetic_, ir::Name{ir::make_sym(ir::SymKind::Param, params[0])}, ir::class_type(m.owner.value_or("Object")));
    } else {
        target = const_cast<ir::Node*>(r.target);
    }
    ir::Call call;
    call.target = target;
    call.sym = r.sym;
    for (std::size_t i = unbound ? 1 : 0; i < params.size(); ++i) {
        const ir::TypeP pt = m.params[i - (unbound ? 1 : 0)];
        call.args.push_back(ir::make(synthetic_, ir::Name{ir::make_sym(ir::SymKind::Param, params[i])}, pt));
    }
    const ir::Node* node = ir::make(synthetic_, std::move(call), m.ret);
    std::vector<std::pair<std::string, std::string>> locals = caps.fields;
    for (std::size_t i = 0; i < params.size(); ++i) locals.emplace_back(params[i], sam.params[i]);
    const bool with_this = !caps.fields.empty() && caps.fields.front().first == "cbj_this";
    const Lines body = inner(locals, sam.ret, with_this ? "cbj_this" : self_, [&](Lines& out) {
        const Code c = expr(node);
        for (const std::string& d : pending_) out.push_back("\t\t" + d);
        pending_.clear();
        if (sam.ret == "void") out.push_back("\t\t" + c.code + ";");
        else out.push_back("\t\treturn " + unbox(coerce(c.code, sam.ret), c.ctype, sam.ret) + ";");
    });
    return local_class("cbjLambda", sam.base, caps, lambda_impl::method_lines(sam.ret, sam.method, sam.params, params, body));
}

void Writer::write_local_class(const ir::LocalClass& lc, Lines& out, std::string_view ind) {
    const auto* decl = ir::get<ir::ClassDecl>(lc.decl);
    if (decl == nullptr || !decl->name || decl->name->empty()) throw Decline("a local class without a name");
    const std::string cls = *decl->name;
    if ((decl->extends && decl->extends->simple() != "Object") || !decl->implements.empty()) throw Decline("a local class that extends");
    if (ctx_.parsed_class(cls) != nullptr) throw Decline("a local class named as a class of the program");
    if (!captures(lc.decl, {}, false).fields.empty()) throw Decline("a local class using the method's locals");
    local_classes_.insert(cls);   // (before its methods: they may make one)
    Lines members;
    for (const ir::Node* member : decl->members) {
        const auto* md = ir::get<ir::MethodDecl>(member);
        if (md == nullptr) throw Decline("a local class with a field or an initialiser");
        if (md->kind && *md->kind == "ctor") {   // only the constructor javac makes for it
            if (!md->params.empty() || std::ranges::find(md->mods, "IMPLICIT") == md->mods.end()) throw Decline("a local class with a constructor");
            continue;
        }
        if (!md->kind || *md->kind != "method" || !md->sym || md->sym->is_static) throw Decline("a local class member of that kind");
        const std::string result = ctype(md->sym->ret, cb::java::types::Use::Return);
        std::vector<std::pair<std::string, std::string>> locals;
        std::vector<std::string> sig;
        for (const ir::Node* p : md->params) {
            const auto* param = ir::get<ir::Param>(p);
            if (param == nullptr || !param->sym) throw Decline("a local class parameter that is no Param");
            const std::string pn = name(param->sym->name);
            const std::string pt = ctype(param->sym->type, cb::java::types::Use::Param);
            locals.emplace_back(pn, pt);
            sig.push_back(pt + " " + pn);
        }
        const std::string saved_cname = cname_;
        cname_ = cls;
        Lines body;
        try {
            body = inner(locals, result, "this", [&](Lines& o) { stmts(detail::block_stmts(detail::single(md->body)), o, "\t\t"); });
        } catch (...) {
            cname_ = saved_cname;
            throw;
        }
        cname_ = saved_cname;
        members.push_back(std::format("\t{} {}({}) {{", result, name(md->sym->name), detail::join_commas(sig)));
        members.insert(members.end(), body.begin(), body.end());
        members.push_back("\t}");
    }
    out.push_back(std::string(ind) + "struct " + cls + " {");
    for (const std::string& m : members) out.push_back(std::string(ind) + m);
    out.push_back(std::string(ind) + "};");
}

Code Writer::write_anonymous(const ir::Node& e, const ir::New& n) {
    if (stmt_depth_ == 0) throw Decline("an anonymous class outside a statement");
    if (n.outer != nullptr) throw Decline("an anonymous class of an inner class");
    if (!unmarked(n.args).empty()) throw Decline("an anonymous class with constructor arguments");
    const auto* decl = ir::get<ir::ClassDecl>(n.body);
    if (decl == nullptr) throw Decline("an anonymous class without a body");
    // what it extends or implements is on its body (the `new` has the anonymous type); the program's own generic is erased
    const ir::TypeP base_type = decl->extends ? decl->extends : e.type;
    const ir::ClassType* bt = class_type(base_type);
    if (bt == nullptr || bt->name.empty()) throw Decline("an anonymous class of an unnamed type");
    if (!bt->args.empty() && !ctx_.is_game(bt->name)) throw Decline("an anonymous class of the library's generic " + base_type->simple());
    const std::string base = base_type->simple();
    if (!ctx_.is_game(bt->name) && !typemap::functional_types().contains(base) && base != "Runnable")
        throw Decline("an anonymous class of the library's " + base);
    // what it uses of the enclosing object: Outer.this is not written
    if (detail::any_node(n.body, [](const ir::Node* x) { const auto* t = ir::get<ir::This>(x); return t != nullptr && t->qualifier; }))
        throw Decline("an anonymous class using its enclosing object");
    const Captures caps = captures(n.body, {}, false);
    Lines members;
    for (const ir::Node* member : decl->members) {
        const auto* md = ir::get<ir::MethodDecl>(member);
        if (md == nullptr) throw Decline("an anonymous class with a field or an initialiser");
        if (md->kind && *md->kind == "ctor") {   // the constructor javac makes for it: super(...) and nothing else
            const ir::Node* cb = detail::single(md->body);
            if (cb != nullptr && std::ranges::all_of(detail::block_stmts(cb), [](const ir::Node* x) { return ir::is<ir::CtorCall>(x); })) continue;
            throw Decline("an anonymous class with a constructor body");
        }
        if (!md->kind || *md->kind != "method" || !md->sym) throw Decline("an anonymous class member of kind " + md->kind.value_or("?"));
        // the signature as the class it overrides declares it, so the override matches
        const jir::Method* over = ctx_.parsed_method(base, md->sym->name, md->sym->params);
        if (over == nullptr) throw Decline("an anonymous class method " + md->sym->name + " that overrides nothing");
        const std::string result = ownership::return_cpp_type(*over, r_);
        const auto declared = split_params(ownership::params_str(*over, r_));
        if (declared.size() != md->params.size()) throw Decline("an anonymous class method of another arity");
        std::vector<std::pair<std::string, std::string>> locals = caps.fields;
        std::vector<std::string> sig;
        for (std::size_t i = 0; i < md->params.size(); ++i) {
            const auto* param = ir::get<ir::Param>(md->params[i]);
            if (param == nullptr || !param->sym) throw Decline("an anonymous class parameter that is no Param");
            const std::string pn = name(param->sym->name);
            locals.emplace_back(pn, declared[i].first);
            sig.push_back(declared[i].first + " " + pn);
        }
        const std::string saved_cname = cname_;
        cname_ = base;   // `this` there is the anonymous object: a `base`
        Lines body;
        try {
            body = inner(locals, result, "this", [&](Lines& out) { stmts(detail::block_stmts(detail::single(md->body)), out, "\t\t"); });
        } catch (...) {
            cname_ = saved_cname;
            throw;
        }
        cname_ = saved_cname;
        members.push_back(std::format("\t{} {}({}) {{", result, r_.renamed_method(base, md->sym->name), detail::join_commas(sig)));
        members.insert(members.end(), body.begin(), body.end());
        members.push_back("\t}");
    }
    return local_class("cbjAnon", base, caps, members);
}

}  // namespace cb::java::cpp03
