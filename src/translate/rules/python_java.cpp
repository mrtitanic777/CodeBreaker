// translate/rules/python_java.cpp -- the rule set python of the Java-shaped back ends (see the header).
#include "translate/rules/python_java.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace cb::translate::rules::python_java {

namespace {

using ir::Node;
using ir::SymP;
using ir::TypeP;

struct Declined {
    std::string why;
};

[[noreturn]] void decline(std::string why) { throw Declined{std::move(why)}; }

const std::string* class_of(const TypeP& t) {
    const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr;
    return c != nullptr ? &c->name : nullptr;
}

TypeP string_type() {
    static const TypeP t = ir::class_type("java.lang.String");
    return t;
}
TypeP long_type() {
    static const TypeP t = ir::prim_type(ir::Prim::I64);
    return t;
}
TypeP object_type() {
    static const TypeP t = ir::class_type("java.lang.Object");
    return t;
}

bool is_py(const TypeP& t, std::string_view name) {
    const std::string* q = class_of(t);
    return q != nullptr && *q == name;
}
bool is_str(const TypeP& t) { return is_py(t, "py.str") || is_py(t, "java.lang.String"); }
bool is_list(const TypeP& t) { return is_py(t, "py.list") || is_py(t, "java.util.List"); }
bool is_kind(const TypeP& t, ir::Prim p) {
    const auto* x = t ? std::get_if<ir::PrimType>(&t->body) : nullptr;
    return x != nullptr && x->prim == p;
}

TypeP boxed(ir::Prim p) {
    switch (p) {
        case ir::Prim::I64: return ir::class_type("java.lang.Long");
        case ir::Prim::Bool: return ir::class_type("java.lang.Boolean");
        default: decline("a box of " + std::string(ir::to_text(p)));
    }
}

class Pass {
public:
    Pass(Arena& arena, std::span<Node* const> units) : arena_(arena), input_(units) {}

    Result run() {
        Result result;
        for (Node* unit : input_) {
            const auto* u = ir::get<ir::Unit>(unit);
            if (u == nullptr || u->lang != "python") {
                result.units.push_back(unit);
                continue;
            }
            for (Node* t : u->types) {
                const auto* c = ir::get<ir::ClassDecl>(t);
                if (c == nullptr || c->kind.value_or("") != "module") {
                    where_ = c != nullptr ? c->name.value_or("?") : "(unit)";
                    note(c != nullptr ? "a " + c->kind.value_or("class") + " (classes are not carried)" : "a member that is not a module");
                    continue;
                }
                module_ = c->name.value_or("m");
                result.module = module_;
                prepare(*c);
            }
            Node* lowered = lower_unit(*u);
            result.units.push_back(lowered);
            result.runs = runs_;
            Node* harness = harness_unit();
            if (harness != nullptr) result.units.push_back(harness);
        }
        result.declined = std::move(declined_);
        return result;
    }

private:
    Arena& arena_;
    std::span<Node* const> input_;
    std::vector<std::string> declined_, runs_;
    std::string where_, module_;
    std::map<std::string, std::vector<TypeP>> params_;   // a function's parameter types, Java's
    std::map<std::string, TypeP> returns_;                // ... and its result
    int next_ = 0;

    void note(const std::string& why) { declined_.push_back(where_ + ": " + why); }

    // ---- makers
    Node* mk(Node* like, const TypeP& type, auto kind) { return ir::make(arena_, std::move(kind), type, like != nullptr ? like->line : 0, like != nullptr ? like->col : 0); }
    Node* str_lit(Node* like, const std::string& s) { return mk(like, string_type(), ir::Lit{.value = s}); }
    Node* int_lit(Node* like, std::int64_t v) { return mk(like, ir::i32_type(), ir::Lit{.value = v}); }
    Node* type_name(Node* like, const std::string& q) { return mk(like, ir::class_type(q), ir::TypeName{}); }

    SymP msym(ir::SymKind kind, const std::string& name, const std::string& owner, bool is_static, std::vector<TypeP> params, TypeP ret) {
        SymP s = ir::make_sym(kind, name, owner, is_static);
        s->params = std::move(params);
        s->ret = std::move(ret);
        return s;
    }

    Node* jcall(Node* like, Node* target, const std::string& owner, const std::string& name, bool is_static, std::vector<Node*> args, TypeP ret, std::vector<TypeP> params, TypeP sym_ret = {}) {
        ir::Call call;
        call.target = is_static ? type_name(like, owner) : target;
        call.sym = msym(ir::SymKind::Method, name, owner, is_static, std::move(params), sym_ret ? sym_ret : ret);   // (a generic read: the symbol says Object, the node what javac typed it)
        call.args = std::move(args);
        return mk(like, std::move(ret), std::move(call));
    }

    Node* to_long(Node* like, Node* x) { return mk(like, long_type(), ir::Cast{.x = x}); }
    Node* to_int(Node* like, Node* x) { return mk(like, ir::i32_type(), ir::Cast{.x = x}); }

    // ---- types
    TypeP mt(const TypeP& t, bool box = false) {
        if (!t) return t;
        const ir::Type::Body& body = t->body;
        if (const auto* p = std::get_if<ir::PrimType>(&body)) {
            if (p->prim == ir::Prim::I64 || p->prim == ir::Prim::Bool) return box ? boxed(p->prim) : t;
            if (p->prim == ir::Prim::F64 || p->prim == ir::Prim::F32) decline("a float (its text differs between Python and Java)");
            if (p->prim == ir::Prim::I32 && !box) return t;
            decline("the type " + ir::to_text(*t));
        }
        if (std::holds_alternative<ir::VoidType>(body) || std::holds_alternative<ir::NullType>(body)) return t;
        if (const auto* c = std::get_if<ir::ClassType>(&body)) {
            if (c->name == "py.str" || c->name == "java.lang.String") return string_type();
            if (c->name == "py.list" || c->name == "java.util.List") {
                if (c->args.size() != 1) decline("a list of no known element type");
                return ir::class_type("java.util.List", {mt(c->args[0], true)});
            }
            if (c->name.starts_with("java.lang.")) return t;
            decline("the type " + c->name + " (only int, bool, str and lists of them are carried)");
        }
        decline("the type " + ir::to_text(*t));
    }

    // ---- the module
    void prepare(const ir::ClassDecl& c) {
        for (const Node* m : c.members) {
            const auto* d = ir::get<ir::MethodDecl>(m);
            if (d == nullptr || !d->name) continue;
            where_ = *d->name;
            try {
                std::vector<TypeP> params;
                for (const Node* p : d->params) params.push_back(mt(ir::get<ir::Param>(p)->type));
                params_[*d->name] = params;
                returns_[*d->name] = mt(d->ret);
            } catch (const Declined&) {
            }
        }
    }

    Node* lower_unit(const ir::Unit& u) {
        ir::Unit out;
        out.path = module_;
        out.package = "";
        out.lang = "java";
        for (Node* t : u.types) {
            const auto* c = ir::get<ir::ClassDecl>(t);
            if (c == nullptr || c->kind.value_or("") != "module") continue;
            ir::ClassDecl cls;
            cls.name = module_;
            cls.qname = module_;
            cls.kind = "class";
            cls.mods = {"public", "final"};
            for (Node* m : c->members) {
                const auto* d = ir::get<ir::MethodDecl>(m);
                if (d == nullptr) {
                    where_ = module_;
                    note(std::string("a module member of kind ") + std::string(ir::kind_name(*m)) + " (module variables are not carried)");
                    continue;
                }
                where_ = d->name.value_or("?");
                try {
                    cls.members.push_back(lower_function(m, *d));
                } catch (const Declined& e) {
                    note(e.why);
                }
            }
            out.types.push_back(mk(t, TypeP(), std::move(cls)));
        }
        return mk(nullptr, TypeP(), std::move(out));
    }

    Node* lower_function(Node* n, const ir::MethodDecl& d) {
        const std::string name = d.name.value_or("?");
        if (std::find(d.mods.begin(), d.mods.end(), "iterator") != d.mods.end() || std::find(d.mods.begin(), d.mods.end(), "async") != d.mods.end()) decline("a generator or an async function");
        ir::MethodDecl out;
        out.kind = "method";
        out.name = name;
        out.mods = {"public", "static"};
        out.ret = mt(d.ret);
        std::vector<TypeP> ptypes;
        for (const Node* p : d.params) {
            const auto* pd = ir::get<ir::Param>(p);
            SymP sym = std::make_shared<ir::Sym>(*pd->sym);
            sym->type = mt(pd->type);
            ptypes.push_back(sym->type);
            out.params.push_back(mk(n, TypeP(), ir::Param{.sym = sym, .type = sym->type}));
        }
        out.sym = msym(ir::SymKind::Method, name, module_, true, ptypes, out.ret);
        std::vector<Node*> body;
        for (Node* s : ir::statements(d.body)) body.push_back(rx(s));
        out.body = mk(n, TypeP(), ir::Block{.stmts = std::move(body)});
        if (name.starts_with("run_") && d.params.empty()) {
            const TypeP r = out.ret;
            const bool ok = is_kind(r, ir::Prim::I64) || is_kind(r, ir::Prim::Bool) || is_str(r) ||
                            (is_list(r) && (is_py(std::get<ir::ClassType>(r->body).args[0], "java.lang.Long") || is_py(std::get<ir::ClassType>(r->body).args[0], "java.lang.String")));
            if (!ok) decline("an answer that is not an int, a bool, text or a list of ints or text");
            runs_.push_back(name);
        }
        return mk(n, TypeP(), std::move(out));
    }

    // ---- statements and expressions
    Node* rx(Node* n) {
        if (n == nullptr) return n;
        if (const auto* c = ir::get<ir::Call>(n)) return call(n, *c);
        if (const auto* ix = ir::get<ir::Index>(n)) return index(n, *ix);
        if (const auto* b = ir::get<ir::Binary>(n)) {
            Node* left = rx(b->left);
            Node* right = rx(b->right);
            if (b->op == "/" && !(is_kind(left->type, ir::Prim::I64) && is_kind(right->type, ir::Prim::I64))) decline("true division (a float)");   // (an int quotient the front end proved non-negative is Java's own)
            if (b->op == "**") decline("the power operator");
            if ((b->op == "==" || b->op == "!=") && is_str(left->type) && is_str(right->type)) {
                Node* eq = jcall(n, nullptr, "java.util.Objects", "equals", true, {left, right}, ir::bool_type(), {object_type(), object_type()});
                return b->op == "==" ? eq : mk(n, ir::bool_type(), ir::Unary{.op = "!", .x = eq});
            }
            ir::Binary out;
            out.op = b->op;
            out.left = left;
            out.right = right;
            return mk(n, mt(n->type), std::move(out));
        }
        if (const auto* l = ir::get<ir::Lit>(n)) {
            if (std::holds_alternative<double>(l->value)) decline("a float literal");
            return mk(n, mt(n->type), ir::Lit{.value = l->value});
        }
        // the children first
        ir::visit(*n, [this](auto& k) { k.each_child([this](Node*& child) { child = rx(child); }); });
        if (n->type) n->type = mt(n->type);
        return rewrite(n);
    }

    Node* rewrite(Node* n) {
        return ir::visit(*n, [&](auto& k) -> Node* { return rewrite_kind(n, k); });
    }

    template <class T, class... Ts> static constexpr bool kOneOf = (std::is_same_v<T, Ts> || ...);

    template <class K> Node* rewrite_kind(Node* n, K&) {
        using T = std::remove_cv_t<K>;
        if constexpr (kOneOf<T, ir::Block, ir::ExprStmt, ir::If, ir::While, ir::DoWhile, ir::For, ir::Break, ir::Continue, ir::Return, ir::Empty, ir::Paren, ir::Cond, ir::Concat,
                                ir::Unary>) {
            return n;
        } else {
            decline(std::string("a ") + std::string(T::kName) + " node");
        }
    }
    Node* rewrite_kind(Node* n, ir::Name& k) {
        SymP sym = std::make_shared<ir::Sym>(*k.sym);
        sym->type = mt(sym->type);
        k.sym = sym;
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Local& k) {
        k.type = mt(k.type);
        SymP sym = std::make_shared<ir::Sym>(*k.sym);
        sym->type = k.type;
        k.sym = sym;
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Assign& k) {
        if (k.op && *k.op == "/") decline("true division");
        return n;
    }
    Node* rewrite_kind(Node* n, ir::ForEach& k) {
        if (!is_list(k.iterable->type)) decline("a for over something other than a list or range");
        return n;
    }
    Node* rewrite_kind(Node*, ir::Unsupported& k) { decline(k.raw.value_or("a construct the front end does not read")); }

    Node* index(Node* n, const ir::Index& ix) {
        Node* arr = rx(ix.arr);
        const std::vector<Node*> idx = ir::statements(ix.index);
        if (idx.size() != 1) decline("a slice or an index of several arguments");
        if (!is_list(arr->type)) decline("an index of something other than a list");
        if (const auto* u = ir::get<ir::Unary>(idx[0]); u != nullptr && u->op == "-") decline("a negative list index (Python counts from the end)");
        Node* i = rx(idx[0]);
        const TypeP elem = std::get<ir::ClassType>(arr->type->body).args[0];
        return jcall(n, arr, "java.util.List", "get", false, {to_int(n, i)}, elem, {ir::i32_type()}, object_type());
    }

    Node* call(Node* n, const ir::Call& c) {
        if (!c.sym) decline("a call through a value");
        const std::string name = c.sym->name;
        const std::string owner = c.sym->owner.value_or("");
        std::vector<Node*> args;
        for (Node* a : c.args) args.push_back(rx(a));
        Node* target = c.target != nullptr ? rx(c.target) : nullptr;
        if (owner != "py") {   // a function of the module
            const auto it = params_.find(name);
            if (it == params_.end()) decline("a call of " + name + " (not a function of the module)");
            return jcall(n, nullptr, module_, name, true, std::move(args), returns_[name], it->second);
        }
        if ((name == "floordiv" || name == "mod") && args.size() == 2)
            return jcall(n, nullptr, "java.lang.Math", name == "floordiv" ? "floorDiv" : "floorMod", true, std::move(args), long_type(), {long_type(), long_type()});
        if (name == "builtins.len" && args.size() == 1) {
            if (is_str(args[0]->type)) return to_long(n, jcall(n, args[0], "java.lang.String", "length", false, {}, ir::i32_type(), {}));
            if (is_list(args[0]->type)) return to_long(n, jcall(n, args[0], "java.util.List", "size", false, {}, ir::i32_type(), {}));
            decline("len of something other than a string or a list");
        }
        if (name == "builtins.str" && args.size() == 1) {
            if (!is_kind(args[0]->type, ir::Prim::I64)) decline("str of something other than an int");
            return jcall(n, nullptr, "java.lang.String", "valueOf", true, {args[0]}, string_type(), {long_type()});
        }
        if (name == "builtins.abs" && args.size() == 1 && is_kind(args[0]->type, ir::Prim::I64))
            return jcall(n, nullptr, "java.lang.Math", "abs", true, std::move(args), long_type(), {long_type()});
        if ((name == "builtins.min" || name == "builtins.max") && args.size() == 2 && is_kind(args[0]->type, ir::Prim::I64))
            return jcall(n, nullptr, "java.lang.Math", name == "builtins.min" ? "min" : "max", true, std::move(args), long_type(), {long_type(), long_type()});
        if ((name == "str.upper" || name == "str.lower") && target != nullptr && args.empty())
            return jcall(n, target, "java.lang.String", name == "str.upper" ? "toUpperCase" : "toLowerCase", false, {}, string_type(), {});
        if (name == "list" && args.empty() && target == nullptr) {
            const TypeP list = mt(n->type);
            ir::New made;
            made.sym = msym(ir::SymKind::Ctor, "<init>", "java.util.ArrayList", false, {}, ir::void_type());
            return mk(n, ir::class_type("java.util.ArrayList", std::get<ir::ClassType>(list->body).args), std::move(made));
        }
        if (name == "list.append" && target != nullptr && args.size() == 1)
            return jcall(n, target, "java.util.List", "add", false, std::move(args), ir::bool_type(), {object_type()});
        decline("the library function " + name + " with " + std::to_string(args.size()) + " argument(s)");
    }

    // ---- the harness: PyRun.main prints each answer as a line of JSON
    Node* harness_unit() {
        if (runs_.empty()) return nullptr;
        ir::Unit unit;
        unit.path = "PyRun";
        unit.package = "";
        unit.lang = "java";
        ir::ClassDecl cls;
        cls.name = "PyRun";
        cls.qname = "PyRun";
        cls.kind = "class";
        cls.mods = {"public", "final"};
        cls.members.push_back(json_list_helper(true));
        cls.members.push_back(json_list_helper(false));
        cls.members.push_back(json_string_helper());
        std::vector<Node*> body;
        for (const std::string& r : runs_) body.push_back(run_statement(r));
        const TypeP args_type = ir::array_of(string_type());
        SymP args = ir::make_sym(ir::SymKind::Param, "args", "PyRun.main", false, args_type);
        ir::MethodDecl main;
        main.kind = "method";
        main.name = "main";
        main.mods = {"public", "static"};
        main.ret = ir::void_type();
        main.params.push_back(mk(nullptr, TypeP(), ir::Param{.sym = args, .type = args_type}));
        main.sym = msym(ir::SymKind::Method, "main", "PyRun", true, {args_type}, ir::void_type());
        main.body = mk(nullptr, TypeP(), ir::Block{.stmts = std::move(body)});
        cls.members.push_back(mk(nullptr, TypeP(), std::move(main)));
        unit.types.push_back(mk(nullptr, TypeP(), std::move(cls)));
        return mk(nullptr, TypeP(), std::move(unit));
    }

    Node* println(Node* like, Node* text) {
        ir::Select out;
        out.obj = type_name(like, "java.lang.System");
        out.sym = ir::make_sym(ir::SymKind::Field, "out", "java.lang.System", true, ir::class_type("java.io.PrintStream"));
        Node* stream = mk(like, ir::class_type("java.io.PrintStream"), std::move(out));
        return mk(like, TypeP(), ir::ExprStmt{.expr = jcall(like, stream, "java.io.PrintStream", "println", false, {text}, ir::void_type(), {string_type()})});
    }

    // the call `PyRun.<helper>(arg)`, text
    Node* helper(Node* like, const std::string& name, Node* arg, const TypeP& param) { return jcall(like, nullptr, "PyRun", name, true, {arg}, string_type(), {param}); }

    Node* run_statement(const std::string& r) {
        const TypeP type = returns_.at(r);
        Node* value = jcall(nullptr, nullptr, module_, r, true, {}, type, {});
        Node* text;
        if (is_kind(type, ir::Prim::I64)) {
            text = mk(nullptr, string_type(), ir::Concat{.parts = {str_lit(nullptr, ""), value}});
        } else if (is_kind(type, ir::Prim::Bool)) {
            text = mk(nullptr, string_type(), ir::Cond{.cond = value, .then = str_lit(nullptr, "true"), .orelse = str_lit(nullptr, "false")});
        } else if (is_str(type)) {
            text = helper(nullptr, "jstr", value, string_type());
        } else {
            const bool ints = is_py(std::get<ir::ClassType>(type->body).args[0], "java.lang.Long");
            text = helper(nullptr, ints ? "jints" : "jstrs", value, type);
        }
        Node* attempt = mk(nullptr, TypeP(), ir::Block{.stmts = {println(nullptr, text)}});
        const auto error = [&](const char* java_type, const char* py_name) {
            SymP e = ir::make_sym(ir::SymKind::Local, "e" + std::to_string(next_++), "PyRun.main", false, ir::class_type(java_type));
            return mk(nullptr, TypeP(), ir::Catch{.sym = e, .types = {ir::class_type(java_type)},
                                                  .body = mk(nullptr, TypeP(), ir::Block{.stmts = {println(nullptr, str_lit(nullptr, std::string("{\"error\": \"") + py_name + "\"}"))}})});
        };
        ir::Try t;
        t.body = attempt;
        t.catches = {error("java.lang.ArithmeticException", "ZeroDivisionError"), error("java.lang.IndexOutOfBoundsException", "IndexError")};
        return mk(nullptr, TypeP(), std::move(t));
    }

    // static String jstr(String s): the text as a JSON string
    Node* json_string_helper() {
        SymP s = ir::make_sym(ir::SymKind::Param, "s", "PyRun.jstr", false, string_type());
        const auto name = [&] { return mk(nullptr, string_type(), ir::Name{.sym = s}); };
        const auto replace = [&](Node* on, const char* from, const char* to) {
            return jcall(nullptr, on, "java.lang.String", "replace", false, {str_lit(nullptr, from), str_lit(nullptr, to)}, string_type(),
                         {ir::class_type("java.lang.CharSequence"), ir::class_type("java.lang.CharSequence")});
        };
        Node* escaped = replace(replace(replace(name(), "\\", "\\\\"), "\"", "\\\""), "\n", "\\n");
        Node* quoted = mk(nullptr, string_type(), ir::Concat{.parts = {str_lit(nullptr, "\""), escaped, str_lit(nullptr, "\"")}});
        ir::MethodDecl d;
        d.kind = "method";
        d.name = "jstr";
        d.mods = {"static"};
        d.ret = string_type();
        d.params = {mk(nullptr, TypeP(), ir::Param{.sym = s, .type = string_type()})};
        d.sym = msym(ir::SymKind::Method, "jstr", "PyRun", true, {string_type()}, string_type());
        d.body = mk(nullptr, TypeP(), ir::Block{.stmts = {mk(nullptr, TypeP(), ir::Return{.expr = quoted})}});
        return mk(nullptr, TypeP(), std::move(d));
    }

    // static String jints(List<Long> xs) / jstrs(List<String> xs): "[a, b]" by a StringBuilder
    Node* json_list_helper(bool ints) {
        const TypeP elem = ints ? ir::class_type("java.lang.Long") : string_type();
        const TypeP list = ir::class_type("java.util.List", {elem});
        const TypeP sb_type = ir::class_type("java.lang.StringBuilder");
        const std::string fn = ints ? "jints" : "jstrs";
        const std::string scope = "PyRun." + fn;
        SymP xs = ir::make_sym(ir::SymKind::Param, "xs", scope, false, list);
        SymP sb = ir::make_sym(ir::SymKind::Local, "sb", scope, false, sb_type);
        SymP i = ir::make_sym(ir::SymKind::Local, "i", scope, false, ir::i32_type());
        const auto name = [&](const SymP& s) { return mk(nullptr, s->type, ir::Name{.sym = s}); };
        const auto append = [&](Node* x, const TypeP& param) {
            return mk(nullptr, TypeP(), ir::ExprStmt{.expr = jcall(nullptr, name(sb), "java.lang.StringBuilder", "append", false, {x}, sb_type, {param})});
        };
        ir::New made;
        made.sym = msym(ir::SymKind::Ctor, "<init>", "java.lang.StringBuilder", false, {}, ir::void_type());
        Node* decl = mk(nullptr, TypeP(), ir::Local{.sym = sb, .type = sb_type, .init = mk(nullptr, sb_type, std::move(made))});
        Node* open = append(str_lit(nullptr, "["), string_type());
        Node* init = mk(nullptr, TypeP(), ir::Local{.sym = i, .type = ir::i32_type(), .init = int_lit(nullptr, 0)});
        Node* size = jcall(nullptr, name(xs), "java.util.List", "size", false, {}, ir::i32_type(), {});
        Node* cond = mk(nullptr, ir::bool_type(), ir::Binary{.op = "<", .left = name(i), .right = size});
        Node* step = mk(nullptr, ir::i32_type(), ir::Unary{.op = "++", .x = name(i), .postfix = true});
        Node* comma = mk(nullptr, TypeP(),
                         ir::If{.cond = mk(nullptr, ir::bool_type(), ir::Binary{.op = ">", .left = name(i), .right = int_lit(nullptr, 0)}),
                                .then = append(str_lit(nullptr, ", "), string_type())});
        Node* item = jcall(nullptr, name(xs), "java.util.List", "get", false, {name(i)}, elem, {ir::i32_type()}, object_type());
        Node* add;
        if (ints) {
            SymP v = ir::make_sym(ir::SymKind::Local, "v", scope, false, long_type());
            Node* local = mk(nullptr, TypeP(), ir::Local{.sym = v, .type = long_type(), .init = item});
            Node* put = append(mk(nullptr, long_type(), ir::Name{.sym = v}), long_type());
            add = mk(nullptr, TypeP(), ir::Block{.stmts = {local, put}});
        } else {
            add = append(helper(nullptr, "jstr", item, string_type()), string_type());
        }
        Node* loop = mk(nullptr, TypeP(), ir::For{.init = {init}, .cond = cond, .update = {step}, .body = mk(nullptr, TypeP(), ir::Block{.stmts = {comma, add}})});
        Node* close = append(str_lit(nullptr, "]"), string_type());
        Node* result = jcall(nullptr, name(sb), "java.lang.StringBuilder", "toString", false, {}, string_type(), {});
        ir::MethodDecl d;
        d.kind = "method";
        d.name = fn;
        d.mods = {"static"};
        d.ret = string_type();
        d.params = {mk(nullptr, TypeP(), ir::Param{.sym = xs, .type = list})};
        d.sym = msym(ir::SymKind::Method, fn, "PyRun", true, {list}, string_type());
        d.body = mk(nullptr, TypeP(), ir::Block{.stmts = {decl, open, loop, close, mk(nullptr, TypeP(), ir::Return{.expr = result})}});
        return mk(nullptr, TypeP(), std::move(d));
    }
};

}  // namespace

Result lower(Arena& arena, std::span<ir::Node* const> units) { return Pass(arena, units).run(); }

}  // namespace cb::translate::rules::python_java
