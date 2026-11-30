// cb-unity: alone
// translate/backends/fsharp_l2.cpp -- see fsharp_l2.hpp.
#include "translate/backends/fsharp_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>

#include "core/text.hpp"

namespace cb::translate::backends::fsharp_l2 {

namespace {

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }

bool has(const std::vector<std::string>& v, const char* x) { return std::find(v.begin(), v.end(), x) != v.end(); }

bool is_keyword(const std::string& n) {
    static const std::set<std::string> words = {
        "abstract", "and", "as", "assert", "base", "begin", "class", "default", "delegate", "do", "done", "downcast", "downto", "elif", "else", "end", "exception",
        "extern", "false", "finally", "fixed", "for", "fun", "function", "global", "if", "in", "inherit", "inline", "interface", "internal", "lazy", "let", "match",
        "member", "module", "mutable", "namespace", "new", "null", "of", "open", "or", "override", "private", "public", "rec", "return", "sig", "static", "struct",
        "then", "to", "true", "try", "type", "upcast", "use", "val", "void", "when", "while", "with", "yield", "atomic", "break", "checked", "component", "const",
        "constraint", "constructor", "continue", "eager", "event", "external", "fixed", "functor", "include", "method", "mixin", "object", "parallel", "process",
        "protected", "pure", "sealed", "tailcall", "trait", "virtual", "volatile", "params", "measure", "select"};
    return words.contains(n);
}
std::string ident(const std::string& n) { return is_keyword(n) ? "``" + n + "``" : n; }

const ir::ClassType* class_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_of(t);
    return c != nullptr && c->name == "System.String";
}
bool is_char(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && p->prim == ir::Prim::U16 && p->encoding;
}
bool is_numeric(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && p->prim != ir::Prim::Bool;
}
bool is_float(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64);
}
bool is_void(const ir::TypeP& t) { return !t || std::holds_alternative<ir::VoidType>(t->body); }

ir::Node* strip(ir::Node* e) {
    while (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
    return e;
}

// The F# type of a primitive.
std::string prim_text(const ir::PrimType& p) {
    switch (p.prim) {
        case ir::Prim::Bool: return "bool";
        case ir::Prim::I8: return "sbyte";
        case ir::Prim::U8: return "byte";
        case ir::Prim::I16: return "int16";
        case ir::Prim::U16: return p.encoding ? "char" : "uint16";
        case ir::Prim::I32: return "int";
        case ir::Prim::U32: return "uint32";
        case ir::Prim::I64: return "int64";
        case ir::Prim::U64: return "uint64";
        case ir::Prim::F32: return "float32";
        case ir::Prim::F64: return "float";
        default: decline("a number of this width");
    }
}

// The rank of a numeric type, for the type two operands meet in.
int rank_of(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    if (p == nullptr) return 0;
    switch (p->prim) {
        case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::I16: case ir::Prim::U16: case ir::Prim::I32: return 3;
        case ir::Prim::U32: return 4;
        case ir::Prim::I64: return 5;
        case ir::Prim::U64: return 6;
        case ir::Prim::F32: return 7;
        case ir::Prim::F64: return 8;
        default: return 0;
    }
}

class Writer {
public:
    explicit Writer(std::span<ir::Node* const> units) : units_(units) {}

    std::string write() {
        for (ir::Node* node : units_)
            for (ir::Node* n : ir::walk(node))
                if (const auto* c = ir::get<ir::ClassDecl>(n); c != nullptr && c->qname) classes_[*c->qname] = c;
        std::string main_call;
        for (ir::Node* node : units_) {
            const auto* unit = ir::get<ir::Unit>(node);
            if (unit == nullptr) decline("a node that is not a compilation unit");
            package_ = unit->package.value_or("");
            line(package_.empty() ? "namespace rec global" : "namespace rec " + package_);
            blank();
            for (ir::Node* t : unit->types) type_decl(t);
            find_main(*unit, main_call);
        }
        if (main_call.empty()) decline("no Main to run");
        line("namespace EntryPoint");
        blank();
        line("module Run =");
        ++depth_;
        line("[<EntryPoint>]");
        line("let main (argv: string[]) =");
        ++depth_;
        for (const std::string_view l : text::split(main_call, '\n')) line(std::string(l));
        --depth_;
        --depth_;
        return out_;
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, const ir::ClassDecl*> classes_;
    std::set<std::string> captured_locals_;
    // an enum is a value type: it is compared with `=` and converted to its number with the number's name
    bool is_enum(const ir::TypeP& t) const {
        const auto* c = class_of(t);
        if (c == nullptr) return false;
        const auto it = classes_.find(c->name);
        return it != classes_.end() && it->second->kind.value_or("") == "enum";
    }
    std::string out_, package_;
    int depth_ = 0;
    int next_ = 0;

    // ---- the method being written: its flags
    struct Loop {
        int id;
        bool brk;   // a break targets it
    };
    bool flagged_ = false;                       // the method returns through __ret
    std::vector<Loop> loops_;
    ir::TypeP ret_type_;
    const ir::ClassDecl* self_ = nullptr;

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }
    void blank() { out_ += '\n'; }

    // ---- names and types
    std::string flat(const std::string& qname) const {
        const auto it = classes_.find(qname);
        if (it == classes_.end()) return qname;
        std::string name = it->second->name.value_or(qname);
        if (it->second->outer && classes_.count(*it->second->outer)) name = flat(*it->second->outer) + "_" + name;
        else if (const std::size_t dot = qname.rfind('.'); dot != std::string::npos && !it->second->outer) name = qname.substr(dot + 1);
        return name;
    }
    std::string full(const std::string& qname) const {
        const auto it = classes_.find(qname);
        if (it == classes_.end()) return qname;   // a library type, by its .NET name
        const std::string ns = qname.find('.') == std::string::npos ? std::string() : qname.substr(0, qname.rfind('.'));
        std::string base = flat(qname);
        // a nested class: its namespace is the one the outermost class is in
        const ir::ClassDecl* c = it->second;
        while (c->outer && classes_.count(*c->outer)) c = classes_.at(*c->outer);
        const std::string top = c->qname.value_or("");
        const std::string pkg = top.find('.') == std::string::npos ? std::string() : top.substr(0, top.rfind('.'));
        (void)ns;
        return pkg.empty() ? base : pkg + "." + base;
    }

    // `<'T, 'U>`: a type parameter with a constraint is declined
    std::string tparams_text(const std::vector<ir::Node*>& tp, const std::vector<std::string>& names) {
        std::string out;
        if (!tp.empty()) {
            for (const ir::Node* n : tp) {
                const auto* t = ir::get<ir::TypeParam>(n);
                if (t == nullptr) decline("a type parameter that is not a name");
                if (!t->bounds.empty() || !t->flags.empty()) decline("a type parameter with a constraint");
                out += std::string(out.empty() ? "" : ", ") + "'" + t->name.value_or("T");
            }
        } else {
            for (const std::string& n : names) out += std::string(out.empty() ? "" : ", ") + "'" + n;
        }
        return out.empty() ? out : "<" + out + ">";
    }

    std::string type_text(const ir::TypeP& t) {
        if (is_void(t)) return "unit";
        if (const auto* p = prim_of(t)) return prim_text(*p);
        if (const auto* c = class_of(t)) {
            if (c->name == "System.String") return "string";
            if (c->name == "System.Object") return "obj";
            std::string name = full(c->name);
            if (!c->args.empty()) {
                name += "<";
                for (std::size_t i = 0; i < c->args.size(); ++i) name += (i ? ", " : "") + type_text(c->args[i]);
                name += ">";
            }
            return name;
        }
        if (const auto* v = std::get_if<ir::TypeVarType>(&t->body)) return "'" + v->name;
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
            if (a->rank != 1) decline("a rectangular array");
            return type_text(a->elem) + "[]";
        }
        if (std::holds_alternative<ir::NullType>(t->body)) return "obj";
        decline("the type " + ir::to_text(*t));
    }

    // a C# record: public fields for its components, the constructor, the declared members, and what C# writes for it: ToString (Point { X = 1, Y = 2 }), Equals and GetHashCode by component
    void record_type(const ir::ClassDecl& c) {
        const ir::MethodDecl* primary = nullptr;
        for (const ir::Node* m : c.members)
            if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->kind == "ctor" && has(d->mods, "primary")) primary = d;
        if (primary == nullptr) decline("a record with no primary constructor");
        if (c.extends && class_of(c.extends) && class_of(c.extends)->name != "System.Object" && class_of(c.extends)->name != "System.Record") decline("a record with a base type");
        if (primary->params.size() > 8) decline("a record of more than eight components");
        const std::string name = flat(c.qname.value_or(c.name.value_or("?")));
        std::vector<std::pair<std::string, ir::TypeP>> comps;
        for (const ir::Node* pn : primary->params) {
            const auto* p = ir::get<ir::Param>(pn);
            comps.push_back({p->sym->name, p->type});
        }
        line("[<AllowNullLiteral>]");
        line("type " + name + " =");
        ++depth_;
        for (const auto& [n, t] : comps) line("val mutable " + ident(n) + ": " + type_text(t));
        std::string init;
        for (const auto& [n, t] : comps) init += std::string(init.empty() ? "" : "; ") + ident(n) + " = " + ident(n);
        line("new(" + param_list(*primary) + ") = { " + init + " }");
        for (ir::Node* m : c.members) {
            const auto* d = ir::get<ir::MethodDecl>(m);
            if (d != nullptr && d->kind != "ctor") member(c, m);
            else if (d == nullptr && !ir::is<ir::ClassDecl>(m)) decline("a member of a record that is not a method");
        }
        std::string text = "\"" + c.name.value_or("?") + " {";
        for (std::size_t i = 0; i < comps.size(); ++i) text += std::string(i ? "," : "") + " " + comps[i].first + " = \" + System.String.Concat(box this." + ident(comps[i].first) + ") + \"";
        line("override this.ToString() : string = " + text + " }\"");
        std::string eq = "true";
        std::string hash;
        for (const auto& [n, t] : comps) {
            eq += " && obj.Equals(box this." + ident(n) + ", box other." + ident(n) + ")";
            hash += std::string(hash.empty() ? "" : ", ") + "box this." + ident(n);
        }
        line("override this.Equals(o: obj) : bool = (match o with | :? " + name + " as other -> " + eq + " | _ -> false)");
        line("override this.GetHashCode() : int = " + (comps.empty() ? std::string("0") : "System.HashCode.Combine(" + hash + ")"));
        --depth_;
        blank();
        nested(c);
    }

    // ---- declarations
    void type_decl(ir::Node* node) {
        const auto* c = ir::get<ir::ClassDecl>(node);
        if (c == nullptr) decline("a top-level member that is not a type");
        const std::string kind = c->kind.value_or("class");
        if (kind != "class" && kind != "interface" && kind != "enum" && kind != "record" && kind != "struct") decline("a " + kind + " (delegates are not carried)");
        if (kind == "record") {
            self_ = c;
            record_type(*c);
            return;
        }
        const std::string generic_class = tparams_text(c->tparams, c->typeparams);
        const std::string name = flat(c->qname.value_or(c->name.value_or("?")));
        self_ = c;
        if (kind == "enum") {
            line("type " + name + " =");
            ++depth_;
            for (const ir::Node* m : c->members) {
                const auto* e = ir::get<ir::EnumConst>(m);
                if (e == nullptr) decline("a member of an enum that is not a constant");
                line("| " + ident(e->sym->name) + " = " + std::to_string(e->value.value_or(0)));
            }
            --depth_;
            blank();
            nested(*c);
            return;
        }
        if (kind == "interface") {
            line("[<AllowNullLiteral>]");
            line("type " + name + generic_class + " =");
            ++depth_;
            bool any = false;
            for (const std::string& base : bases_of(*c, true)) line("inherit " + base), any = true;
            for (ir::Node* m : c->members) {
                if (const auto* d = ir::get<ir::MethodDecl>(m)) {
                    if (ir::present(d->body)) decline("an interface method with a body");
                    line("abstract " + ident(d->name.value_or("?")) + ": " + signature(*d));
                    any = true;
                } else if (const auto* p = ir::get<ir::Property>(m)) {
                    line("abstract " + ident(p->sym->name) + ": " + type_text(p->type) + " with " + accessors_text(*p));
                    any = true;
                }
            }
            if (!any) line("interface end");
            --depth_;
            blank();
            nested(*c);
            return;
        }
        // statics first: the companion
        std::vector<const ir::Node*> statics;
        for (const ir::Node* m : c->members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f != nullptr && (f->sym->is_static || has(f->mods, "const"))) statics.push_back(m);
            const auto* p = ir::get<ir::Property>(m);
            if (p != nullptr && p->sym->is_static && automatic(*p)) statics.push_back(m);
            const auto* d = ir::get<ir::MethodDecl>(m);
            if (d != nullptr && (d->kind == "static_init" || d->kind == "static_ctor")) statics.push_back(m);
        }
        const bool is_static_class = has(c->mods, "static");
        if (!statics.empty()) {
            line("type " + name + "__S() =");
            ++depth_;
            for (const ir::Node* m : statics) static_member(m);
            --depth_;
            blank();
        }
        if (is_static_class) {
            line("[<AbstractClass; Sealed>]");
        } else if (kind == "struct") {
            line("[<Struct>]");   // (a value type: copied where C# copies it, and no null)
        } else {
            line("[<AllowNullLiteral>]");
            if (has(c->mods, "abstract")) line("[<AbstractClass>]");
        }
        line("type " + name + generic_class + " =");
        ++depth_;
        std::string base;
        if (const auto* e = class_of(c->extends); e != nullptr && e->name != "System.Object") {
            base = full(e->name);
            line("inherit " + base);
        }
        std::set<std::string> instance_fields;
        for (const ir::Node* m : c->members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f != nullptr && !f->sym->is_static && !has(f->mods, "const")) {
                line(std::string("val mutable ") + (has(f->mods, "private") ? "private " : "") + ident(f->sym->name) + ": " + type_text(f->type));
                instance_fields.insert(f->sym->name);
            }
            const auto* p = ir::get<ir::Property>(m);
            if (p != nullptr && !p->sym->is_static && automatic(*p)) {
                line("val mutable private __" + p->sym->name + ": " + type_text(p->type));
                instance_fields.insert("__" + p->sym->name);
            }
        }
        bool any_ctor = false;
        for (ir::Node* m : c->members)
            if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->kind == "ctor") {
                constructor(*c, *d, base);
                any_ctor = true;
            }
        if (!any_ctor && !is_static_class && kind != "struct") line("new() = { " + (base.empty() ? std::string() : "inherit " + base + "()") + " }");
        for (ir::Node* m : c->members) member(*c, m);
        interface_impls(*c);
        if (is_static_class && statics.empty() && c->members.empty()) line("static member private __none = 0");
        --depth_;
        blank();
        nested(*c);
    }

    void nested(const ir::ClassDecl& c) {
        for (ir::Node* m : c.members)
            if (ir::is<ir::ClassDecl>(m)) type_decl(m);
    }

    std::vector<std::string> bases_of(const ir::ClassDecl& c, bool interface_only) {
        std::vector<std::string> out;
        std::vector<ir::TypeP> all = c.implements;
        if (interface_only && c.extends) all.insert(all.begin(), c.extends);
        for (const ir::TypeP& t : all) {
            const auto* k = class_of(t);
            if (k == nullptr) continue;
            if (!classes_.count(k->name)) decline("the library interface " + k->name);
            out.push_back(full(k->name));
        }
        return out;
    }

    static bool automatic(const ir::Property& p) {
        if (has(p.mods, "abstract")) return false;
        for (const ir::Node* a : p.accessors) {
            const auto* d = ir::get<ir::MethodDecl>(a);
            if (d != nullptr && !ir::present(d->body)) return true;
        }
        return false;
    }

    std::string accessors_text(const ir::Property& p) {
        bool get = false, set = false;
        for (const ir::Node* a : p.accessors) {
            const auto* d = ir::get<ir::MethodDecl>(a);
            if (d == nullptr) continue;
            (d->kind.value_or("") == "get" ? get : set) = true;
            if (d->kind.value_or("") == "init") decline("an init accessor");
        }
        return get && set ? "get, set" : set ? "set" : "get";
    }

    // `T1 * T2 -> R` of a method
    std::string signature(const ir::MethodDecl& d) {
        std::string params;
        for (std::size_t i = 0; i < d.params.size(); ++i) params += (i ? " * " : "") + type_text(ir::get<ir::Param>(d.params[i])->type);
        if (d.params.empty()) params = "unit";
        return params + " -> " + type_text(d.ret);
    }

    std::string param_list(const ir::MethodDecl& d) {
        std::string out;
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(d.params[i]);
            if (!p->mods.empty() || (d.sym && d.sym->varargs && i + 1 == d.params.size())) decline("a ref, out, in or params parameter");
            out += (i ? ", " : "") + ident(p->sym->name) + ": " + type_text(p->type);
        }
        return out;
    }

    // a static field or property: a member of the companion
    void static_member(const ir::Node* m) {
        if (const auto* f = ir::get<ir::FieldDecl>(m)) {
            const std::string init = f->init != nullptr ? convert(f->init, f->type) : default_text(f->type);
            line("static member val " + ident(f->sym->name) + ": " + type_text(f->type) + " = " + init + " with get, set");
        } else if (const auto* p = ir::get<ir::Property>(m)) {
            line("static member val " + ident(p->sym->name) + ": " + type_text(p->type) + " = " + (p->init != nullptr ? convert(p->init, p->type) : default_text(p->type)) +
                 " with get, set");
        } else if (const auto* d = ir::get<ir::MethodDecl>(m)) {
            line("static member val private __cctor: unit =");
            ++depth_;
            body(*d, true);
            --depth_;
            line("with get");
        }
    }

    std::string default_text(const ir::TypeP& t) {
        if (is_numeric(t) || prim_of(t)) return "Unchecked.defaultof<" + type_text(t) + ">";
        return "Unchecked.defaultof<" + type_text(t) + ">";
    }

    void constructor(const ir::ClassDecl& c, const ir::MethodDecl& d, const std::string& base) {
        flagged_ = false;
        loops_.clear();
        ret_type_ = ir::TypeP();
        std::vector<ir::Node*> stmts = ir::statements(d.body);
        if (stmts.size() == 1)
            if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
        const ir::CtorCall* call = nullptr;
        if (!stmts.empty())
            if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                call = cc;
                stmts.erase(stmts.begin());
            }
        const std::string kind = call != nullptr ? call->kind.value_or("") : "";
        const std::string head = std::string("new(") + param_list(d) + (c.kind.value_or("") == "struct" ? ") = " : ") as this = ");
        if (c.kind.value_or("") == "struct") {   // a struct's constructor only sets its fields: they go into the construction expression
            std::map<std::string, std::string> given;
            for (ir::Node* st : stmts) {
                const auto* es = ir::get<ir::ExprStmt>(st);
                const auto* a = es != nullptr ? ir::get<ir::Assign>(es->expr) : nullptr;
                const auto* sel = a != nullptr && !a->op ? ir::get<ir::Select>(a->target) : nullptr;
                if (sel == nullptr || sel->obj == nullptr || !ir::is<ir::This>(sel->obj)) decline("a struct constructor that does more than set its fields");
                given[sel->sym->name] = convert(a->value, sel->sym->type);
            }
            std::string fields;
            for (const ir::Node* m : c.members) {
                const auto* f = ir::get<ir::FieldDecl>(m);
                if (f == nullptr || f->sym->is_static || has(f->mods, "const")) continue;
                fields += std::string(fields.empty() ? "" : "; ") + ident(f->sym->name) + " = " + (given.count(f->sym->name) ? given[f->sym->name] : default_text(f->type));
            }
            line(head + "{ " + fields + " }");
            return;
        }
        std::string init;
        if (kind.starts_with("this")) {
            std::string args;
            for (std::size_t i = 0; call != nullptr && i < call->args.size(); ++i) args += (i ? ", " : "") + expr(call->args[i]);
            init = flat(c.qname.value_or("")) + "(" + args + ")";
            line(head + init + (stmts.empty() ? "" : " then"));
        } else {
            std::string fields;
            for (const ir::Node* m : c.members) {
                const auto* f = ir::get<ir::FieldDecl>(m);
                if (f != nullptr && !f->sym->is_static && !has(f->mods, "const")) {
                    if (f->init != nullptr) {
                        for (ir::Node* x : ir::walk(f->init))
                            if (ir::is<ir::This>(x) || ir::is<ir::Name>(x)) decline("a field initialiser that reads this or a parameter");
                    }
                    fields += std::string(fields.empty() ? "" : "; ") + ident(f->sym->name) + " = " + (f->init != nullptr ? convert(f->init, f->type) : default_text(f->type));
                }
                const auto* p = ir::get<ir::Property>(m);
                if (p != nullptr && !p->sym->is_static && automatic(*p))
                    fields += std::string(fields.empty() ? "" : "; ") + "__" + p->sym->name + " = " + (p->init != nullptr ? convert(p->init, p->type) : default_text(p->type));
            }
            std::string inherit;
            if (!base.empty()) {
                std::string args;
                const bool explicit_base = call != nullptr && !kind.ends_with(":implicit");
                for (std::size_t i = 0; explicit_base && i < call->args.size(); ++i) args += (i ? ", " : "") + expr(call->args[i]);
                inherit = "inherit " + base + "(" + args + ")";
            }
            std::string both = inherit;
            if (!fields.empty()) both += std::string(both.empty() ? "" : "; ") + fields;
            line(head + "{ " + both + (both.empty() ? "" : " ") + "}" + (stmts.empty() ? "" : " then"));
        }
        if (!stmts.empty()) {
            ++depth_;
            statements(stmts, true);
            --depth_;
        }
    }

    void member(const ir::ClassDecl& c, ir::Node* m) {
        if (const auto* d = ir::get<ir::MethodDecl>(m)) {
            const std::string kind = d->kind.value_or("method");
            if (kind == "ctor" || kind == "static_init" || kind == "static_ctor") return;
            if (kind != "method") decline("a " + kind + " member");
            method(c, *d);
        } else if (const auto* p = ir::get<ir::Property>(m)) {
            property(c, *p);
        } else if (const auto* f = ir::get<ir::FieldDecl>(m)) {
            (void)f;   // (fields are declared at the top of the class, statics in the companion)
        } else if (ir::is<ir::ClassDecl>(m)) {
            // (nested types are written after the class)
        } else {
            decline(std::string("a member of kind ") + std::string(ir::kind_name(*m)));
        }
    }

    void method(const ir::ClassDecl& c, const ir::MethodDecl& d) {
        if (has(d.mods, "async") || has(d.mods, "iterator")) decline("an async or iterator method");
        const std::string generic = tparams_text(d.tparams, d.typeparams);
        const std::string name = ident(d.name.value_or("?"));
        const bool is_static = d.sym && d.sym->is_static;
        const bool is_abstract = has(d.mods, "abstract");
        const bool is_virtual = has(d.mods, "virtual");
        const bool is_override = has(d.mods, "override");
        const std::string self = is_static ? std::string() : "this.";
        const std::string priv = has(d.mods, "private") ? "private " : "";
        if (is_abstract) {
            line("abstract " + name + ": " + signature(d));
            return;
        }
        if (is_virtual) line("abstract " + name + ": " + signature(d));
        const std::string head = std::string(is_static ? "static member " : is_virtual ? "default " : is_override ? "override " : "member ") + priv + (is_static ? "" : "this.") + name + generic +
                                 "(" + param_list(d) + ") : " + type_text(d.ret) + " =";
        (void)self;
        line(head);
        ++depth_;
        flagged_ = false;
        ret_type_ = d.ret;
        body(d, false);
        --depth_;
        (void)c;
    }

    void property(const ir::ClassDecl& c, const ir::Property& p) {
        if (!p.params.empty()) decline("an indexer");
        const bool is_static = p.sym->is_static;
        const std::string name = ident(p.sym->name);
        if (is_static && automatic(p)) {   // (the value is in the companion; the class forwards)
            const std::string companion = flat(c.qname.value_or("")) + "__S." + name;
            line("static member " + name + " with get () : " + type_text(p.type) + " = " + companion + " and set (v: " + type_text(p.type) + ") : unit = " + companion + " <- v");
            return;
        }
        const bool is_abstract = has(p.mods, "abstract");
        const bool is_virtual = has(p.mods, "virtual");
        const bool is_override = has(p.mods, "override");
        const std::string type = type_text(p.type);
        if (is_abstract) {
            line("abstract " + name + ": " + type + " with " + accessors_text(p));
            return;
        }
        if (is_virtual) line("abstract " + name + ": " + type + " with " + accessors_text(p));
        line(std::string(is_static ? "static member " : is_virtual ? "default this." : is_override ? "override this." : "member this.") + name);
        ++depth_;
        bool first = true;
        for (const ir::Node* a : p.accessors) {
            const auto* d = ir::get<ir::MethodDecl>(a);
            const std::string kind = d->kind.value_or("get");
            const bool auto_body = !ir::present(d->body);
            const std::string lead = first ? "with " : "and ";
            first = false;
            if (kind == "get") {
                line(lead + "get () : " + type + " =");
                ++depth_;
                if (auto_body) {
                    line(is_static ? flat(c.qname.value_or("")) + "__S." + ident(p.sym->name) : "this.__" + p.sym->name);
                } else {
                    flagged_ = false;
                    ret_type_ = p.type;
                    body(*d, false);
                }
                --depth_;
            } else if (kind == "set") {
                line(lead + "set (value: " + type + ") : unit =");
                ++depth_;
                if (auto_body) {
                    line((is_static ? flat(c.qname.value_or("")) + "__S." + ident(p.sym->name) : "this.__" + p.sym->name) + " <- value");
                } else {
                    flagged_ = false;
                    ret_type_ = ir::TypeP();
                    body(*d, false);
                }
                --depth_;
            } else {
                decline("an accessor " + kind);
            }
        }
        --depth_;
    }

    // `interface I with` for the class's own interfaces: each member forwards to the public one
    void interface_impls(const ir::ClassDecl& c) {
        for (const ir::TypeP& t : c.implements) {
            const auto* k = class_of(t);
            if (k == nullptr) continue;
            if (!classes_.count(k->name)) decline("the library interface " + k->name + " (a class that implements it)");
            const ir::ClassDecl& iface = *classes_.at(k->name);
            if (iface.kind.value_or("") != "interface") continue;
            line("interface " + full(k->name) + " with");
            ++depth_;
            bool any = false;
            for (const ir::Node* m : iface.members) {
                if (const auto* d = ir::get<ir::MethodDecl>(m)) {
                    std::string params, args;
                    for (std::size_t i = 0; i < d->params.size(); ++i) {
                        const auto* p = ir::get<ir::Param>(d->params[i]);
                        params += (i ? ", " : "") + ident(p->sym->name) + ": " + type_text(p->type);
                        args += (i ? ", " : "") + ident(p->sym->name);
                    }
                    line("member this." + ident(d->name.value_or("?")) + "(" + params + ") : " + type_text(d->ret) + " = this." + ident(d->name.value_or("?")) + "(" + args + ")");
                    any = true;
                } else if (const auto* p = ir::get<ir::Property>(m)) {
                    const std::string name = ident(p->sym->name);
                    line("member this." + name + " = this." + name);
                    any = true;
                }
            }
            if (!any) line("member this.__none = 0");
            --depth_;
        }
    }

    void find_main(const ir::Unit& unit, std::string& call) {
        if (!call.empty()) return;
        for (ir::Node* type : unit.types) {
            const auto* c = ir::get<ir::ClassDecl>(type);
            if (c == nullptr) continue;
            for (ir::Node* m : c->members) {
                const auto* d = ir::get<ir::MethodDecl>(m);
                if (d == nullptr || !d->sym || !d->sym->is_static || (d->name != "Main" && d->name != "main") || d->params.size() > 1) continue;
                const std::string target = full(c->qname.value_or("")) + ".Main" + (d->params.empty() ? "()" : "(argv)");
                call = is_void(d->ret) ? target + "\n0" : target;
                return;
            }
        }
    }

    // ---- bodies
    void body(const ir::MethodDecl& d, bool unit_result) {
        std::vector<ir::Node*> stmts = ir::statements(d.body);
        if (stmts.size() == 1)
            if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
        loops_.clear();
        // a local a lambda uses is captured by the closure: F# does not let a closure capture a `let mutable`, so such a local is a plain `let` (and may not be assigned)
        captured_locals_.clear();
        std::set<std::string> assigned_names;
        for (ir::Node* st : stmts)
            for (ir::Node* x : ir::walk(st)) {
                if (const auto* lam = ir::get<ir::Lambda>(x))
                    for (ir::Node* y : ir::walk(lam->body))
                        if (const auto* nm = ir::get<ir::Name>(y); nm != nullptr && nm->sym && nm->sym->kind == ir::SymKind::Local) captured_locals_.insert(nm->sym->name);
                ir::Node* target = nullptr;
                if (const auto* a = ir::get<ir::Assign>(x)) target = a->target;
                else if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                if (const auto* nm = target != nullptr ? ir::get<ir::Name>(target) : nullptr; nm != nullptr && nm->sym) assigned_names.insert(nm->sym->name);
            }
        for (const std::string& n : captured_locals_)
            if (assigned_names.count(n)) decline("a variable a lambda captures and the program assigns (F# would need a reference cell)");
        // F# parameters are immutable: one the body assigns (or steps) is copied into a mutable of the same name first
        for (ir::Node* pn : d.params) {
            const auto* p = ir::get<ir::Param>(pn);
            bool assigned = false;
            for (ir::Node* s : stmts) {
                for (ir::Node* x : ir::walk(s)) {
                    ir::Node* target = nullptr;
                    if (const auto* a = ir::get<ir::Assign>(x)) target = a->target;
                    else if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                    while (target != nullptr && ir::is<ir::Select>(target) && ir::get<ir::Select>(target)->obj != nullptr) target = ir::get<ir::Select>(target)->obj;   // (a field of a struct parameter)
                    const auto* name = target != nullptr ? ir::get<ir::Name>(target) : nullptr;
                    if (name != nullptr && name->sym && (name->sym == p->sym || name->sym->name == p->sym->name)) assigned = true;
                }
                if (assigned) break;
            }
            if (assigned) line("let mutable " + ident(p->sym->name) + " = " + ident(p->sym->name));
        }
        const bool result = !unit_result && !is_void(ret_type_);
        // a return that is not the last statement of the body needs the flags
        int returns = 0;
        for (ir::Node* s : stmts)
            for (ir::Node* x : ir::walk(s))
                if (ir::is<ir::Return>(x)) ++returns;
        const bool tail = !stmts.empty() && ir::is<ir::Return>(stmts.back());
        flagged_ = returns > (tail ? 1 : 0);
        if (flagged_) {
            if (result) line("let mutable __r : " + type_text(ret_type_) + " = Unchecked.defaultof<" + type_text(ret_type_) + ">");
            line("let mutable __ret = false");
        }
        if (stmts.empty() || (stmts.size() == 1 && ir::is<ir::Empty>(stmts[0]))) {
            line(result ? default_text(ret_type_) : "()");
            return;
        }
        if (!flagged_ && tail) {
            std::vector<ir::Node*> head(stmts.begin(), stmts.end() - 1);
            if (!head.empty()) statements(head, true);
            const auto* r = ir::get<ir::Return>(stmts.back());
            line(r->expr != nullptr ? convert(r->expr, ret_type_) : "()");
            return;
        }
        statements(stmts, true);
        if (flagged_) {
            line(result ? "__r" : "()");
        } else if (result) {
            // a method that ends without a return throws or loops: its value is never read
            line("Unchecked.defaultof<" + type_text(ret_type_) + ">");
        } else {
            line("()");
        }
    }

    // The condition that says control is still flowing: not returned, not broken out of, not continued.
    std::string flowing() {
        std::string c;
        if (flagged_) c += "not __ret";
        if (!loops_.empty()) {
            const Loop& l = loops_.back();
            if (l.brk) c += std::string(c.empty() ? "" : " && ") + "not __brk" + std::to_string(l.id);
            c += std::string(c.empty() ? "" : " && ") + "not __cont" + std::to_string(l.id);
        }
        return c;
    }

    // Whether the statement holds a jump that leaves it: a return, or a break or continue of the loop it is in.
    bool jumps(ir::Node* s, int loop_depth = 0) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s)) return true;
        if (ir::is<ir::Break>(s)) return loop_depth == 0 && !in_switch_;
        if (ir::is<ir::Continue>(s)) return loop_depth == 0;
        if (ir::is<ir::While>(s) || ir::is<ir::DoWhile>(s) || ir::is<ir::For>(s) || ir::is<ir::ForEach>(s)) {
            for (ir::Node* c : ir::children(*s))
                if (jumps(c, loop_depth + 1)) return true;
            return false;
        }
        if (ir::is<ir::ClassDecl>(s) || ir::is<ir::Lambda>(s)) return false;
        for (ir::Node* c : ir::children(*s))
            if (jumps(c, loop_depth)) return true;
        return false;
    }
    bool in_switch_ = false;

    void statements(const std::vector<ir::Node*>& list, bool top) {
        (void)top;
        bool open_guard = false;
        std::size_t emitted = 0;
        for (std::size_t i = 0; i < list.size(); ++i) {
            ir::Node* s = list[i];
            if (ir::is<ir::Empty>(s) || ir::is<ir::Comment>(s)) continue;
            statement(s);
            ++emitted;
            if (i + 1 < list.size() && jumps(s) && !flowing().empty()) {
                // the rest runs only while control flows
                bool rest = false;
                for (std::size_t k = i + 1; k < list.size(); ++k) rest = rest || !(ir::is<ir::Empty>(list[k]) || ir::is<ir::Comment>(list[k]));
                if (!rest) break;
                line("if " + flowing() + " then");
                ++depth_;
                std::vector<ir::Node*> tail(list.begin() + static_cast<std::ptrdiff_t>(i) + 1, list.end());
                statements(tail, false);
                --depth_;
                open_guard = true;
                break;
            }
        }
        (void)open_guard;
        if (emitted == 0) line("()");
        else if (last_is_declaration_) line("()");
        last_is_declaration_ = false;
    }
    bool last_is_declaration_ = false;

    void block(ir::Node* s) {
        std::vector<ir::Node*> list = ir::statements(ir::Suite(s));
        if (list.size() == 1)
            if (const auto* b = ir::get<ir::Block>(list[0])) list = b->stmts;
        statements(list, false);
    }
    void suite_block(const ir::Suite& su) {
        std::vector<ir::Node*> list = ir::statements(su);
        if (list.size() == 1)
            if (const auto* b = ir::get<ir::Block>(list[0])) list = b->stmts;
        statements(list, false);
    }

    void statement(ir::Node* s) {
        last_is_declaration_ = false;
        if (const auto* b = ir::get<ir::Block>(s)) {
            statements(b->stmts, false);
        } else if (const auto* l = ir::get<ir::Local>(s)) {
            if (!l->mods.empty()) decline("a local with a modifier");
            line(std::string(captured_locals_.count(l->sym->name) ? "let " : "let mutable ") + ident(l->sym->name) + ": " + type_text(l->type) + " = " + (l->init != nullptr ? convert(l->init, l->type) : default_text(l->type)));
            last_is_declaration_ = true;
        } else if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            expr_statement(e->expr);
        } else if (const auto* i = ir::get<ir::If>(s)) {
            line("if " + condition(i->cond) + " then");
            ++depth_;
            suite_block(i->then);
            --depth_;
            if (ir::present(i->orelse)) {
                line("else");
                ++depth_;
                suite_block(i->orelse);
                --depth_;
            }
        } else if (const auto* w = ir::get<ir::While>(s)) {
            loop(s, nullptr, w->cond, nullptr, w->body, false);
        } else if (const auto* d = ir::get<ir::DoWhile>(s)) {
            loop(s, nullptr, d->cond, nullptr, d->body, true);
        } else if (const auto* f = ir::get<ir::For>(s)) {
            loop(s, f, f->cond, nullptr, f->body, false);
        } else if (const auto* fe = ir::get<ir::ForEach>(s)) {
            foreach_loop(*fe);
        } else if (const auto* sw = ir::get<ir::Switch>(s)) {
            switch_statement(*sw);
        } else if (const auto* r = ir::get<ir::Return>(s)) {
            if (!flagged_) {   // the last statement of the body, written as its value
                line(r->expr != nullptr ? convert(r->expr, ret_type_) : "()");
            } else {
                if (r->expr != nullptr) line("__r <- " + convert(r->expr, ret_type_));
                line("__ret <- true");
            }
        } else if (const auto* br = ir::get<ir::Break>(s)) {
            if (br->label || br->value != nullptr) decline("a labelled break");
            if (in_switch_) return;   // (the end of a case)
            if (loops_.empty()) decline("a break outside a loop");
            line("__brk" + std::to_string(loops_.back().id) + " <- true");
        } else if (const auto* co = ir::get<ir::Continue>(s)) {
            if (co->label) decline("a labelled continue");
            if (loops_.empty()) decline("a continue outside a loop");
            line("__cont" + std::to_string(loops_.back().id) + " <- true");
        } else if (const auto* t = ir::get<ir::Throw>(s)) {
            line(t->expr == nullptr ? std::string("reraise ()") : "raise (" + expr(t->expr) + ")");
        } else if (const auto* tr = ir::get<ir::Try>(s)) {
            try_statement(*tr);
        } else if (ir::is<ir::Empty>(s) || ir::is<ir::Comment>(s)) {
            // nothing
        } else if (const auto* u = ir::get<ir::Unsupported>(s)) {
            decline(u->raw.value_or("a construct the front end does not read"));
        } else {
            decline(std::string("a statement of kind ") + std::string(ir::kind_name(*s)));
        }
    }

    void expr_statement(ir::Node* e) {
        e = strip(e);
        if (const auto* chk = ir::get<ir::Unary>(e); chk != nullptr && chk->overflow && *chk->overflow == ir::Overflow::Trap) decline("checked arithmetic");
        if (const auto* chk = ir::get<ir::Assign>(e); chk != nullptr && chk->overflow && *chk->overflow == ir::Overflow::Trap) decline("checked arithmetic");
        if (const auto* a = ir::get<ir::Assign>(e)) {
            line(assignment(*a));
        } else if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) {
            line(place(u->x) + " <- " + step(*u));
        } else if (const auto* c = ir::get<ir::Call>(e)) {
            const std::string text = expr(e);
            line(is_void(e->type) ? text : text + " |> ignore");
            (void)c;
        } else if (ir::is<ir::New>(e)) {
            line(expr(e) + " |> ignore");
        } else {
            decline(std::string("an expression statement of kind ") + std::string(ir::kind_name(*e)));
        }
    }

    std::string condition(ir::Node* c) { return expr(c); }

    void loop(ir::Node* s, const ir::For* f, ir::Node* cond, void*, const ir::Suite& body_suite, bool do_while) {
        Loop l{next_++, false};
        // does a break target this loop?
        std::function<bool(ir::Node*, int)> finds = [&](ir::Node* x, int depth) {
            if (x == nullptr) return false;
            if (ir::is<ir::Break>(x)) return depth == 0;
            if (ir::is<ir::While>(x) || ir::is<ir::DoWhile>(x) || ir::is<ir::For>(x) || ir::is<ir::ForEach>(x) || ir::is<ir::Switch>(x)) {
                for (ir::Node* c : ir::children(*x))
                    if (finds(c, depth + 1)) return true;
                return false;
            }
            for (ir::Node* c : ir::children(*x))
                if (finds(c, depth)) return true;
            return false;
        };
        for (ir::Node* st : ir::statements(body_suite)) l.brk = l.brk || finds(st, 0);
        if (f != nullptr) {
            for (ir::Node* i : f->init) {
                if (ir::is<ir::Local>(i)) statement(i);
                else expr_statement(i);
            }
        }
        if (l.brk) line("let mutable __brk" + std::to_string(l.id) + " = false");
        std::string guard;
        if (l.brk) guard += " && not __brk" + std::to_string(l.id);
        if (flagged_) guard += " && not __ret";
        if (do_while) {
            line("let mutable __do" + std::to_string(l.id) + " = true");
            line("while __do" + std::to_string(l.id) + " do");
        } else {
            line("while " + (cond != nullptr ? condition(cond) : std::string("true")) + guard + " do");
        }
        ++depth_;
        loops_.push_back(l);
        line("let mutable __cont" + std::to_string(l.id) + " = false");
        suite_block(body_suite);
        if (f != nullptr && !f->update.empty()) {
            std::string g = std::string(flagged_ ? "not __ret" : "");
            if (l.brk) g += std::string(g.empty() ? "" : " && ") + "not __brk" + std::to_string(l.id);
            if (!g.empty()) {
                line("if " + g + " then");
                ++depth_;
            }
            for (ir::Node* u : f->update) expr_statement(u);
            if (!g.empty()) --depth_;
        }
        if (do_while) {
            std::string g = std::string(flagged_ ? "not __ret && " : "") + (l.brk ? "not __brk" + std::to_string(l.id) + " && " : "");
            line("__do" + std::to_string(l.id) + " <- " + g + "(" + condition(cond) + ")");
        }
        loops_.pop_back();
        --depth_;
        (void)s;
    }

    void foreach_loop(const ir::ForEach& fe) {
        const auto* v = ir::get<ir::Local>(fe.var);
        Loop l{next_++, false};
        std::function<bool(ir::Node*, int)> finds = [&](ir::Node* x, int depth) {
            if (x == nullptr) return false;
            if (ir::is<ir::Break>(x)) return depth == 0;
            if (ir::is<ir::While>(x) || ir::is<ir::DoWhile>(x) || ir::is<ir::For>(x) || ir::is<ir::ForEach>(x) || ir::is<ir::Switch>(x)) {
                for (ir::Node* c : ir::children(*x))
                    if (finds(c, depth + 1)) return true;
                return false;
            }
            for (ir::Node* c : ir::children(*x))
                if (finds(c, depth)) return true;
            return false;
        };
        l.brk = finds(fe.body, 0);
        if (l.brk) line("let mutable __brk" + std::to_string(l.id) + " = false");
        // a non-generic collection (Enum.GetValues) gives objects: they are cast to the loop variable's type
        const bool untyped = !(fe.iterable->type && std::get_if<ir::ArrayType>(&fe.iterable->type->body)) && v->type && !is_void(v->type) && is_enum(v->type);
        line("for " + ident(v->sym->name) + " in " + (untyped ? "(" + expr(fe.iterable) + " |> Seq.cast<" + type_text(v->type) + ">)" : expr(fe.iterable)) + " do");
        ++depth_;
        loops_.push_back(l);
        line("let mutable __cont" + std::to_string(l.id) + " = false");
        std::string g = std::string(flagged_ ? "not __ret" : "");
        if (l.brk) g += std::string(g.empty() ? "" : " && ") + "not __brk" + std::to_string(l.id);
        if (!g.empty()) {   // (an F# for-in has no exit: the rest of the iterations do nothing)
            line("if " + g + " then");
            ++depth_;
        }
        block(fe.body);
        if (!g.empty()) --depth_;
        loops_.pop_back();
        --depth_;
    }

    void switch_statement(const ir::Switch& sw) {
        if (sw.lifted) decline("a switch over a nullable");
        line("match " + expr(sw.expr) + " with");
        const bool saved = in_switch_;
        in_switch_ = true;
        std::string labels;
        bool has_default = false;
        for (std::size_t i = 0; i < sw.cases.size(); ++i) {
            const auto* c = ir::get<ir::Case>(sw.cases[i]);
            if (!c->ranges.empty() || c->null_label) decline("a case range or null case");
            for (const ir::Node* l : c->labels) labels += std::string(labels.empty() ? "" : " | ") + pattern(l, sw.expr->type);
            if (c->is_default) {
                labels += std::string(labels.empty() ? "" : " | ") + "_";
                has_default = true;
            }
            std::vector<ir::Node*> body_list = c->body;
            if (body_list.empty() && i + 1 < sw.cases.size()) continue;   // (stacked labels)
            // the case ends in break (dropped), return, throw or continue; anything else falls through
            while (!body_list.empty() && (ir::is<ir::Empty>(body_list.back()))) body_list.pop_back();
            if (!body_list.empty()) {
                ir::Node* last = body_list.back();
                const bool ends = ir::is<ir::Break>(last) || ir::is<ir::Return>(last) || ir::is<ir::Throw>(last) || ir::is<ir::Continue>(last);
                if (!ends && i + 1 < sw.cases.size()) decline("a switch section that falls through");
                if (const auto* b = ir::get<ir::Block>(last); b != nullptr && !b->stmts.empty()) {
                    const ir::Node* in = b->stmts.back();
                    if (!(ir::is<ir::Break>(in) || ir::is<ir::Return>(in) || ir::is<ir::Throw>(in) || ir::is<ir::Continue>(in)) && i + 1 < sw.cases.size()) decline("a switch section that falls through");
                }
            }
            line("| " + labels + " ->");
            labels.clear();
            ++depth_;
            statements(body_list, false);
            --depth_;
        }
        if (!has_default) line("| _ -> ()");
        in_switch_ = saved;
    }

    std::string pattern(const ir::Node* label, const ir::TypeP& type) {
        ir::Node* l = strip(const_cast<ir::Node*>(label));
        if (const auto* s = ir::get<ir::Select>(l); s != nullptr && s->sym && s->sym->kind == ir::SymKind::EnumConst)
            return full(s->sym->owner.value_or("")) + "." + ident(s->sym->name);
        return literal_for(l, type);
    }

    void try_statement(const ir::Try& t) {
        if (!t.resources.empty()) decline("a using statement");
        if (t.fault_body != nullptr) decline("a fault block");
        const bool fin = t.finally_body != nullptr;
        if (fin) {
            line("try");
            ++depth_;
        }
        if (!t.catches.empty()) {
            line("try");
            ++depth_;
        }
        block(t.body);
        if (!t.catches.empty()) {
            --depth_;
            line("with");
            for (const ir::Node* cn : t.catches) {
                const auto* c = ir::get<ir::Catch>(cn);
                if (c->types.size() != 1) decline("a catch of several types");
                const std::string type = type_text(c->types[0]);
                std::string pat = "| :? " + type;
                if (c->sym) pat += " as " + ident(c->sym->name);
                if (c->filter != nullptr) pat += " when " + expr(c->filter);
                line(pat + " ->");
                ++depth_;
                block(c->body);
                --depth_;
            }
        }
        if (fin) {
            --depth_;
            line("finally");
            ++depth_;
            block(t.finally_body);
            --depth_;
        }
    }

    // ---- expressions
    // `x` written as a value of `type`: a number is converted, nothing else.
    std::string convert(ir::Node* x, const ir::TypeP& type) {
        ir::Node* e = strip(x);
        // a literal is written in the type it is wanted in
        if (const auto* l = ir::get<ir::Lit>(e); l != nullptr && is_numeric(type) && !std::holds_alternative<std::string>(l->value) && !std::holds_alternative<std::monostate>(l->value))
            if (is_numeric(e->type) && !(is_char(type) != is_char(e->type))) return literal_for(e, type);
        const std::string text = expr(x);
        return conv(text, e->type, type);
    }

    std::string conv(const std::string& text, const ir::TypeP& from, const ir::TypeP& to) {
        if (!to || !from) return text;
        if (prim_of(to) && prim_of(from) && is_numeric(to) && is_numeric(from)) {
            const std::string t = prim_text(*prim_of(to)), f = prim_text(*prim_of(from));
            if (t == f) return text;
            return t + " (" + text + ")";
        }
        if (class_of(to) && class_of(to)->name == "System.Object" && prim_of(from)) return "box (" + text + ")";
        if (class_of(to) && class_of(from) && class_of(to)->name != class_of(from)->name && class_of(to)->name != "System.String") {
            if (class_of(to)->name == "System.Object") return "box (" + text + ")";
            if (classes_.count(class_of(to)->name) && classes_.count(class_of(from)->name)) return "(" + text + " :> " + type_text(to) + ")";   // an upcast
        }
        return text;
    }

    std::string literal_for(ir::Node* e, const ir::TypeP& type) {
        const auto* l = ir::get<ir::Lit>(e);
        if (l == nullptr) decline("a case label that is not a constant");
        if (const auto* s = std::get_if<std::string>(&l->value)) {
            if (is_float(type) || is_float(e->type)) {   // a non-finite float is kept as text
                const bool single = prim_of(type) ? prim_of(type)->prim == ir::Prim::F32 : prim_of(e->type)->prim == ir::Prim::F32;
                const std::string low = text::lower(*s);
                const std::string word = low.find("nan") != std::string::npos ? "nan" : "infinity";
                return (low.find('-') != std::string::npos ? "(-" : "(") + word + (single ? "f" : "") + ")";
            }
            if (is_char(type) || is_char(e->type)) return char_text(static_cast<char16_t>(s->empty() ? 0 : static_cast<unsigned char>((*s)[0])));   // (a character held as its text)
            return string_text(*s);
        }
        if (std::holds_alternative<bool>(l->value)) return std::get<bool>(l->value) ? "true" : "false";
        if (std::holds_alternative<std::monostate>(l->value)) return "null";
        const ir::PrimType* p = prim_of(type);
        if (p == nullptr) p = prim_of(e->type);
        if (p == nullptr) decline("a number of no type");
        if (const double* d = std::get_if<double>(&l->value)) return float_text(*d, p->prim);
        std::int64_t v = 0;
        bool is_unsigned_value = false;
        if (const auto* i = std::get_if<std::int64_t>(&l->value)) v = *i;
        else {
            v = static_cast<std::int64_t>(std::get<std::uint64_t>(l->value));
            is_unsigned_value = true;
        }
        const std::string n = is_unsigned_value ? std::to_string(static_cast<std::uint64_t>(v)) : std::to_string(v);
        std::string out;
        switch (p->prim) {
            case ir::Prim::I8: out = n + "y"; break;
            case ir::Prim::U8: out = n + "uy"; break;
            case ir::Prim::I16: out = n + "s"; break;
            case ir::Prim::U16:
                if (p->encoding) return char_text(static_cast<char16_t>(v));
                out = n + "us";
                break;
            case ir::Prim::I32: out = n; break;
            case ir::Prim::U32: out = n + "u"; break;
            case ir::Prim::I64: out = n + "L"; break;
            case ir::Prim::U64: out = n + "UL"; break;
            case ir::Prim::F32: return std::to_string(v) + ".0f";
            case ir::Prim::F64: return std::to_string(v) + ".0";
            default: decline("a number of this width");
        }
        return v < 0 && !is_unsigned_value ? "(" + out + ")" : out;
    }

    static std::string float_text(double v, ir::Prim prim) {
        if (std::isnan(v)) return prim == ir::Prim::F32 ? "nanf" : "nan";
        if (std::isinf(v)) return v > 0 ? (prim == ir::Prim::F32 ? "infinityf" : "infinity") : (prim == ir::Prim::F32 ? "-infinityf" : "-infinity");
        std::string s = prim == ir::Prim::F32 ? std::format("{}", static_cast<float>(v)) : std::format("{}", v);
        if (s.find_first_of(".eE") == std::string::npos) s += ".0";
        if (prim == ir::Prim::F32) s += "f";
        return v < 0 ? "(" + s + ")" : s;
    }

    static std::string char_text(char16_t u) {
        switch (u) {
            case u'\n': return "'\\n'";
            case u'\r': return "'\\r'";
            case u'\t': return "'\\t'";
            case u'\\': return "'\\\\'";
            case u'\'': return "'\\''";
            default: break;
        }
        if (u >= 0x20 && u < 0x7f) return std::string("'") + static_cast<char>(u) + "'";
        return std::format("'\\u{:04X}'", static_cast<unsigned>(u));
    }

    static std::string string_text(const std::string& utf8) {
        std::string out = "\"";
        for (std::size_t i = 0; i < utf8.size();) {
            const unsigned char c = static_cast<unsigned char>(utf8[i]);
            char32_t cp = c;
            std::size_t len = 1;
            if (c >= 0xF0) cp = c & 0x07, len = 4;
            else if (c >= 0xE0) cp = c & 0x0F, len = 3;
            else if (c >= 0xC0) cp = c & 0x1F, len = 2;
            if (len > 1 && i + len <= utf8.size())
                for (std::size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3F);
            else len = 1;
            i += len;
            const auto unit = [&](char16_t u) {
                switch (u) {
                    case u'\n': out += "\\n"; break;
                    case u'\r': out += "\\r"; break;
                    case u'\t': out += "\\t"; break;
                    case u'"': out += "\\\""; break;
                    case u'\\': out += "\\\\"; break;
                    default:
                        if (u >= 0x20 && u < 0x7f) out += static_cast<char>(u);
                        else out += std::format("\\u{:04X}", static_cast<unsigned>(u));
                }
            };
            if (cp >= 0x10000) {
                cp -= 0x10000;
                unit(static_cast<char16_t>(0xD800 + (cp >> 10)));
                unit(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
            } else {
                unit(static_cast<char16_t>(cp));
            }
        }
        return out + "\"";
    }

    // The place an assignment writes.
    std::string place(ir::Node* t) {
        t = strip(t);
        if (const auto* n = ir::get<ir::Name>(t)) return ident(n->sym->name);
        if (ir::is<ir::Select>(t) || ir::is<ir::Index>(t)) return expr(t);
        decline(std::string("an assignment to a ") + std::string(ir::kind_name(*t)));
    }

    std::string step(const ir::Unary& u) {
        const std::string current = expr(u.x);
        const ir::TypeP type = strip(u.x)->type;
        const std::string op = u.op == "++" ? "+" : "-";
        if (is_char(type)) return "char (int (" + current + ") " + op + " 1)";
        const auto* p = prim_of(type);
        if (p == nullptr || !is_numeric(type)) decline("an increment of a non-number");
        ir::Lit one{.value = std::int64_t{1}};
        ir::Node lit;
        lit.kind = ir::Kind(std::in_place_type<ir::Lit>, one);
        lit.type = type;
        return "(" + current + " " + op + " " + literal_for(&lit, type) + ")";
    }

    std::string assignment(const ir::Assign& a) {
        if (a.sym || a.via || a.lift != ir::Lift::None) decline("an assignment through an accessor or a user operator");
        const ir::TypeP target_type = strip(a.target)->type;
        const std::string target = place(a.target);
        if (!a.op) return target + " <- " + convert(a.value, target_type);
        const std::string op = binary_op(*a.op, target_type);
        // computed in the wider of the two types and converted back
        const ir::TypeP vt = strip(a.value)->type;
        ir::TypeP wide = target_type;
        if (is_numeric(target_type) && is_numeric(vt) && rank_of(vt) > rank_of(target_type)) wide = vt;
        if (is_char(target_type)) wide = ir::i32_type();   // (a char is a number only through int)
        if (*a.op == "<<" || *a.op == ">>" || *a.op == ">>>") {
            return target + " <- " + conv("(" + conv(expr(a.target), target_type, target_type) + " " + op + " " + conv(expr(a.value), vt, ir::i32_type()) + ")", target_type, target_type);
        }
        if (is_string(target_type)) return target + " <- " + target + " + " + string_part(a.value);
        const std::string left = conv(expr(a.target), target_type, wide);
        const std::string right = conv(expr(a.value), vt, wide);
        return target + " <- " + conv("(" + left + " " + op + " " + right + ")", wide, target_type);
    }

    static std::string binary_op(const std::string& op, const ir::TypeP& t) {
        if (op == "==") return "=";
        if (op == "!=") return "<>";
        if (op == "&") return is_bool_type(t) ? "&&" : "&&&";
        if (op == "|") return is_bool_type(t) ? "||" : "|||";
        if (op == "^") return is_bool_type(t) ? "<>" : "^^^";
        if (op == "<<") return "<<<";
        if (op == ">>" || op == ">>>") return ">>>";
        return op;
    }
    static bool is_bool_type(const ir::TypeP& t) {
        const auto* p = prim_of(t);
        return p != nullptr && p->prim == ir::Prim::Bool;
    }

    std::string string_part(ir::Node* part) {
        const ir::TypeP t = strip(part)->type;
        if (is_string(t)) return expr(part);
        return "System.String.Concat(box (" + expr(part) + "))";
    }

    std::string args_text(const std::vector<ir::Node*>& args, const ir::SymP& sym) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const ir::TypeP want = sym && i < sym->params.size() ? sym->params[i] : ir::TypeP();
            ir::Node* inner = strip(args[i]);
            while (const auto* ic = ir::get<ir::Cast>(inner)) inner = strip(ic->x);   // (a number converted to an enum by C#)
            const auto* lit = ir::get<ir::Lit>(inner);
            const auto* wc = class_of(want);
            if (wc != nullptr && lit != nullptr && is_numeric(inner->type) && wc->name != "System.Object" && !classes_.count(wc->name))
                out += std::string(i ? ", " : "") + "Unchecked.defaultof<" + type_text(want) + ">";   // (an enum's default argument: its zero)
            else
                out += (i ? ", " : "") + (want && !std::holds_alternative<ir::TypeVarType>(want->body) ? convert(args[i], want) : expr(args[i]));
        }
        return out;
    }

    std::string expr(ir::Node* n) {
        if (n == nullptr) return "()";
        if (const auto* l = ir::get<ir::Lit>(n)) return literal_for(n, n->type);
        if (const auto* nm = ir::get<ir::Name>(n)) return ident(nm->sym->name);
        if (const auto* lam = ir::get<ir::Lambda>(n)) {
            ir::Node* value = lam->body;
            if (const auto* b = ir::get<ir::Block>(value)) {   // one statement: its value
                std::vector<ir::Node*> st = b->stmts;
                if (st.size() == 2)
                    if (const auto* r = ir::get<ir::Return>(st[1]); r != nullptr && r->expr == nullptr) st.pop_back();   // (the return of a void lambda)
                if (st.size() != 1) decline("a lambda with a block body of several statements");
                if (const auto* r = ir::get<ir::Return>(st[0]); r != nullptr && r->expr != nullptr) value = r->expr;
                else if (const auto* es = ir::get<ir::ExprStmt>(st[0])) value = es->expr;
                else decline("a lambda with a block body");
            }
            std::string ps;
            for (const ir::Node* pn : lam->params) {
                const auto* p = ir::get<ir::Param>(pn);
                ps += std::string(ps.empty() ? "" : " ") + "(" + ident(p->sym->name) + ": " + type_text(p->type) + ")";
            }
            return type_text(n->type) + "(fun " + (ps.empty() ? std::string("()") : ps) + " -> " + expr(value) + ")";
        }
        if (const auto* mr = ir::get<ir::MethodRef>(n)) {   // a method group: the delegate is made from the method
            if (!mr->sym || mr->mode.value_or("invoke") != "invoke") decline("a method group that is not a plain method");
            const std::string owner = mr->sym->is_static || mr->target == nullptr || ir::is<ir::TypeName>(mr->target) ? type_text(mr->target ? mr->target->type : ir::TypeP()) : expr(mr->target);
            return type_text(n->type) + "(" + owner + "." + ident(mr->sym->name) + ")";
        }
        if (ir::is<ir::This>(n)) return "this";
        if (const auto* cl = ir::get<ir::ClassLit>(n)) return "typeof<" + type_text(cl->of) + ">";
        if (ir::is<ir::Super>(n)) return "base";
        if (const auto* t = ir::get<ir::TypeName>(n)) {
            (void)t;
            if (const auto* c = class_of(n->type)) return full(c->name);
            decline("a type used as a value");
        }
        if (const auto* s = ir::get<ir::Select>(n)) return select(n, *s);
        if (const auto* p = ir::get<ir::Paren>(n)) return "(" + expr(p->x) + ")";
        if (const auto* c = ir::get<ir::Call>(n)) return call(n, *c);
        if (const auto* nw = ir::get<ir::New>(n)) {
            if (nw->body != nullptr) decline("an anonymous class");
            const auto* k = class_of(n->type);
            if (k == nullptr) decline("a new of something that is not a class");
            return full(k->name) + (k->args.empty() ? "" : "<" + type_args(k->args) + ">") + "(" + args_text(nw->args, nw->sym) + ")";
        }
        if (const auto* na = ir::get<ir::NewArray>(n)) return new_array(n, *na);
        if (const auto* ix = ir::get<ir::Index>(n)) {
            const std::vector<ir::Node*> idx = ir::statements(ix->index);
            if (idx.size() != 1) decline("an index of several arguments");
            return expr(ix->arr) + ".[" + conv(expr(idx[0]), idx[0]->type, ir::i32_type()) + "]";
        }
        if (const auto* ln = ir::get<ir::Length>(n)) return expr(ln->arr) + ".Length";
        if (const auto* u = ir::get<ir::Unary>(n)) return unary(n, *u);
        if (const auto* b = ir::get<ir::Binary>(n)) return binary(n, *b);
        if (const auto* cc = ir::get<ir::Concat>(n)) {
            std::string out;
            for (std::size_t i = 0; i < cc->parts.size(); ++i) out += (i ? " + " : "") + string_part(cc->parts[i]);
            if (cc->parts.size() == 1) out = "\"\" + " + out;
            return "(" + out + ")";
        }
        if (const auto* c = ir::get<ir::Cond>(n)) return "(if " + expr(c->cond) + " then " + convert(c->then, n->type) + " else " + convert(c->orelse, n->type) + ")";
        if (const auto* c = ir::get<ir::Cast>(n)) return cast(n, *c);
        if (const auto* io = ir::get<ir::InstanceOf>(n)) {
            if (io->binding != nullptr) decline("a pattern variable");
            return "(" + expr(io->x) + " :? " + type_text(io->test) + ")";
        }
        if (const auto* a = ir::get<ir::Assign>(n)) {
            (void)a;
            decline("an assignment used as a value");
        }
        if (const auto* u = ir::get<ir::Unsupported>(n)) decline(u->raw.value_or("a construct the front end does not read"));
        decline(std::string("an expression of kind ") + std::string(ir::kind_name(*n)));
    }

    std::string type_args(const std::vector<ir::TypeP>& args) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + type_text(args[i]);
        return out;
    }

    std::string select(ir::Node* n, const ir::Select& s) {
        const std::string owner = s.sym ? s.sym->owner.value_or("") : std::string();
        const std::string name = ident(s.sym->name);
        const bool is_static = s.sym->is_static || (s.obj != nullptr && ir::is<ir::TypeName>(s.obj));
        if (s.sym->kind == ir::SymKind::EnumConst) return full(owner) + "." + name;
        if (is_static) {
            if (classes_.count(owner)) {
                const bool field = s.sym->kind == ir::SymKind::Field;
                return field ? full(owner) + "__S." + name : full(owner) + "." + name;   // a static field lives in the companion, a property on the class
            }
            return owner + "." + name;   // a library constant (System.Int32.MaxValue)
        }
        if (s.obj == nullptr) return "this." + name;
        (void)n;
        return expr(s.obj) + "." + name;
    }

    std::string call(ir::Node* n, const ir::Call& c) {
        if (!c.sym || c.form == ir::CallForm::Indirect) decline("a call through a delegate");
        const std::string owner = c.sym->owner.value_or("");
        const std::string name = ident(c.sym->name);
        const std::string args = args_text(c.args, c.sym);
        std::string text;
        if (c.sym->is_static || (c.target != nullptr && ir::is<ir::TypeName>(c.target))) {
            text = (classes_.count(owner) ? full(owner) : owner) + "." + name + "(" + args + ")";
        } else if (c.target == nullptr) {
            text = "this." + name + "(" + args + ")";
        } else {
            text = (ir::is<ir::Lit>(strip(c.target)) ? "(" + expr(c.target) + ")" : expr(c.target)) + "." + name + "(" + args + ")";
        }
        (void)n;
        return text;
    }

    std::string new_array(ir::Node* n, const ir::NewArray& na) {
        const auto* a = n->type ? std::get_if<ir::ArrayType>(&n->type->body) : nullptr;
        if (a == nullptr) decline("an array of no type");
        if (!na.init.empty()) {
            std::string out = "[| ";
            for (std::size_t i = 0; i < na.init.size(); ++i) out += (i ? "; " : "") + convert(na.init[i], a->elem);
            return out + " |]";
        }
        if (na.dims.size() != 1) decline("an array of several dimensions");
        return "Array.zeroCreate<" + type_text(a->elem) + "> (" + conv(expr(na.dims[0]), na.dims[0]->type, ir::i32_type()) + ")";
    }

    std::string unary(ir::Node* n, const ir::Unary& u) {
        if (u.overflow && *u.overflow == ir::Overflow::Trap) decline("checked arithmetic");
        if (u.lift != ir::Lift::None) decline("a lifted operator");
        if (u.op == "++" || u.op == "--") decline("an increment used as a value");
        const std::string x = expr(u.x);
        if (u.op == "!") return "(not (" + x + "))";
        if (u.op == "~") return "(~~~" + conv(x, strip(u.x)->type, n->type) + ")";
        if (u.op == "-") return "(-" + conv(x, strip(u.x)->type, n->type) + ")";
        if (u.op == "+") return conv(x, strip(u.x)->type, n->type);
        decline("the unary operator " + u.op);
    }

    std::string binary(ir::Node* n, const ir::Binary& b) {
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic");
        if (b.lift != ir::Lift::None || b.sym || b.op == "??") decline("the operator " + b.op + " as the source meant it");
        const ir::TypeP lt = strip(b.left)->type, rt = strip(b.right)->type;
        const bool comparison = b.op == "==" || b.op == "!=" || b.op == "<" || b.op == ">" || b.op == "<=" || b.op == ">=";
        if (b.op == "&&" || b.op == "||") return "(" + expr(b.left) + " " + b.op + " " + expr(b.right) + ")";
        if (b.op == "==" || b.op == "!=") {
            const bool refs = ((class_of(lt) && !is_string(lt)) || (class_of(rt) && !is_string(rt))) && !is_enum(lt) && !is_enum(rt);
            if (refs && !(is_numeric(lt) && is_numeric(rt))) {
                const std::string eq = "obj.ReferenceEquals(" + expr(b.left) + ", " + expr(b.right) + ")";
                return b.op == "==" ? "(" + eq + ")" : "(not (" + eq + "))";
            }
        }
        if (b.op == "<<" || b.op == ">>" || b.op == ">>>")
            return "(" + conv(expr(b.left), lt, n->type) + " " + binary_op(b.op, n->type) + " " + conv(expr(b.right), rt, ir::i32_type()) + ")";
        ir::TypeP common = n->type;
        if (comparison && is_numeric(lt) && is_numeric(rt)) common = rank_of(lt) >= rank_of(rt) ? lt : rt;
        if (comparison && is_numeric(lt) && is_numeric(rt) && is_char(lt) && is_char(rt)) common = lt;
        if (comparison && is_numeric(lt) && is_numeric(rt) && (rank_of(lt) == 3 || rank_of(rt) == 3) && !(is_char(lt) && is_char(rt)) && common == lt && rank_of(lt) == 3 && !prim_text(*prim_of(lt)).empty()) {
            if (prim_text(*prim_of(lt)) != "int" && rank_of(rt) == 3) common = ir::i32_type();   // (narrow integers compare as int)
        }
        std::string left = expr(b.left), right = expr(b.right);
        if (is_numeric(common)) {
            left = conv(left, lt, common);
            right = conv(right, rt, common);
            if ((b.op == "==" || b.op == "!=") && is_float(common)) {   // IEEE: NaN is not equal to NaN, which F#'s = says it is
                const std::string t = type_text(common);
                const std::string same = "((fun (x: " + t + ") (y: " + t + ") -> x <= y && x >= y) (" + left + ") (" + right + "))";
                return b.op == "==" ? same : "(not " + same + ")";
            }
        } else if (is_numeric(lt) && is_numeric(rt) && !comparison) {
            // bool and the like: as they are
        }
        const std::string op = binary_op(b.op, is_bool_type(lt) ? lt : common);
        std::string text = "(" + left + " " + op + " " + right + ")";
        if (!comparison && is_numeric(n->type) && is_numeric(common)) text = conv(text, common, n->type);
        return text;
    }

    std::string cast(ir::Node* n, const ir::Cast& c) {
        if (c.overflow && *c.overflow == ir::Overflow::Trap) decline("a checked conversion");
        const ir::TypeP from = strip(c.x)->type, to = n->type;
        const std::string x = expr(c.x);
        if (is_numeric(from) && is_numeric(to)) return "(" + prim_text(*prim_of(to)) + " (" + x + "))";
        if (is_enum(from) && is_numeric(to)) return "(" + prim_text(*prim_of(to)) + " (" + x + "))";
        if (is_numeric(from) && is_enum(to)) return "(enum<" + type_text(to) + "> (" + x + "))";
        if (is_void(to)) return x;
        if (prim_of(to) && !prim_of(from)) return "(unbox<" + type_text(to) + "> (" + x + "))";
        if (prim_of(from) && class_of(to)) return "(box (" + x + "))";
        if (c.conv && *c.conv == ir::ConvKind::TryCast) return "(match " + x + " with | :? " + type_text(to) + " as __t -> __t | _ -> null)";
        if (c.implicit) return x;
        return "(" + x + " :?> " + type_text(to) + ")";
    }

    std::string text_of_char(char16_t u) { return char_text(u); }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Writer writer(units);
    return {{"Program.fs", writer.write()}};
}

}  // namespace cb::translate::backends::fsharp_l2
