// translate/rules/c_csharp.cpp -- the rule set c of the C# back end (see the header).
//
// One Pass per call. It builds new nodes from the clang front end's: the units are not changed. An expression is rewritten with what its place wants of it
// (`want`): a truth value (C's conditions), or a number. C gives a comparison the type int; C# gives it bool, so the rule set makes a comparison a bool and
// turns it back into an int (`x ? 1 : 0`) where the program uses it as one.
#include "translate/rules/c_csharp.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "core/text.hpp"

namespace cb::translate::rules::c_csharp {

namespace {

using ir::Node;
using ir::SymP;
using ir::TypeP;

struct Declined {
    std::string why;
};

[[noreturn]] void decline(std::string why) { throw Declined{std::move(why)}; }

const char* const kClass = "Program";   // the static class the functions and globals go in

Node* strip(Node* e) {
    for (;;) {
        if (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
        else return e;
    }
}

// A string literal under the conversions C makes of it (an array decaying to a pointer).
const ir::Lit* string_literal(Node* e) {
    for (;;) {
        e = strip(e);
        if (const auto* c = ir::get<ir::Cast>(e); c != nullptr && c->implicit) {
            e = c->x;
            continue;
        }
        const auto* l = ir::get<ir::Lit>(e);
        return l != nullptr && std::holds_alternative<std::string>(l->value) ? l : nullptr;
    }
}

bool is_logical_op(const std::string& op) {
    return op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=" || op == "&&" || op == "||";
}

bool is_bool(const TypeP& t) {
    const auto* p = t ? std::get_if<ir::PrimType>(&t->body) : nullptr;
    return p != nullptr && p->prim == ir::Prim::Bool;
}

bool is_float(const TypeP& t) {
    const auto* p = t ? std::get_if<ir::PrimType>(&t->body) : nullptr;
    return p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64);
}

class Pass {
public:
    Pass(Arena& arena, std::span<Node* const> units) : arena_(arena), input_(units) {}

    Result run() {
        Result result;
        for (Node* unit : input_) {
            const auto* u = ir::get<ir::Unit>(unit);
            if (u == nullptr) continue;
            result.units.push_back(lower_unit(*u));
        }
        result.declined = std::move(declined_);
        return result;
    }

private:
    Arena& arena_;
    std::span<Node* const> input_;
    std::vector<std::string> declined_;
    std::string where_;
    std::set<std::string> functions_;            // the program's own functions with bodies
    std::map<std::string, SymP> globals_;        // a global's name -> the static field's symbol
    std::map<std::string, SymP> methods_;        // a function's name -> the static method's symbol
    std::set<std::string> structs_;
    std::map<std::string, std::uint64_t> struct_sizes_;   // a struct's size in bytes, as the C layout has it
    bool pointers_ = false;                               // the program uses pointers: unsafe code, and arrays are pointers (stackalloc, NativeMemory)

    void note(const std::string& why) { declined_.push_back(where_ + ": " + why); }

    // ---- makers
    Node* mk(Node* like, const TypeP& type, auto kind) {
        return ir::make(arena_, std::move(kind), type, like != nullptr ? like->line : 0, like != nullptr ? like->col : 0);
    }
    Node* int_lit(Node* like, std::int64_t v) { return mk(like, ir::i32_type(), ir::Lit{.value = v}); }
    Node* str_lit(Node* like, const std::string& s) { return mk(like, ir::class_type("System.String"), ir::Lit{.value = s}); }
    Node* type_name(Node* like, const std::string& q) { return mk(like, ir::class_type(q), ir::TypeName{}); }
    static TypeP char_type() { return ir::prim_type(ir::Prim::U16, std::nullopt, ir::CharEncoding::Utf16); }

    // ---- pointers
    static bool has_pointer(const TypeP& t) {
        if (!t) return false;
        if (std::holds_alternative<ir::PtrType>(t->body)) return true;
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) return has_pointer(a->elem);
        return false;
    }

    // Whether the unit holds a pointer anywhere: in a type, a declared variable or a computed value.
    static bool uses_pointers(const ir::Unit& u) {
        for (Node* t : u.types)
            for (Node* n : ir::walk(t)) {
                if (has_pointer(n->type)) return true;
                if (const auto* l = ir::get<ir::Local>(n); l != nullptr && has_pointer(l->type)) return true;
                if (const auto* p = ir::get<ir::Param>(n); p != nullptr && has_pointer(p->type)) return true;
                if (const auto* f = ir::get<ir::FieldDecl>(n); f != nullptr && has_pointer(f->type)) return true;
                if (const auto* m = ir::get<ir::MethodDecl>(n); m != nullptr && has_pointer(m->ret)) return true;
            }
        return false;
    }

    // The size of a type in bytes, for the allocations of arrays and malloc.
    std::uint64_t size_of(const TypeP& t) {
        if (const auto* p = t ? std::get_if<ir::PrimType>(&t->body) : nullptr) {
            switch (p->prim) {
                case ir::Prim::Bool: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: return 1;
                case ir::Prim::I16: case ir::Prim::U16: return 2;
                case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: return 4;
                default: return 8;
            }
        }
        if (std::holds_alternative<ir::PtrType>(t->body)) return 8;
        if (const auto* c = std::get_if<ir::ClassType>(&t->body)) {
            const auto it = struct_sizes_.find(c->name);
            if (it != struct_sizes_.end()) return it->second;
        }
        decline("the size of the type " + ir::to_text(*t));
    }

    // ---- types
    TypeP mt(const TypeP& t) {
        if (!t) return t;
        const ir::Type::Body& body = t->body;
        if (const auto* p = std::get_if<ir::PrimType>(&body)) {
            switch (p->prim) {
                case ir::Prim::Char: return ir::prim_type(ir::Prim::I8);   // C's plain char: the signed one the front end's target has
                case ir::Prim::F80: decline("long double has no C# form");
                default: return t;
            }
        }
        if (std::holds_alternative<ir::VoidType>(body)) return t;
        if (const auto* a = std::get_if<ir::ArrayType>(&body)) {
            if (a->rank != 1) decline("a multi-dimensional array type");
            if (pointers_) return ir::pointer_to(mt(a->elem));   // (an array that can be passed as a pointer is one)
            return ir::array_of(mt(a->elem));
        }
        if (const auto* ptr = std::get_if<ir::PtrType>(&body)) {
            if (!pointers_ || ptr->space != ir::AddressSpace::Flat || ptr->ref) decline("a pointer of this kind");
            if (!ptr->to || std::holds_alternative<ir::VoidType>(ptr->to->body)) return ir::pointer_to(ir::void_type());
            if (std::holds_alternative<ir::FnType>(ptr->to->body) || std::holds_alternative<ir::FnPtrType>(ptr->to->body)) decline("a function pointer");
            return ir::pointer_to(mt(ptr->to));
        }
        if (const auto* c = std::get_if<ir::ClassType>(&body)) {
            if (structs_.count(c->name) != 0) return t;
            // the decompiler's own names for bytes whose type it did not settle: the unsigned integer of that size
            if (c->name == "xunknown1") return ir::prim_type(ir::Prim::U8);
            if (c->name == "xunknown2") return ir::prim_type(ir::Prim::U16);
            if (c->name == "xunknown4") return ir::prim_type(ir::Prim::U32);
            if (c->name == "xunknown8") return ir::prim_type(ir::Prim::U64);
            decline("the type " + c->name + " (only the program's own structs are carried)");
        }
        if (std::holds_alternative<ir::FnPtrType>(body) || std::holds_alternative<ir::FnType>(body)) decline("a function pointer");
        decline("the type " + ir::to_text(*t));
    }

    // ---- the unit
    Node* lower_unit(const ir::Unit& u) {
        pointers_ = uses_pointers(u);
        for (Node* t : u.types)
            if (const auto* c = ir::get<ir::ClassDecl>(t); c != nullptr && c->layout)
                if (const auto* r = std::get_if<ir::RecordType>(&c->layout->body)) struct_sizes_[c->qname.value_or(c->name.value_or(""))] = r->size;
        // the program's own structs and functions first, so a call or a type finds its name whatever the order
        for (Node* t : u.types) {
            if (const auto* c = ir::get<ir::ClassDecl>(t); c != nullptr && c->kind.value_or("") == "struct") structs_.insert(c->qname.value_or(c->name.value_or("")));
            if (const auto* m = ir::get<ir::MethodDecl>(t); m != nullptr && ir::present(m->body)) functions_.insert(m->name.value_or(""));
        }
        for (Node* t : u.types) {   // the globals, before any function reads one
            if (const auto* f = ir::get<ir::FieldDecl>(t); f != nullptr && f->sym) {
                where_ = f->sym->name;
                try {
                    SymP sym = std::make_shared<ir::Sym>(*f->sym);
                    sym->kind = ir::SymKind::Field;
                    sym->owner = kClass;
                    sym->is_static = true;
                    sym->type = mt(f->type);
                    globals_[f->sym->name] = sym;
                } catch (const Declined& d) {
                    note(d.why);
                }
            }
        }
        std::vector<Node*> members, types;
        for (Node* t : u.types) {
            if (const auto* c = ir::get<ir::ClassDecl>(t)) {
                where_ = c->name.value_or("?");
                try {
                    types.push_back(lower_struct(t, *c));
                } catch (const Declined& d) {
                    note(d.why);
                }
            } else if (const auto* f = ir::get<ir::FieldDecl>(t)) {
                where_ = f->sym ? f->sym->name : "?";
                try {
                    members.push_back(lower_global(t, *f));
                } catch (const Declined& d) {
                    note(d.why);
                }
            } else if (const auto* m = ir::get<ir::MethodDecl>(t)) {
                where_ = m->name.value_or("?");
                if (!ir::present(m->body)) continue;   // a prototype
                try {
                    members.push_back(lower_function(t, *m));
                } catch (const Declined& d) {
                    note(d.why);
                }
            } else if (const auto* un = ir::get<ir::Unsupported>(t)) {
                where_ = "(unit)";
                note(un->raw.value_or("a construct the front end does not read"));
            }
        }
        ir::ClassDecl program;
        program.name = kClass;
        program.qname = kClass;
        program.kind = "class";
        program.mods = {"public", "static"};
        if (pointers_) program.mods.push_back("unsafe");
        program.members = std::move(members);
        types.push_back(mk(nullptr, TypeP(), std::move(program)));
        ir::Unit out;
        std::string stem = u.path.value_or("Program");
        const std::size_t slash = stem.find_last_of("/\\");
        if (slash != std::string::npos) stem = stem.substr(slash + 1);
        const std::size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        out.path = stem;
        out.package = "";
        out.lang = "csharp";
        out.types = std::move(types);
        return mk(nullptr, TypeP(), std::move(out));
    }

    Node* lower_struct(Node* n, const ir::ClassDecl& c) {
        const std::string kind = c.kind.value_or("");
        if (kind != "struct") decline("a " + kind + " (only structs are carried)");
        ir::ClassDecl out;
        out.name = c.name;
        out.qname = c.qname;
        out.kind = "struct";
        out.mods = {"public"};
        for (const Node* m : c.members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr) decline("a member of a struct that is not a field");
            if (f->type && std::holds_alternative<ir::ArrayType>(f->type->body)) decline("an array member of a struct (C# arrays are references)");
            SymP sym = std::make_shared<ir::Sym>(*f->sym);
            sym->type = mt(f->type);
            out.members.push_back(mk(n, TypeP(), ir::FieldDecl{.sym = sym, .type = sym->type, .mods = {"public"}}));
        }
        return mk(n, TypeP(), std::move(out));
    }

    Node* lower_global(Node* n, const ir::FieldDecl& f) {
        if (has(f.mods, "extern")) decline("an external global");
        const auto made = globals_.find(f.sym->name);
        if (made == globals_.end()) decline("a global whose type is declined");
        const SymP sym = made->second;
        std::vector<std::string> mods = {"public", "static"};
        if (has(f.mods, "const") && f.type && f.type->is_prim()) mods = {"public", "const"};
        Node* init = f.init != nullptr ? value(f.init, sym->type) : array_default(n, f.type);
        return mk(n, TypeP(), ir::FieldDecl{.sym = sym, .type = sym->type, .init = init, .mods = mods});
    }

    static bool has(const std::vector<std::string>& v, std::string_view x) { return std::find(v.begin(), v.end(), x) != v.end(); }

    // The value a declaration of an array without an initialiser is: C# needs the array made.
    Node* array_default(Node* like, const TypeP& declared, bool local = false) {
        const auto* a = declared ? std::get_if<ir::ArrayType>(&declared->body) : nullptr;
        if (a == nullptr) return nullptr;
        if (!a->count) decline("an array of no size");
        const TypeP type = mt(declared);
        if (pointers_) {
            const TypeP elem = mt(a->elem);
            if (local) return mk(like, type, ir::StackAlloc{.elem = elem, .count = int_lit(like, static_cast<std::int64_t>(*a->count))});
            return cast_to(like, type, native_call(like, "AllocZeroed", {size_t_of(like, static_cast<std::int64_t>(*a->count)), size_t_of(like, static_cast<std::int64_t>(size_of(elem)))}, ir::pointer_to(ir::void_type())));
        }
        return mk(like, type, ir::NewArray{.elem = std::get<ir::ArrayType>(type->body).elem, .dims = {int_lit(like, static_cast<std::int64_t>(*a->count))}});
    }

    Node* lower_function(Node* n, const ir::MethodDecl& m) {
        const std::string name = m.name.value_or("?");
        const bool entry = name == "main";
        ir::MethodDecl out;
        out.kind = "method";
        out.name = entry ? "Main" : name;
        out.mods = {"public", "static"};
        out.ret = mt(m.ret);
        params_.clear();
        locals_.clear();
        if (entry && !m.params.empty()) decline("a main with arguments");
        for (const Node* p : m.params) {
            const auto* pd = ir::get<ir::Param>(p);
            SymP sym = std::make_shared<ir::Sym>(*pd->sym);
            sym->type = mt(pd->type);
            if (std::holds_alternative<ir::ArrayType>(sym->type->body)) decline("an array parameter (C passes a pointer)");
            params_[pd->sym->name] = sym;
            out.params.push_back(mk(n, TypeP(), ir::Param{.sym = sym, .type = sym->type}));
        }
        SymP sym = ir::make_sym(ir::SymKind::Method, out.name.value(), kClass, true);
        for (const Node* p : out.params) sym->params.push_back(ir::get<ir::Param>(p)->type);
        sym->ret = out.ret;
        methods_[name] = sym;
        out.sym = sym;
        returns_ = out.ret;
        locals_.clear();
        std::vector<Node*> body;
        for (Node* s : ir::statements(m.body)) {
            if (const auto* b = ir::get<ir::Block>(s)) {
                for (Node* t : b->stmts) body.push_back(stmt(t));
            } else {
                body.push_back(stmt(s));
            }
        }
        if (entry && (body.empty() || !ir::is<ir::Return>(body.back()))) body.push_back(mk(n, TypeP(), ir::Return{.expr = int_lit(n, 0)}));   // C99: main returns 0 at its end
        out.body = mk(n, TypeP(), ir::Block{.stmts = std::move(body)});
        return mk(n, TypeP(), std::move(out));
    }

    std::map<std::string, SymP> params_, locals_;   // by name: the front ends make a symbol for each use of a variable, and a name is one variable within a function
    TypeP returns_;

    // ---- statements
    Node* stmt(Node* s) {
        if (s == nullptr) return nullptr;
        if (const auto* b = ir::get<ir::Block>(s)) {
            std::vector<Node*> list;
            for (Node* t : b->stmts) list.push_back(stmt(t));
            return mk(s, TypeP(), ir::Block{.stmts = std::move(list)});
        }
        if (const auto* l = ir::get<ir::Local>(s)) {
            if (has(l->mods, "static")) decline("a static local");
            if (has(l->mods, "extern")) decline("an external local");
            SymP sym = std::make_shared<ir::Sym>(*l->sym);
            sym->type = mt(l->type);
            locals_[l->sym->name] = sym;
            Node* init = l->init != nullptr ? value(l->init, sym->type) : std::holds_alternative<ir::ArrayType>(l->type->body) ? array_default(s, l->type, true) : default_of(s, sym->type);
            return mk(s, TypeP(), ir::Local{.sym = sym, .type = sym->type, .init = init});
        }
        if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            Node* x = strip(e->expr);
            if (const auto* c = ir::get<ir::Cast>(x); c != nullptr && x->type && std::holds_alternative<ir::VoidType>(x->type->body)) x = strip(c->x);
            return mk(s, TypeP(), ir::ExprStmt{.expr = effect(x)});
        }
        if (const auto* i = ir::get<ir::If>(s)) {
            ir::If out;
            out.cond = rx(i->cond, true);
            out.then = suite(i->then);
            if (ir::present(i->orelse)) out.orelse = suite(i->orelse);
            return mk(s, TypeP(), std::move(out));
        }
        if (const auto* w = ir::get<ir::While>(s)) return mk(s, TypeP(), ir::While{.cond = rx(w->cond, true), .body = suite(w->body)});
        if (const auto* d = ir::get<ir::DoWhile>(s)) return mk(s, TypeP(), ir::DoWhile{.body = suite(d->body), .cond = rx(d->cond, true)});
        if (const auto* f = ir::get<ir::For>(s)) {
            ir::For out;
            for (Node* x : f->init) out.init.push_back(ir::is<ir::Local>(x) ? stmt(x) : mk(x, TypeP(), ir::ExprStmt{.expr = effect(strip(x))}));
            if (f->cond != nullptr) out.cond = rx(f->cond, true);
            for (Node* x : f->update) out.update.push_back(effect(strip(x)));
            out.body = suite(f->body);
            return mk(s, TypeP(), std::move(out));
        }
        if (const auto* sw = ir::get<ir::Switch>(s)) {
            ir::Switch out;
            out.expr = rx(sw->expr, false);
            for (Node* cn : sw->cases) {
                const auto* c = ir::get<ir::Case>(cn);
                if (!c->ranges.empty()) decline("a case range");
                ir::Case oc;
                oc.is_default = c->is_default;
                for (Node* l : c->labels) oc.labels.push_back(rx(l, false));
                for (Node* b : c->body) oc.body.push_back(stmt(b));
                out.cases.push_back(mk(cn, TypeP(), std::move(oc)));
            }
            return mk(s, TypeP(), std::move(out));
        }
        if (ir::is<ir::Break>(s)) return mk(s, TypeP(), ir::Break{});
        if (ir::is<ir::Continue>(s)) return mk(s, TypeP(), ir::Continue{});
        if (const auto* r = ir::get<ir::Return>(s)) {
            if (r->expr == nullptr) return mk(s, TypeP(), ir::Return{});
            return mk(s, TypeP(), ir::Return{.expr = value(r->expr, returns_)});
        }
        if (ir::is<ir::Empty>(s)) return mk(s, TypeP(), ir::Empty{});
        if (ir::is<ir::Goto>(s) || ir::is<ir::Labeled>(s)) decline("goto and labels");
        if (const auto* u = ir::get<ir::Unsupported>(s)) decline(u->raw.value_or("a construct the front end does not read"));
        decline(std::string("a statement of kind ") + std::string(ir::kind_name(*s)));
    }

    ir::Suite suite(const ir::Suite& s) {
        std::vector<Node*> list = ir::statements(s);
        if (list.size() == 1) return stmt(list[0]);
        std::vector<Node*> out;
        for (Node* t : list) out.push_back(stmt(t));
        return mk(nullptr, TypeP(), ir::Block{.stmts = std::move(out)});
    }

    // What a declaration without an initialiser holds: C# needs a local assigned before it is read.
    Node* default_of(Node* like, const TypeP& type) {
        if (const auto* a = type ? std::get_if<ir::ArrayType>(&type->body) : nullptr; a != nullptr) {
            // the size is in the front end's type: the array's own count
            return nullptr;
        }
        if (type && std::holds_alternative<ir::ClassType>(type->body)) {   // a struct: its zero value, `new S()`
            ir::New made;
            made.sym = ir::make_sym(ir::SymKind::Ctor, ".ctor", std::get<ir::ClassType>(type->body).name, false);
            made.sym->ret = ir::void_type();
            return mk(like, type, std::move(made));
        }
        if (is_bool(type)) return mk(like, type, ir::Lit{.value = false});
        if (is_float(type)) return mk(like, type, ir::Lit{.value = 0.0});
        return mk(like, type, ir::Lit{.value = std::int64_t{0}});
    }

    // ---- expressions
    // `x` converted to `type` where the two differ: a cast.
    Node* value(Node* x, const TypeP& type) {
        Node* r = rx(x, is_bool(type));
        if (!type || !r->type || *type == *r->type) return r;
        if (std::holds_alternative<ir::ArrayType>(type->body)) return r;
        return mk(x, type, ir::Cast{.x = r});
    }

    // An expression whose value is not used: a call, an assignment, an increment.
    Node* effect(Node* x) {
        x = strip(x);
        if (const auto* es = ir::get<ir::ExprStmt>(x)) x = strip(es->expr);
        if (const auto* cast = ir::get<ir::Cast>(x); cast != nullptr && x->type && std::holds_alternative<ir::VoidType>(x->type->body)) x = strip(cast->x);
        if (const auto* c = ir::get<ir::Call>(x)) return call(x, *c, true);
        return rx(x, false);
    }

    Node* truth(Node* like, Node* e) {   // an expression as a condition
        if (is_bool(e->type)) return e;
        const TypeP zero_type = e->type;
        if (zero_type && std::holds_alternative<ir::PtrType>(zero_type->body))   // a pointer is true when it is not null
            return mk(like, ir::bool_type(), ir::Binary{.op = "!=", .left = e, .right = mk(like, zero_type, ir::Lit{})});
        Node* zero = is_float(zero_type) ? mk(like, zero_type, ir::Lit{.value = 0.0}) : mk(like, zero_type, ir::Lit{.value = std::int64_t{0}});
        return mk(like, ir::bool_type(), ir::Binary{.op = "!=", .left = e, .right = zero});
    }

    Node* number(Node* like, Node* b) {   // a bool as C's int
        return mk(like, ir::i32_type(), ir::Cond{.cond = b, .then = int_lit(like, 1), .orelse = int_lit(like, 0)});
    }

    Node* rx(Node* x, bool want_bool) {
        x = strip(x);
        const auto done = [&](Node* r) {
            if (want_bool) return truth(x, r);
            if (is_bool(r->type) && !is_bool(x->type)) return number(x, r);
            return r;
        };
        if (const auto* l = ir::get<ir::Lit>(x)) {
            if (std::holds_alternative<std::string>(l->value)) {
                if (!pointers_) decline("a string (only printf's format and %s arguments are carried)");
                return done(c_string(x, std::get<std::string>(l->value)));
            }
            return done(mk(x, mt(x->type), *l));
        }
        if (const auto* nm = ir::get<ir::Name>(x)) return done(name(x, *nm));
        if (const auto* c = ir::get<ir::Cast>(x)) {
            if (x->type && std::holds_alternative<ir::VoidType>(x->type->body)) decline("a value cast to void");
            const TypeP to = mt(x->type);
            if (to && std::holds_alternative<ir::PtrType>(to->body)) {
                if (const auto* zero = ir::get<ir::Lit>(strip(c->x)); zero != nullptr && std::holds_alternative<std::int64_t>(zero->value) && std::get<std::int64_t>(zero->value) == 0)
                    return done(mk(x, to, ir::Lit{}));   // (a null pointer constant)
                Node* inner = rx(c->x, false);
                if (inner->type && *inner->type == *to) return done(inner);
                return done(mk(x, to, ir::Cast{.x = inner}));
            }
            if (is_bool(to)) return truth(x, rx(c->x, false));   // `if (n)`: n != 0
            Node* inner = rx(c->x, false);
            if (!inner->type || *inner->type == *to) return done(inner);
            return done(mk(x, to, ir::Cast{.x = inner}));
        }
        if (const auto* b = ir::get<ir::Binary>(x)) {
            if (b->op == ",") decline("the comma operator");
            if (is_logical_op(b->op)) {
                Node* r;
                if (b->op == "&&" || b->op == "||") {
                    r = mk(x, ir::bool_type(), ir::Binary{.op = b->op, .left = rx(b->left, true), .right = rx(b->right, true)});
                } else {
                    r = mk(x, ir::bool_type(), ir::Binary{.op = b->op, .left = rx(b->left, false), .right = rx(b->right, false)});
                }
                return done(r);
            }
            Node* left = rx(b->left, false);
            Node* right = rx(b->right, false);
            if ((b->op == "<<" || b->op == ">>") && right->type && !(right->type->kind() == "i32")) right = mk(x, ir::i32_type(), ir::Cast{.x = right});
            return done(mk(x, mt(x->type), ir::Binary{.op = b->op, .left = left, .right = right}));
        }
        if (const auto* u = ir::get<ir::Unary>(x)) {
            if (u->op == "!") return done(mk(x, ir::bool_type(), ir::Unary{.op = "!", .x = rx(u->x, true)}));
            if (u->op == "-" || u->op == "+" || u->op == "~" || u->op == "++" || u->op == "--") {
                ir::Unary out;
                out.op = u->op;
                out.postfix = u->postfix;
                out.x = rx(u->x, false);
                return done(mk(x, mt(x->type), std::move(out)));
            }
            if (u->op == "*" && pointers_) return done(mk(x, mt(x->type), ir::Unary{.op = "*", .x = rx(u->x, false)}));
            if (u->op == "&" && pointers_) {
                Node* target = strip(u->x);
                if (const auto* element = ir::get<ir::Index>(target)) {   // &a[i] is a + i
                    const std::vector<Node*> idx = ir::statements(element->index);
                    Node* base = rx(element->arr, false);
                    return done(mk(x, mt(x->type), ir::Binary{.op = "+", .left = base, .right = rx(idx.front(), false)}));
                }
                if (!ir::is<ir::Name>(target) && !ir::is<ir::Select>(target)) decline("the address of an expression");
                Node* place = rx(target, false);
                if (const auto* g = ir::get<ir::Select>(place); g != nullptr && g->obj != nullptr && ir::is<ir::TypeName>(g->obj)) decline("the address of a global (a static field must be fixed)");
                return done(mk(x, mt(x->type), ir::Unary{.op = "&", .x = place}));
            }
            decline("the operator " + u->op + " (pointers)");
        }
        if (const auto* a = ir::get<ir::Assign>(x)) {
            Node* target = rx(a->target, false);
            Node* v = a->op ? rx(a->value, false) : value(a->value, target->type);
            if (a->op && (*a->op == "<<" || *a->op == ">>") && v->type && v->type->kind() != "i32") v = mk(x, ir::i32_type(), ir::Cast{.x = v});
            ir::Assign out;
            out.op = a->op;
            out.target = target;
            out.value = v;
            return done(mk(x, mt(x->type), std::move(out)));
        }
        if (const auto* c = ir::get<ir::Cond>(x)) {
            return done(mk(x, mt(x->type), ir::Cond{.cond = rx(c->cond, true), .then = rx(c->then, false), .orelse = rx(c->orelse, false)}));
        }
        if (const auto* ix = ir::get<ir::Index>(x)) {
            const std::vector<Node*> idx = ir::statements(ix->index);
            if (idx.size() != 1) decline("an index of several arguments");
            Node* decayed = strip(ix->arr);
            for (const auto* dc = ir::get<ir::Cast>(decayed); dc != nullptr && dc->implicit; dc = ir::get<ir::Cast>(decayed)) decayed = strip(dc->x);   // the array decaying to a pointer
            Node* arr = rx(decayed, false);
            if (!arr->type || !(std::holds_alternative<ir::ArrayType>(arr->type->body) || (pointers_ && std::holds_alternative<ir::PtrType>(arr->type->body)))) decline("an index of a pointer");
            return done(mk(x, mt(x->type), ir::Index{.arr = arr, .index = rx(idx[0], false)}));
        }
        if (const auto* s = ir::get<ir::Select>(x)) {
            if (s->obj == nullptr || !s->sym) decline("a member read of nothing");
            Node* obj = rx(s->obj, false);
            if (!obj->type || !std::holds_alternative<ir::ClassType>(obj->type->body)) decline("a member read through a pointer");
            SymP sym = std::make_shared<ir::Sym>(*s->sym);
            sym->type = mt(sym->type);
            return done(mk(x, mt(x->type), ir::Select{.obj = obj, .sym = sym}));
        }
        if (const auto* c = ir::get<ir::Call>(x)) return done(call(x, *c, false));
        if (const auto* na = ir::get<ir::NewArray>(x)) return done(new_array(x, *na));
        if (const auto* u = ir::get<ir::Unsupported>(x)) decline(u->raw.value_or("a construct the front end does not read"));
        decline(std::string("an expression of kind ") + std::string(ir::kind_name(*x)));
    }

    Node* new_array(Node* x, const ir::NewArray& na) {
        if (pointers_) decline("an array initialiser in a program with pointers (its arrays are allocated, not built)");
        const TypeP type = mt(x->type);
        const auto* a = std::get_if<ir::ArrayType>(&type->body);
        if (a == nullptr) decline("an array initialiser of a non-array");
        std::int64_t count = static_cast<std::int64_t>(na.init.size());
        if (!na.dims.empty())
            if (const auto* l = ir::get<ir::Lit>(strip(na.dims[0])); l != nullptr)
                if (const auto* v = std::get_if<std::int64_t>(&l->value)) count = *v;
        if (const auto* src = x->type ? std::get_if<ir::ArrayType>(&x->type->body) : nullptr; src != nullptr && src->count) count = static_cast<std::int64_t>(*src->count);
        ir::NewArray out;
        out.elem = a->elem;
        out.dims = {int_lit(x, count)};
        for (const Node* i : na.init) out.init.push_back(value(const_cast<Node*>(i), a->elem));
        const bool zero_fill = static_cast<std::int64_t>(out.init.size()) < count && !out.init.empty();
        for (std::int64_t k = static_cast<std::int64_t>(out.init.size()); zero_fill && k < count; ++k) {
            Node* zero = is_float(a->elem) ? mk(x, a->elem, ir::Lit{.value = 0.0}) : mk(x, a->elem, ir::Lit{.value = std::int64_t{0}});
            out.init.push_back(zero);
        }
        return mk(x, type, std::move(out));
    }

    Node* name(Node* x, const ir::Name& nm) {
        const SymP& s = nm.sym;
        if (!s) decline("a name that is not resolved");
        if (const auto it = locals_.find(s->name); s->kind != ir::SymKind::Global && it != locals_.end()) return mk(x, it->second->type, ir::Name{.sym = it->second});
        if (const auto it = params_.find(s->name); s->kind != ir::SymKind::Global && it != params_.end()) return mk(x, it->second->type, ir::Name{.sym = it->second});
        if (const auto it = globals_.find(s->name); s->kind == ir::SymKind::Global && it != globals_.end())
            return mk(x, it->second->type, ir::Select{.obj = type_name(x, kClass), .sym = it->second});
        decline("the name " + s->name + " (a global defined elsewhere)");
    }

    // ---- native memory and text
    Node* cast_to(Node* like, const TypeP& type, Node* x) { return mk(like, type, ir::Cast{.x = x}); }
    Node* size_t_of(Node* like, std::int64_t n) { return mk(like, ir::class_type("nuint"), ir::Cast{.x = int_lit(like, n)}); }
    Node* native_call(Node* like, const std::string& name, std::vector<Node*> args, const TypeP& ret) {
        SymP sym = ir::make_sym(ir::SymKind::Method, name, "System.Runtime.InteropServices.NativeMemory", true);
        for (const Node* a : args) sym->params.push_back(a->type);
        sym->ret = ret;
        ir::Call out;
        out.target = type_name(like, "System.Runtime.InteropServices.NativeMemory");
        out.sym = sym;
        out.args = std::move(args);
        return mk(like, ret, std::move(out));
    }
    Node* marshal_call(Node* like, const std::string& name, Node* arg, const TypeP& ret) {
        SymP sym = ir::make_sym(ir::SymKind::Method, name, "System.Runtime.InteropServices.Marshal", true);
        sym->params = {arg->type};
        sym->ret = ret;
        ir::Call out;
        out.target = type_name(like, "System.Runtime.InteropServices.Marshal");
        out.sym = sym;
        out.args = {arg};
        return mk(like, ret, std::move(out));
    }
    // A C string literal as the `sbyte*` it is in C: copied to unmanaged memory once, where the program mentions it.
    Node* c_string(Node* like, const std::string& text) {
        const TypeP bytes = ir::pointer_to(ir::prim_type(ir::Prim::I8));
        Node* made = marshal_call(like, "StringToHGlobalAnsi", str_lit(like, text), ir::class_type("System.IntPtr"));
        return cast_to(like, bytes, cast_to(like, ir::pointer_to(ir::void_type()), made));
    }
    // The text a `char*` points to, as a C# string.
    Node* text_at(Node* like, Node* pointer) {
        Node* raw = cast_to(like, ir::class_type("System.IntPtr"), cast_to(like, ir::pointer_to(ir::void_type()), pointer));
        return marshal_call(like, "PtrToStringAnsi", raw, ir::class_type("System.String"));
    }

    // ---- calls
    Node* call(Node* x, const ir::Call& c, bool as_statement) {
        if (!c.sym) {
            const auto* callee = c.target != nullptr ? ir::get<ir::Name>(strip(c.target)) : nullptr;
            if (callee != nullptr && callee->sym) decline("a call of " + callee->sym->name + ", a function outside the program (an import, or code the decompiler did not reach)");
            decline("a call through a function pointer");
        }
        const std::string fn = c.sym->name;
        if (functions_.count(fn) != 0) {
            std::vector<Node*> args;
            const auto it = methods_.find(fn);
            // the method symbol may not be made yet (a call before the definition): make it from the front end's signature
            SymP sym;
            if (it != methods_.end()) {
                sym = it->second;
            } else {
                sym = ir::make_sym(ir::SymKind::Method, fn == "main" ? "Main" : fn, kClass, true);
                for (const TypeP& p : c.sym->params) sym->params.push_back(mt(p));
                sym->ret = mt(c.sym->ret);
                methods_[fn] = sym;
            }
            for (std::size_t i = 0; i < c.args.size(); ++i) args.push_back(i < sym->params.size() ? value(c.args[i], sym->params[i]) : rx(c.args[i], false));
            ir::Call out;
            out.target = type_name(x, kClass);
            out.sym = sym;
            out.args = std::move(args);
            return mk(x, mt(x->type), std::move(out));
        }
        if (fn == "printf") {
            if (!as_statement) decline("the value printf returns");
            return printf_call(x, c);
        }
        if (fn == "putchar" && c.args.size() == 1) {
            if (!as_statement) decline("the value putchar returns");
            Node* ch = mk(x, char_type(), ir::Cast{.x = rx(c.args[0], false)});
            return console_write(x, ch);
        }
        if (fn == "puts" && c.args.size() == 1) {
            if (!as_statement) decline("the value puts returns");
            const auto* l = string_literal(c.args[0]);
            if (l == nullptr) decline("puts of something other than a string literal");
            return console_write(x, str_lit(x, std::get<std::string>(l->value) + "\n"));
        }
        if (pointers_) {
            const TypeP any = ir::pointer_to(ir::void_type());
            const auto arg = [&](std::size_t i) { return rx(c.args[i], false); };
            const auto word = [&](Node* n) { return cast_to(x, ir::class_type("nuint"), n); };
            if (fn == "malloc" && c.args.size() == 1) return native_call(x, "Alloc", {word(arg(0))}, any);
            if (fn == "calloc" && c.args.size() == 2) return native_call(x, "AllocZeroed", {word(arg(0)), word(arg(1))}, any);
            if (fn == "free" && c.args.size() == 1) return native_call(x, "Free", {cast_to(x, any, arg(0))}, ir::void_type());
            if (fn == "memset" && c.args.size() == 3) {
                Node* fill = native_call(x, "Fill", {cast_to(x, any, arg(0)), word(arg(2)), cast_to(x, ir::prim_type(ir::Prim::U8), arg(1))}, ir::void_type());
                return fill;   // (memset's own result, the destination, is not carried: a statement only)
            }
            if (fn == "memcpy" && c.args.size() == 3) return native_call(x, "Copy", {cast_to(x, any, arg(1)), cast_to(x, any, arg(0)), word(arg(2))}, ir::void_type());
        }
        decline("the library function " + fn);
    }

    Node* console_write(Node* like, Node* text) {
        SymP sym = ir::make_sym(ir::SymKind::Method, "Write", "System.Console", true);
        sym->params = {text->type};
        sym->ret = ir::void_type();
        ir::Call out;
        out.target = type_name(like, "System.Console");
        out.sym = sym;
        out.args = {text};
        return mk(like, ir::void_type(), std::move(out));
    }

    // printf("literal", args) as Console.Write of the text it makes.
    Node* printf_call(Node* x, const ir::Call& c) {
        if (c.args.empty()) decline("printf without a format");
        const auto* f = string_literal(c.args[0]);
        if (f == nullptr) decline("printf with a format that is not a string literal");
        const std::string& fmt = std::get<std::string>(f->value);
        for (const char ch : fmt)
            if (static_cast<unsigned char>(ch) >= 0x80) decline("printf text outside ASCII");
        std::vector<Node*> parts;
        std::string pending;
        std::size_t next = 1;
        const auto flush = [&] {
            if (!pending.empty()) parts.push_back(str_lit(x, pending));
            pending.clear();
        };
        for (std::size_t i = 0; i < fmt.size(); ++i) {
            if (fmt[i] != '%') {
                pending += fmt[i];
                continue;
            }
            ++i;
            if (i >= fmt.size()) decline("a printf format that ends in %");
            if (fmt[i] == '%') {
                pending += '%';
                continue;
            }
            std::string length;
            while (i < fmt.size() && (fmt[i] == 'l' || fmt[i] == 'h' || fmt[i] == 'z')) length += fmt[i++];
            if (i >= fmt.size()) decline("a printf format that ends in a length");
            const char conv = fmt[i];
            if (std::string("diuxXcs").find(conv) == std::string::npos) decline(std::string("the printf conversion %") + conv + " (a width, a precision, a flag or a floating-point conversion)");
            if (next >= c.args.size()) decline("printf with fewer arguments than conversions");
            Node* arg = c.args[next++];
            flush();
            if (conv == 's') {
                const auto* l = string_literal(arg);
                if (l != nullptr) {
                    pending += std::get<std::string>(l->value);
                    continue;
                }
                if (!pointers_) decline("printf %s of something other than a string literal");
                parts.push_back(text_at(x, rx(arg, false)));
                continue;
            }
            Node* v = rx(arg, false);
            if (conv == 'c') {
                parts.push_back(mk(x, char_type(), ir::Cast{.x = v}));
            } else if (conv == 'x' || conv == 'X') {
                SymP sym = ir::make_sym(ir::SymKind::Method, "ToString", "System.Object", false);
                sym->params = {ir::class_type("System.String")};
                sym->ret = ir::class_type("System.String");
                ir::Call call;
                call.target = v;
                call.sym = sym;
                call.args = {str_lit(x, conv == 'x' ? "x" : "X")};
                parts.push_back(mk(x, ir::class_type("System.String"), std::move(call)));
            } else {
                if (is_float(v->type)) decline("printf of a floating-point value as an integer");
                parts.push_back(v);
            }
        }
        flush();
        if (next != c.args.size()) decline("printf with more arguments than conversions");
        if (parts.empty()) parts.push_back(str_lit(x, ""));
        const auto* first = std::get_if<ir::ClassType>(parts[0]->type ? &parts[0]->type->body : nullptr);
        if (first == nullptr || first->name != "System.String") parts.insert(parts.begin(), str_lit(x, ""));
        Node* text = parts.size() == 1 ? parts[0] : mk(x, ir::class_type("System.String"), ir::Concat{.parts = std::move(parts)});
        return console_write(x, text);
    }
};

}  // namespace

Result lower(Arena& arena, std::span<ir::Node* const> units) { return Pass(arena, units).run(); }

}  // namespace cb::translate::rules::c_csharp
