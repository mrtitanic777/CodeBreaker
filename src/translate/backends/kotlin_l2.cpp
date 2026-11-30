// cb-unity: alone
// translate/backends/kotlin_l2.cpp -- see kotlin_l2.hpp.
#include "translate/backends/kotlin_l2.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::translate::backends::kotlin_l2 {

namespace {

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }

bool has(const std::vector<std::string>& v, const char* x) { return std::find(v.begin(), v.end(), x) != v.end(); }

bool is_keyword(const std::string& n) {
    static const std::set<std::string> words = {"as", "break", "class", "continue", "do", "else", "false", "for", "fun", "if", "in", "interface", "is", "null", "object", "package",
                                                "return", "super", "this", "throw", "true", "try", "typealias", "typeof", "val", "var", "when", "while", "by", "catch", "constructor",
                                                "delegate", "dynamic", "field", "file", "finally", "get", "import", "init", "param", "property", "receiver", "set", "setparam",
                                                "value", "where", "it"};
    return words.contains(n);
}
std::string ident(const std::string& n) { return is_keyword(n) ? "`" + n + "`" : n; }

const ir::ClassType* class_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_void(const ir::TypeP& t) { return !t || std::holds_alternative<ir::VoidType>(t->body); }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_of(t);
    return c != nullptr && c->name == "java.lang.String";
}
bool is_char(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && p->prim == ir::Prim::U16;
}
bool is_bool(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && p->prim == ir::Prim::Bool;
}
bool is_numeric(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && p->prim != ir::Prim::Bool;
}
bool is_float(const ir::TypeP& t) {
    const auto* p = prim_of(t);
    return p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64);
}
ir::Node* strip(ir::Node* e) {
    while (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
    return e;
}

// A box as the number it holds.
std::optional<ir::Prim> box_prim(const std::string& n) {
    static const std::map<std::string, ir::Prim> m = {{"java.lang.Integer", ir::Prim::I32}, {"java.lang.Long", ir::Prim::I64},   {"java.lang.Short", ir::Prim::I16},
                                                      {"java.lang.Byte", ir::Prim::I8},     {"java.lang.Character", ir::Prim::U16}, {"java.lang.Boolean", ir::Prim::Bool},
                                                      {"java.lang.Double", ir::Prim::F64},  {"java.lang.Float", ir::Prim::F32}};
    const auto it = m.find(n);
    return it == m.end() ? std::nullopt : std::optional<ir::Prim>(it->second);
}

std::string prim_name(ir::Prim p) {
    switch (p) {
        case ir::Prim::Bool: return "Boolean";
        case ir::Prim::I8: return "Byte";
        case ir::Prim::I16: return "Short";
        case ir::Prim::U16: return "Char";
        case ir::Prim::I32: return "Int";
        case ir::Prim::I64: return "Long";
        case ir::Prim::F32: return "Float";
        case ir::Prim::F64: return "Double";
        default: decline("a number Java has no word for");
    }
}

// The number a Java type is in arithmetic: a box is its number.
ir::TypeP numeric_of(const ir::TypeP& t) {
    if (prim_of(t)) return t;
    if (const auto* c = class_of(t))
        if (const auto p = box_prim(c->name)) return ir::prim_type(*p, std::nullopt, *p == ir::Prim::U16 ? std::optional<ir::CharEncoding>(ir::CharEncoding::Utf16) : std::nullopt);
    return t;
}

int rank_of(const ir::TypeP& t) {
    const auto* p = prim_of(numeric_of(t));
    if (p == nullptr) return 0;
    switch (p->prim) {
        case ir::Prim::I8: case ir::Prim::I16: case ir::Prim::U16: case ir::Prim::I32: return 3;
        case ir::Prim::I64: return 5;
        case ir::Prim::F32: return 7;
        case ir::Prim::F64: return 8;
        default: return 0;
    }
}

class Writer {
public:
    explicit Writer(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> write() {
        for (ir::Node* node : units_)
            for (ir::Node* n : ir::walk(node))
                if (const auto* c = ir::get<ir::ClassDecl>(n); c != nullptr && c->qname && !c->qname->empty()) classes_[*c->qname] = c;
        std::vector<File> out;
        std::string main_call;
        for (ir::Node* node : units_) {
            const auto* unit = ir::get<ir::Unit>(node);
            if (unit == nullptr) decline("a node that is not a compilation unit");
            for (ir::Node* type : unit->types) {
                const auto* c = ir::get<ir::ClassDecl>(type);
                if (c == nullptr) decline("a top-level member that is not a type");
                out_.clear();
                depth_ = 0;
                if (unit->package && !unit->package->empty()) line("package " + *unit->package), blank();
                class_decl(type, false);
                std::string folder = unit->package.value_or("");
                for (char& ch : folder)
                    if (ch == '.') ch = '/';
                out.push_back({(folder.empty() ? std::string() : folder + "/") + c->name.value_or("X") + ".kt", out_});
                if (main_call.empty())
                    for (const ir::Node* m : c->members)
                        if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->name == "main" && d->sym && d->sym->is_static && d->params.size() == 1)
                            main_call = (unit->package && !unit->package->empty() ? *unit->package + "." : std::string()) + c->name.value_or("X") + ".main(args)";
            }
        }
        if (!main_call.empty()) out.push_back({"Main.kt", "fun main(args: Array<String>) {\n    " + main_call + "\n}\n"});
        return out;
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, const ir::ClassDecl*> classes_;
    std::string out_;
    int depth_ = 0;
    int next_ = 0;
    const ir::ClassDecl* self_ = nullptr;
    ir::TypeP ret_type_;
    std::vector<std::string> labels_;

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }
    void blank() { out_ += '\n'; }

    // ---- types
    std::string type_text(const ir::TypeP& t) {
        if (is_void(t)) return "Unit";
        if (const auto* p = prim_of(t)) return prim_name(p->prim);
        if (const auto* c = class_of(t)) {
            if (const auto b = box_prim(c->name)) return prim_name(*b);
            std::string name;
            if (c->name == "java.lang.String") name = "String";
            else if (c->name == "java.lang.Object") name = "Any";
            else if (c->name == "java.util.List") name = "MutableList";
            else if (c->name == "java.util.ArrayList") name = "ArrayList";
            else if (c->name.starts_with("java.lang.") && c->name.find('.', 10) == std::string::npos) name = c->name.substr(10);
            else name = c->name;
            if (!c->args.empty()) {
                name += "<";
                for (std::size_t i = 0; i < c->args.size(); ++i) name += (i ? ", " : "") + type_text(c->args[i]);
                name += ">";
            }
            return name;
        }
        if (const auto* v = std::get_if<ir::TypeVarType>(&t->body)) return v->name;
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
            if (a->rank != 1) decline("a rectangular array");
            if (const auto* p = prim_of(a->elem)) return prim_name(p->prim) + "Array";
            return "Array<" + type_text(a->elem) + ">";
        }
        decline("the type " + ir::to_text(*t));
    }

    // ---- classes
    void class_decl(ir::Node* node, bool nested) {
        const auto* c = ir::get<ir::ClassDecl>(node);
        if (c == nullptr) decline("a member that is not a class");
        const std::string kind = c->kind.value_or("class");
        if (kind != "class" && kind != "interface" && kind != "enum" && kind != "record") decline("a " + kind);
        if (c->name.value_or("").empty()) decline("an anonymous class");
        if (!c->tparams.empty() || !c->typeparams.empty()) no_calls_on_type_variables(node);
        const ir::ClassDecl* saved = self_;
        self_ = c;
        const std::string name = ident(c->name.value_or("?"));
        std::string head;
        if (kind == "interface") {
            head = std::string(fun_capable(*c) ? "fun " : "") + "interface " + name + tparams_text(c->tparams, c->typeparams);
        } else if (kind == "enum") {
            head = "enum class " + name;
        } else {
            head = std::string(has(c->mods, "abstract") ? "abstract " : has(c->mods, "final") ? "" : "open ") + "class " + name + tparams_text(c->tparams, c->typeparams);
        }
        std::vector<std::string> supers;
        std::string base_ctor;
        if (const auto* e = class_of(c->extends); e != nullptr && e->name != "java.lang.Object" && kind == "class") {
            const ir::ClassDecl* base = classes_.count(e->name) ? classes_.at(e->name) : nullptr;
            supers.push_back(type_text(c->extends));
            base_ctor = base != nullptr ? "" : "()";   // (a library base class is built by its no-argument constructor when this class has no constructor of its own)
        }
        for (const ir::TypeP& i : c->implements) supers.push_back(type_text(i));
        const bool has_ctor = std::any_of(c->members.begin(), c->members.end(), [](ir::Node* m) {
            const auto* d = ir::get<ir::MethodDecl>(m);
            return d != nullptr && d->kind == "ctor";
        });
        if (!supers.empty() && kind == "class") {
            head += " : " + text::join(supers, ", ");
            if (!has_ctor && !supers.empty() && class_of(c->extends) && class_of(c->extends)->name != "java.lang.Object") head += "()";
        } else if (!supers.empty()) {
            head += " : " + text::join(supers, ", ");
        }
        line(head + " {");
        ++depth_;
        std::vector<ir::Node*> statics;
        // enum constants first
        if (kind == "enum") {
            std::string consts;
            for (ir::Node* m : c->members) {
                const auto* e = ir::get<ir::EnumConst>(m);
                if (e == nullptr) continue;
                if (e->body != nullptr) decline("an enum constant with a body");
                std::string args;
                for (std::size_t i = 0; i < e->args.size(); ++i) args += (i ? ", " : "") + expr(e->args[i]);
                consts += std::string(consts.empty() ? "" : ", ") + ident(e->sym->name) + (e->args.empty() ? "" : "(" + args + ")");
            }
            line(consts + ";");
        }
        for (ir::Node* m : c->members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                if (f->sym->is_static) statics.push_back(m);
                else field(*f);
            } else if (const auto* d = ir::get<ir::MethodDecl>(m)) {
                if (d->sym && d->sym->is_static) statics.push_back(m);
                else if (d->kind == "ctor") constructor(*c, *d);
                else if (d->kind == "init") decline("an instance initialiser block");
                else if (d->kind == "static_init") statics.push_back(m);
                else if (has(d->mods, "GENERATED")) generated_method(*c, *d);
                else method(*c, *d);
            }
        }
        for (ir::Node* m : c->members)
            if (const auto* nc = ir::get<ir::ClassDecl>(m)) {
                (void)nc;
                if (has(ir::get<ir::ClassDecl>(m)->mods, "static") || kind == "interface" || ir::get<ir::ClassDecl>(m)->kind.value_or("") != "class") {
                    blank();
                    class_decl(m, true);
                } else {
                    decline("an inner class that reaches its outer instance");
                }
            }
        if (!statics.empty()) {
            blank();
            line("companion object {");
            ++depth_;
            for (ir::Node* m : statics) {
                if (const auto* f = ir::get<ir::FieldDecl>(m)) field(*f);
                else {
                    const auto* d = ir::get<ir::MethodDecl>(m);
                    if (d->kind == "static_init") {
                        line("init {");
                        ++depth_;
                        ret_type_ = ir::TypeP();
                        body(*d);
                        --depth_;
                        line("}");
                    } else {
                        method(*c, *d, true);
                    }
                }
            }
            --depth_;
            line("}");
        }
        --depth_;
        line("}");
        self_ = saved;
        (void)nested;
    }

    std::string default_value(const ir::TypeP& t) {
        if (const auto* p = prim_of(t)) {
            switch (p->prim) {
                case ir::Prim::Bool: return "false";
                case ir::Prim::U16: return "'\\u0000'";
                case ir::Prim::I64: return "0L";
                case ir::Prim::F32: return "0.0f";
                case ir::Prim::F64: return "0.0";
                case ir::Prim::I8: return "0.toByte()";
                case ir::Prim::I16: return "0.toShort()";
                default: return "0";
            }
        }
        return {};
    }

    // `<T : Any>` or `<T : Bound>`: a Kotlin type parameter has no null unless it says so (the Java programs here do not use one)
    std::string tparams_text(const std::vector<ir::Node*>& tp, const std::vector<std::string>& names) {
        std::string out;
        if (!tp.empty()) {
            for (const ir::Node* n : tp) {
                const auto* t = ir::get<ir::TypeParam>(n);
                if (t == nullptr) decline("a type parameter that is not a name");
                if (!t->bounds.empty()) decline("a bounded type parameter (a bound has not been proved yet)");
                out += std::string(out.empty() ? "" : ", ") + t->name.value_or("T") + " : " + (t->bounds.empty() ? std::string("Any") : type_text(t->bounds[0]));
            }
        } else {
            for (const std::string& n : names) out += std::string(out.empty() ? "" : ", ") + n + " : Any";
        }
        return out.empty() ? out : "<" + out + ">";
    }

    // a value of a type parameter has only what Object has (the bounds of a Java type parameter are not carried): a call on one would need the bound
    static void no_calls_on_type_variables(ir::Node* root) {
        for (ir::Node* x : ir::walk(root))
            if (const auto* c = ir::get<ir::Call>(x); c != nullptr && c->target != nullptr && c->target->type && std::holds_alternative<ir::TypeVarType>(c->target->type->body) && c->sym &&
                                                         c->sym->name != "toString" && c->sym->name != "equals" && c->sym->name != "hashCode")
                decline("a call on a value of a type parameter (its bound is not carried)");
    }

    // the methods javac makes for a record: accessors, toString (Point[x=1, y=2]), hashCode and equals by component
    void generated_method(const ir::ClassDecl& c, const ir::MethodDecl& d) {
        std::vector<const ir::FieldDecl*> comps;
        for (const ir::Node* m : c.members)
            if (const auto* f = ir::get<ir::FieldDecl>(m); f != nullptr && !f->sym->is_static) comps.push_back(f);
        const std::string name = d.name.value_or("");
        const std::string self = ident(c.name.value_or("?"));
        if (name == "toString" && d.params.empty()) {
            std::string text = "\"" + c.name.value_or("?") + "[";
            for (std::size_t i = 0; i < comps.size(); ++i) text += std::string(i ? ", " : "") + comps[i]->sym->name + "=\" + this." + ident(comps[i]->sym->name) + " + \"";
            line("override fun toString(): String {");
            line("    return " + text + "]\"");
            line("}");
        } else if (name == "hashCode" && d.params.empty()) {
            line("override fun hashCode(): Int {");
            line("    var h = 0");
            for (const ir::FieldDecl* f : comps) line("    h = 31 * h + java.util.Objects.hashCode(this." + ident(f->sym->name) + ")");
            line("    return h");
            line("}");
        } else if (name == "equals" && d.params.size() == 1) {
            line("override fun equals(other: Any?): Boolean {");
            line("    if (other !is " + self + ") return false");
            std::string all = "true";
            for (const ir::FieldDecl* f : comps) all += " && java.util.Objects.equals(this." + ident(f->sym->name) + ", other." + ident(f->sym->name) + ")";
            line("    return " + all);
            line("}");
        } else if (d.params.empty()) {
            for (const ir::FieldDecl* f : comps)
                if (f->sym->name == name) {
                    line("fun " + ident(name) + "(): " + type_text(f->type) + " {");
                    line("    return this." + ident(name));
                    line("}");
                    return;
                }
            decline("a generated method " + name);
        } else {
            decline("a generated method " + name);
        }
    }

    void field(const ir::FieldDecl& f) {
        if (has(f.mods, "volatile") || has(f.mods, "transient")) decline("a volatile or transient field");
        const std::string vis = has(f.mods, "private") ? "private " : has(f.mods, "protected") ? "protected " : "";
        const bool fin = has(f.mods, "final") && f.init != nullptr;
        if (f.init != nullptr) {
            line(vis + (fin ? "val " : "var ") + ident(f.sym->name) + ": " + type_text(f.type) + " = " + convert(f.init, f.type));
        } else if (prim_of(f.type)) {
            line(vis + "var " + ident(f.sym->name) + ": " + type_text(f.type) + " = " + default_value(f.type));
        } else {
            line(vis + "lateinit var " + ident(f.sym->name) + ": " + type_text(f.type));   // (a reference field holds null until it is set: Kotlin's lateinit says so)
        }
    }

    std::string params_text(const ir::MethodDecl& d) {
        std::string out;
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(d.params[i]);
            const bool varargs = d.sym && d.sym->varargs && i + 1 == d.params.size();
            if (varargs) {
                const auto* a = p->type ? std::get_if<ir::ArrayType>(&p->type->body) : nullptr;
                out += std::string(i ? ", " : "") + "vararg " + ident(p->sym->name) + ": " + type_text(a != nullptr ? a->elem : p->type);
            } else {
                out += (i ? ", " : "") + ident(p->sym->name) + ": " + type_text(p->type);
            }
        }
        return out;
    }

    void constructor(const ir::ClassDecl& c, const ir::MethodDecl& d) {
        std::vector<ir::Node*> stmts = ir::statements(d.body);
        if (stmts.size() == 1)
            if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
        const ir::CtorCall* call = nullptr;
        if (!stmts.empty())
            if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                call = cc;
                stmts.erase(stmts.begin());
            }
        std::string delegate;
        if (call != nullptr) {
            const std::string kind = call->kind.value_or("");
            const std::string args = args_text(call->args, call->sym);
            if (kind.starts_with("this")) delegate = " : this(" + args + ")";
            else if (!kind.ends_with(":implicit") || (class_of(c.extends) && class_of(c.extends)->name != "java.lang.Object")) {
                const auto* e = class_of(c.extends);
                if (e != nullptr && e->name != "java.lang.Object") delegate = " : super(" + args + ")";
            }
        }
        const std::string vis = has(d.mods, "private") ? "private " : has(d.mods, "protected") ? "protected " : "";
        line(vis + "constructor(" + params_text(d) + ")" + delegate + " {");
        ++depth_;
        ret_type_ = ir::TypeP();
        copy_assigned_params(d, stmts);
        statements(stmts);
        --depth_;
        line("}");
    }

    // whether `name` with this many parameters is declared by a supertype of the class (the program's, or Object's)
    bool overrides(const ir::ClassDecl& c, const std::string& name, std::size_t arity) {
        if ((name == "toString" && arity == 0) || (name == "hashCode" && arity == 0) || (name == "equals" && arity == 1)) return true;
        std::vector<ir::TypeP> supers = c.implements;
        if (c.extends) supers.push_back(c.extends);
        for (const ir::TypeP& t : supers) {
            const auto* k = class_of(t);
            if (k == nullptr || !classes_.count(k->name)) continue;
            const ir::ClassDecl& base = *classes_.at(k->name);
            for (const ir::Node* m : base.members)
                if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->name == name && d->params.size() == arity && !(d->sym && d->sym->is_static)) return true;
            if (overrides(base, name, arity)) return true;
        }
        return false;
    }

    void method(const ir::ClassDecl& c, const ir::MethodDecl& d, bool is_static = false) {
        const std::string generic = tparams_text(d.tparams, d.typeparams);
        if (!generic.empty())
            for (ir::Node* st : ir::statements(d.body)) no_calls_on_type_variables(st);
        if (has(d.mods, "synchronized") || has(d.mods, "native")) decline("a synchronized or native method");
        const std::string name = ident(d.name.value_or("?"));
        const bool in_interface = c.kind.value_or("") == "interface";
        const bool abstract_method = !ir::present(d.body);
        std::string head;
        if (!is_static && overrides(c, d.name.value_or(""), d.params.size())) head += "override ";
        else if (!is_static && !in_interface && !has(d.mods, "final") && !has(d.mods, "private") && !has(d.mods, "static")) head += has(c.mods, "final") ? "" : "open ";
        if (has(d.mods, "private")) head = "private ";
        else if (has(d.mods, "protected")) head = "protected " + head;
        if (abstract_method && !in_interface) head = std::string(has(d.mods, "protected") ? "protected " : "") + (!is_static && overrides(c, d.name.value_or(""), d.params.size()) ? "abstract override " : "abstract ");
        const std::string result = is_void(d.ret) ? std::string() : ": " + type_text(d.ret);
        if (is_static) line("@JvmStatic");
        if (abstract_method) {
            line(head + "fun " + (generic.empty() ? "" : generic + " ") + name + "(" + params_text(d) + ")" + result);
            return;
        }
        line(head + "fun " + (generic.empty() ? "" : generic + " ") + name + "(" + params_text(d) + ")" + result + " {");
        ++depth_;
        ret_type_ = d.ret;
        body(d);
        --depth_;
        line("}");
    }

    // Kotlin's parameters are values: one the body assigns (or steps) is copied into a variable of the same name first
    void copy_assigned_params(const ir::MethodDecl& d, const std::vector<ir::Node*>& stmts) {
        for (ir::Node* pn : d.params) {
            const auto* p = ir::get<ir::Param>(pn);
            bool assigned = false;
            for (ir::Node* st : stmts) {
                for (ir::Node* x : ir::walk(st)) {
                    ir::Node* target = nullptr;
                    if (const auto* a = ir::get<ir::Assign>(x)) target = a->target;
                    else if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                    const auto* name = target != nullptr ? ir::get<ir::Name>(target) : nullptr;
                    if (name != nullptr && name->sym && (name->sym == p->sym || name->sym->name == p->sym->name)) assigned = true;
                }
                if (assigned) break;
            }
            if (assigned) line("var " + ident(p->sym->name) + " = " + ident(p->sym->name));
        }
    }

    void body(const ir::MethodDecl& d) {
        std::vector<ir::Node*> stmts = ir::statements(d.body);
        if (stmts.size() == 1)
            if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
        copy_assigned_params(d, stmts);
        statements(stmts);
    }

    // ---- statements
    void statements(const std::vector<ir::Node*>& list) {
        for (ir::Node* s : list) statement(s);
    }
    void block(const ir::Suite& su) {
        std::vector<ir::Node*> list = ir::statements(su);
        if (list.size() == 1)
            if (const auto* b = ir::get<ir::Block>(list[0])) list = b->stmts;
        statements(list);
    }

    bool assigns(ir::Node* root, const std::string& name) {
        for (ir::Node* n : ir::walk(root)) {
            if (const auto* a = ir::get<ir::Assign>(n)) {
                const auto* t = ir::get<ir::Name>(strip(a->target));
                if (t != nullptr && t->sym->name == name) return true;
            }
            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--")) {
                const auto* t = ir::get<ir::Name>(strip(u->x));
                if (t != nullptr && t->sym->name == name) return true;
            }
        }
        return false;
    }
    bool assigns_suite(const ir::Suite& su, const std::string& name) {
        for (ir::Node* st : ir::statements(su))
            if (assigns(st, name)) return true;
        return false;
    }
    bool has_continue(ir::Node* root, int depth = 0) {
        if (root == nullptr) return false;
        if (ir::is<ir::Continue>(root)) return depth == 0;
        const bool loop = ir::is<ir::While>(root) || ir::is<ir::DoWhile>(root) || ir::is<ir::For>(root) || ir::is<ir::ForEach>(root);
        for (ir::Node* c : ir::children(*root))
            if (has_continue(c, depth + (loop ? 1 : 0))) return true;
        return false;
    }

    void statement(ir::Node* s) {
        if (const auto* b = ir::get<ir::Block>(s)) {
            line("run {");
            ++depth_;
            statements(b->stmts);
            --depth_;
            line("}");
        } else if (const auto* l = ir::get<ir::Local>(s)) {
            const bool fin = has(l->mods, "final") && l->init != nullptr;
            if (l->init == nullptr && !prim_of(l->type)) decline("a reference local with no value (Kotlin has no null for it)");
            line(std::string(fin ? "val " : "var ") + ident(l->sym->name) + ": " + type_text(l->type) + " = " + (l->init != nullptr ? convert(l->init, l->type) : default_value(l->type)));
        } else if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            expr_statement(e->expr);
        } else if (const auto* i = ir::get<ir::If>(s)) {
            line("if (" + expr(i->cond) + ") {");
            ++depth_;
            block(i->then);
            --depth_;
            if (ir::present(i->orelse)) {
                line("} else {");
                ++depth_;
                block(i->orelse);
                --depth_;
            }
            line("}");
        } else if (const auto* w = ir::get<ir::While>(s)) {
            line(label_prefix() + "while (" + expr(w->cond) + ") {");
            ++depth_;
            block(w->body);
            --depth_;
            line("}");
        } else if (const auto* d = ir::get<ir::DoWhile>(s)) {
            line(label_prefix() + "do {");
            ++depth_;
            block(d->body);
            --depth_;
            line("} while (" + expr(d->cond) + ")");
        } else if (const auto* f = ir::get<ir::For>(s)) {
            for_statement(*f);
        } else if (const auto* fe = ir::get<ir::ForEach>(s)) {
            const auto* v = ir::get<ir::Local>(fe->var);
            line(label_prefix() + "for (" + ident(v->sym->name) + " in " + expr(fe->iterable) + ") {");
            ++depth_;
            block(ir::Suite(fe->body));
            --depth_;
            line("}");
        } else if (const auto* sw = ir::get<ir::Switch>(s)) {
            switch_statement(*sw);
        } else if (const auto* r = ir::get<ir::Return>(s)) {
            line(r->expr != nullptr ? "return " + convert(r->expr, ret_type_) : std::string("return"));
        } else if (const auto* br = ir::get<ir::Break>(s)) {
            line(br->label ? "break@" + *br->label : std::string("break"));
        } else if (const auto* co = ir::get<ir::Continue>(s)) {
            line(co->label ? "continue@" + *co->label : std::string("continue"));
        } else if (const auto* t = ir::get<ir::Throw>(s)) {
            line("throw " + expr(t->expr));
        } else if (const auto* tr = ir::get<ir::Try>(s)) {
            try_statement(*tr);
        } else if (const auto* lb = ir::get<ir::Labeled>(s)) {
            for (ir::Node* inner : ir::statements(lb->body))
                if (!ir::is<ir::While>(inner) && !ir::is<ir::DoWhile>(inner) && !ir::is<ir::For>(inner) && !ir::is<ir::ForEach>(inner) && !ir::is<ir::Empty>(inner) && !ir::is<ir::Comment>(inner)) decline("a labelled block that is not a loop");
            pending_label_ = lb->label.value_or("L");
            for (ir::Node* inner : ir::statements(lb->body)) statement(inner);
            pending_label_.clear();
        } else if (ir::is<ir::Empty>(s) || ir::is<ir::Comment>(s)) {
            // nothing
        } else if (ir::is<ir::CtorCall>(s)) {
            decline("a constructor call that is not the first statement");
        } else if (const auto* u = ir::get<ir::Unsupported>(s)) {
            decline(u->raw.value_or("a construct the front end does not read"));
        } else {
            decline(std::string("a statement of kind ") + std::string(ir::kind_name(*s)));
        }
    }
    std::string pending_label_;
    std::string label_prefix() {
        if (pending_label_.empty()) return {};
        const std::string l = pending_label_ + "@ ";
        pending_label_.clear();
        return l;
    }

    void for_statement(const ir::For& f) {
        // for (int i = a; i < b; i++) with a body that leaves i alone: for (i in a until b)
        if (f.init.size() == 1 && f.update.size() == 1 && f.cond != nullptr) {
            const auto* l = ir::get<ir::Local>(f.init[0]);
            const auto* c = ir::get<ir::Binary>(strip(f.cond));
            const auto* u = ir::get<ir::Unary>(strip(f.update[0]));
            if (l != nullptr && c != nullptr && u != nullptr && l->init != nullptr && (u->op == "++" || u->op == "--") && ir::is<ir::Name>(strip(u->x)) &&
                ir::get<ir::Name>(strip(u->x))->sym->name == l->sym->name && ir::is<ir::Name>(strip(c->left)) && ir::get<ir::Name>(strip(c->left))->sym->name == l->sym->name &&
                (rank_of(l->type) == 3 || rank_of(l->type) == 5) && !is_char(l->type) && !assigns_suite(f.body, l->sym->name)) {
                const bool up = u->op == "++";
                if (up && (c->op == "<" || c->op == "<=")) {
                    line(label_prefix() + "for (" + ident(l->sym->name) + " in " + convert(l->init, l->type) + (c->op == "<" ? " until " : "..") + convert(c->right, l->type) + ") {");
                    ++depth_;
                    block(f.body);
                    --depth_;
                    line("}");
                    return;
                }
                if (!up && (c->op == ">" || c->op == ">=")) {
                    line(label_prefix() + "for (" + ident(l->sym->name) + " in " + convert(l->init, l->type) + " downTo " + convert(c->right, l->type) + (c->op == ">" ? " + 1" : "") + ") {");
                    ++depth_;
                    block(f.body);
                    --depth_;
                    line("}");
                    return;
                }
            }
        }
        for (ir::Node* st : ir::statements(f.body))
            if (!f.update.empty() && has_continue(st)) decline("a continue in a for loop that has an update");
        const std::string label = label_prefix();
        line("run {");
        ++depth_;
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) statement(i);
            else expr_statement(i);
        }
        line(label + "while (" + (f.cond != nullptr ? expr(f.cond) : std::string("true")) + ") {");
        ++depth_;
        block(f.body);
        for (ir::Node* u : f.update) expr_statement(u);
        --depth_;
        line("}");
        --depth_;
        line("}");
    }

    void switch_statement(const ir::Switch& sw) {
        if (sw.lifted) decline("a switch over a nullable");
        line("when (" + expr(sw.expr) + ") {");
        ++depth_;
        std::string labels;
        for (std::size_t i = 0; i < sw.cases.size(); ++i) {
            const auto* c = ir::get<ir::Case>(sw.cases[i]);
            if (!c->ranges.empty() || c->null_label) decline("a case range or null case");
            for (const ir::Node* l : c->labels) labels += std::string(labels.empty() ? "" : ", ") + case_label(l, sw.expr->type);
            if (c->is_default) labels += std::string(labels.empty() ? "" : ", ") + "else";
            std::vector<ir::Node*> list = c->body;
            if (list.empty() && i + 1 < sw.cases.size()) continue;
            while (!list.empty() && ir::is<ir::Empty>(list.back())) list.pop_back();
            bool ends = false;
            if (!list.empty()) {
                ir::Node* last = list.back();
                if (const auto* b = ir::get<ir::Block>(last); b != nullptr && !b->stmts.empty()) last = b->stmts.back();
                ends = ir::is<ir::Break>(last) || ir::is<ir::Return>(last) || ir::is<ir::Throw>(last) || ir::is<ir::Continue>(last);
            }
            if (!ends && !list.empty() && i + 1 < sw.cases.size()) decline("a switch section that falls through");
            if (!list.empty() && ir::is<ir::Break>(list.back()) && !ir::get<ir::Break>(list.back())->label) list.pop_back();
            for (ir::Node* x : list)
                for (ir::Node* y : ir::walk(x))
                    if (const auto* b = ir::get<ir::Break>(y); b != nullptr && !b->label) decline("a break inside a switch section that is not its last statement");
            line(labels + " -> {");
            labels.clear();
            ++depth_;
            statements(list);
            --depth_;
            line("}");
        }
        --depth_;
        line("}");
    }

    std::string case_label(const ir::Node* l, const ir::TypeP& type) {
        ir::Node* n = strip(const_cast<ir::Node*>(l));
        if (const auto* s = ir::get<ir::Select>(n); s != nullptr && s->sym && s->sym->kind == ir::SymKind::EnumConst) return type_text(type) + "." + ident(s->sym->name);
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->kind == ir::SymKind::EnumConst) return type_text(type) + "." + ident(nm->sym->name);
        return literal(n, type);
    }

    void try_statement(const ir::Try& t) {
        if (!t.resources.empty()) decline("try-with-resources");
        if (t.fault_body != nullptr) decline("a fault block");
        line("try {");
        ++depth_;
        block(ir::Suite(t.body));
        --depth_;
        for (const ir::Node* cn : t.catches) {
            const auto* c = ir::get<ir::Catch>(cn);
            if (c->types.size() != 1) decline("a multi-catch");
            if (c->filter != nullptr) decline("a catch filter");
            line("} catch (" + ident(c->sym ? c->sym->name : "e") + ": " + type_text(c->types[0]) + ") {");
            ++depth_;
            block(ir::Suite(c->body));
            --depth_;
        }
        if (t.finally_body != nullptr) {
            line("} finally {");
            ++depth_;
            block(ir::Suite(t.finally_body));
            --depth_;
        }
        line("}");
    }

    // an expression statement
    void expr_statement(ir::Node* e) {
        e = strip(e);
        if (const auto* a = ir::get<ir::Assign>(e)) {
            line(assignment(*a));
        } else if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) {
            line(place(u->x) + u->op);
        } else if (ir::is<ir::Call>(e) || ir::is<ir::New>(e)) {
            line(expr(e));
        } else {
            decline(std::string("an expression statement of kind ") + std::string(ir::kind_name(*e)));
        }
    }

    std::string place(ir::Node* t) {
        t = strip(t);
        if (ir::is<ir::Name>(t) || ir::is<ir::Select>(t) || ir::is<ir::Index>(t)) return expr(t);
        decline(std::string("an assignment to a ") + std::string(ir::kind_name(*t)));
    }

    std::string assignment(const ir::Assign& a) {
        const ir::TypeP tt = strip(a.target)->type;
        const std::string target = place(a.target);
        if (!a.op) return target + " = " + convert(a.value, tt);
        const ir::TypeP vt = strip(a.value)->type;
        if (is_string(tt)) return target + " = " + target + " + " + expr(a.value);
        ir::TypeP wide = numeric_of(tt);
        if (is_numeric(numeric_of(vt)) && rank_of(vt) > rank_of(tt)) wide = numeric_of(vt);
        if (is_char(tt)) wide = ir::i32_type();
        if (*a.op == "<<" || *a.op == ">>" || *a.op == ">>>") return target + " = " + conv("(" + conv(target, tt, wide) + " " + infix(*a.op) + " " + conv(expr(a.value), vt, ir::i32_type()) + ")", wide, tt);
        if (is_bool(tt)) return target + " = (" + target + " " + infix(*a.op) + " " + expr(a.value) + ")";
        return target + " = " + conv("(" + conv(target, tt, wide) + " " + infix(*a.op) + " " + conv(expr(a.value), vt, wide) + ")", wide, tt);
    }

    static std::string infix(const std::string& op) {
        if (op == "<<") return "shl";
        if (op == ">>") return "shr";
        if (op == ">>>") return "ushr";
        if (op == "&") return "and";
        if (op == "|") return "or";
        if (op == "^") return "xor";
        return op;
    }

    // ---- expressions
    std::string convert(ir::Node* x, const ir::TypeP& type) {
        ir::Node* e = strip(x);
        if (const auto* l = ir::get<ir::Lit>(e); l != nullptr && is_numeric(numeric_of(type)) && !std::holds_alternative<std::string>(l->value) && !std::holds_alternative<std::monostate>(l->value) &&
                                                  !std::holds_alternative<bool>(l->value) && is_numeric(numeric_of(e->type)) && is_char(numeric_of(type)) == is_char(numeric_of(e->type)))
            return literal(e, numeric_of(type));
        return conv(expr(x), e->type, type);
    }

    std::string conv(const std::string& text, const ir::TypeP& from_in, const ir::TypeP& to_in) {
        const ir::TypeP from = numeric_of(from_in), to = numeric_of(to_in);
        if (!prim_of(from) || !prim_of(to) || !is_numeric(from) || !is_numeric(to)) return text;
        const ir::Prim f = prim_of(from)->prim, t = prim_of(to)->prim;
        if (f == t) return text;
        if (f == ir::Prim::U16) {   // a char is a number only through its code
            const std::string code = text + ".code";
            if (t == ir::Prim::I32) return code;
            return code + "." + conv_name(t);
        }
        if (t == ir::Prim::U16) return (f == ir::Prim::I32 ? text : text + ".toInt()") + ".toChar()";
        return text + "." + conv_name(t);
    }
    static std::string conv_name(ir::Prim p) {
        switch (p) {
            case ir::Prim::I8: return "toByte()";
            case ir::Prim::I16: return "toShort()";
            case ir::Prim::I32: return "toInt()";
            case ir::Prim::I64: return "toLong()";
            case ir::Prim::F32: return "toFloat()";
            case ir::Prim::F64: return "toDouble()";
            default: decline("a conversion Kotlin has no word for");
        }
    }

    std::string literal(ir::Node* e, const ir::TypeP& type) {
        const auto* l = ir::get<ir::Lit>(e);
        if (l == nullptr) decline("a case label that is not a constant");
        if (const auto* s = std::get_if<std::string>(&l->value)) {
            if (is_char(type) || is_char(e->type)) return char_text(static_cast<char16_t>(s->empty() ? 0 : static_cast<unsigned char>((*s)[0])));
            return string_text(*s);
        }
        if (const bool* b = std::get_if<bool>(&l->value)) return *b ? "true" : "false";
        if (std::holds_alternative<std::monostate>(l->value)) decline("a null (Kotlin's types forbid it where Java's allow it)");
        const ir::PrimType* p = prim_of(numeric_of(type));
        if (p == nullptr) p = prim_of(numeric_of(e->type));
        if (p == nullptr) decline("a number of no type");
        if (const double* d = std::get_if<double>(&l->value)) {
            if (std::isnan(*d)) return p->prim == ir::Prim::F32 ? "Float.NaN" : "Double.NaN";
            if (std::isinf(*d)) return *d > 0 ? (p->prim == ir::Prim::F32 ? "Float.POSITIVE_INFINITY" : "Double.POSITIVE_INFINITY") : (p->prim == ir::Prim::F32 ? "Float.NEGATIVE_INFINITY" : "Double.NEGATIVE_INFINITY");
            std::string s = p->prim == ir::Prim::F32 ? std::format("{}", static_cast<float>(*d)) : std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            if (p->prim == ir::Prim::F32) s += "f";
            return *d < 0 ? "(" + s + ")" : s;
        }
        std::int64_t v = 0;
        if (const auto* i = std::get_if<std::int64_t>(&l->value)) v = *i;
        else v = static_cast<std::int64_t>(std::get<std::uint64_t>(l->value));
        switch (p->prim) {
            case ir::Prim::I32:
                if (v == INT32_MIN) return "Int.MIN_VALUE";
                return v < 0 ? "(" + std::to_string(v) + ")" : std::to_string(v);
            case ir::Prim::I64:
                if (v == INT64_MIN) return "Long.MIN_VALUE";
                return v < 0 ? "(" + std::to_string(v) + "L)" : std::to_string(v) + "L";
            case ir::Prim::I8: return "(" + std::to_string(v) + ").toByte()";
            case ir::Prim::I16: return "(" + std::to_string(v) + ").toShort()";
            case ir::Prim::U16: return char_text(static_cast<char16_t>(v));
            case ir::Prim::F32: return std::to_string(v) + ".0f";
            case ir::Prim::F64: return std::to_string(v) + ".0";
            default: decline("a number of this width");
        }
    }

    static std::string char_text(char16_t u) {
        switch (u) {
            case u'\n': return "'\\n'";
            case u'\r': return "'\\r'";
            case u'\t': return "'\\t'";
            case u'\\': return "'\\\\'";
            case u'\'': return "'\\''";
            case u'$': return "'$'";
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
                    case u'$': out += "\\$"; break;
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

    // `new T(args) { members }`: the members are written one level in, into a text that goes where the expression does
    std::string anonymous_class(ir::Node* n, const ir::New& nw) {
        const auto* ac = ir::get<ir::ClassDecl>(nw.body);
        if (ac == nullptr) decline("an anonymous class that is not a class");
        const auto* base = class_of(ac->extends ? ac->extends : n->type);
        if (base == nullptr) decline("an anonymous class of no base type");
        const auto known = classes_.find(base->name);
        const bool interface_base = known != classes_.end() ? known->second->kind.value_or("") == "interface" : !ac->extends || !ac->implements.empty();
        std::string saved_out;
        saved_out.swap(out_);
        const ir::TypeP saved_ret = ret_type_;
        const ir::ClassDecl* saved_self = self_;
        self_ = ac;
        const int saved_depth = depth_;
        ++depth_;
        for (ir::Node* m : ac->members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                field(*f);
            } else if (const auto* d = ir::get<ir::MethodDecl>(m)) {
                if (d->kind == "ctor") continue;
                if (d->sym && d->sym->is_static) decline("a static member of an anonymous class");
                method(*ac, *d);
            } else {
                decline("a member of an anonymous class that is not a field or a method");
            }
        }
        depth_ = saved_depth;
        std::string members;
        members.swap(out_);
        out_.swap(saved_out);
        ret_type_ = saved_ret;
        self_ = saved_self;
        const std::string args = args_text(nw.args, nw.sym);
        return "object : " + type_text(ac->extends ? ac->extends : n->type) + (interface_base ? std::string() : "(" + args + ")") + " {\n" + members + std::string(static_cast<std::size_t>(depth_) * 2, ' ') + "}";
    }


    // the statements of a lambda's block, one level in, as a text; the value of its last `return` is the last line
    std::string lambda_lines(const ir::Lambda& lam, std::string& value) {
        std::vector<ir::Node*> stmts;
        if (const auto* b = ir::get<ir::Block>(lam.body)) stmts = b->stmts;
        else stmts.push_back(lam.body);
        for (std::size_t i = 0; i < stmts.size(); ++i)
            for (ir::Node* x : ir::walk(stmts[i]))
                if (ir::is<ir::Return>(x) && !(i + 1 == stmts.size() && x == stmts[i])) decline("a return that is not the last statement of a lambda");
        std::string saved_out;
        saved_out.swap(out_);
        const int saved_depth = depth_;
        ++depth_;
        const ir::TypeP saved_ret = ret_type_;
        for (std::size_t i = 0; i < stmts.size(); ++i) {
            if (const auto* r = ir::get<ir::Return>(stmts[i])) {
                if (r->expr != nullptr) value = expr(r->expr);
            } else {
                statement(stmts[i]);
            }
        }
        ret_type_ = saved_ret;
        depth_ = saved_depth;
        std::string lines;
        lines.swap(out_);
        out_.swap(saved_out);
        return lines;
    }

    // the call a method reference makes: a static method, a method of a value, or a method of the first argument
    struct RefCall {
        std::string params;
        std::string call;
    };
    RefCall method_ref_call(const ir::MethodRef& m) {
        if (m.mode.value_or("invoke") != "invoke" || !m.sym) decline("a method reference that is not a plain call");
        const bool is_static = m.sym->is_static;
        const bool unbound = !is_static && (m.target == nullptr || ir::is<ir::TypeName>(m.target));
        const std::size_t arity = m.sym->params.size() + (unbound ? 1 : 0);
        std::string ps, args;
        for (std::size_t i = 0; i < arity; ++i) {
            const std::string a = "a" + std::to_string(i);
            ps += std::string(i ? ", " : "") + a;
            if (!(unbound && i == 0)) args += std::string(args.empty() ? "" : ", ") + a;
        }
        std::string call;
        if (is_static) call = type_text(m.target->type) + "." + ident(m.sym->name) + "(" + args + ")";
        else if (unbound) call = "a0." + ident(m.sym->name) + "(" + args + ")";
        else call = expr(m.target) + "." + ident(m.sym->name) + "(" + args + ")";
        return {ps, call};
    }

    // an interface a lambda can stand for: Kotlin's `fun interface` has one abstract member and no super interface
    bool fun_capable(const ir::ClassDecl& c) const {
        if (c.kind.value_or("") != "interface" || !c.implements.empty() || c.extends) return false;
        std::size_t abstract_members = 0;
        for (const ir::Node* m : c.members)
            if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->kind != "ctor" && !ir::present(d->body) && !(d->sym && d->sym->is_static)) ++abstract_members;
        return abstract_members == 1;
    }

    std::string lambda(ir::Node* n, const ir::Lambda& lam) {
        if (const auto* k = class_of(n->type); k != nullptr && classes_.count(k->name) && !fun_capable(*classes_.at(k->name)))
            decline("a lambda for the interface " + k->name + " (Kotlin's fun interface has one abstract member and no super interface)");
        std::string ps;
        for (const ir::Node* pn : lam.params) ps += std::string(ps.empty() ? "" : ", ") + ident(ir::get<ir::Param>(pn)->sym->name);
        const std::string head = type_text(n->type) + " { " + (ps.empty() ? std::string() : ps + " -> ");
        if (!ir::is<ir::Block>(lam.body)) return head + expr(lam.body) + " }";
        std::string value;
        const std::string lines = lambda_lines(lam, value);
        return head + "\n" + lines + (value.empty() ? std::string() : std::string(static_cast<std::size_t>(depth_ + 1) * 2, ' ') + value + "\n") + std::string(static_cast<std::size_t>(depth_) * 2, ' ') + "}";
    }

    std::string method_ref(ir::Node* n, const ir::MethodRef& m) {
        if (const auto* k = class_of(n->type); k != nullptr && classes_.count(k->name) && !fun_capable(*classes_.at(k->name)))
            decline("a method reference for the interface " + k->name + " (Kotlin's fun interface has one abstract member and no super interface)");
        const RefCall r = method_ref_call(m);
        return type_text(n->type) + " { " + (r.params.empty() ? std::string() : r.params + " -> ") + r.call + " }";
    }

    std::string args_text(const std::vector<ir::Node*>& args, const ir::SymP& sym) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const ir::TypeP want = sym && i < sym->params.size() ? sym->params[i] : ir::TypeP();
            const bool spread = sym && sym->varargs && args.size() == sym->params.size() && i + 1 == args.size() && args[i]->type && std::get_if<ir::ArrayType>(&args[i]->type->body) != nullptr;
            out += (i ? ", " : "") + (spread ? "*" + expr(args[i]) : want && prim_of(want) ? convert(args[i], want) : expr(args[i]));
        }
        return out;
    }

    std::string expr(ir::Node* n) {
        if (n == nullptr) return "Unit";
        if (ir::is<ir::Lit>(n)) return literal(n, n->type);
        if (const auto* nm = ir::get<ir::Name>(n)) return ident(nm->sym->name);
        if (const auto* t = ir::get<ir::This>(n)) {
            (void)t;
            return "this";
        }
        if (ir::is<ir::Super>(n)) return "super";
        if (ir::is<ir::TypeName>(n)) {
            const auto* c = class_of(n->type);
            if (c == nullptr) decline("a type used as a value");
            return c->name.starts_with("java.lang.") && c->name.find('.', 10) == std::string::npos ? c->name.substr(10) : c->name;
        }
        if (const auto* s = ir::get<ir::Select>(n)) {
            if (s->obj == nullptr) return ident(s->sym->name);
            if (ir::is<ir::TypeName>(s->obj) && s->sym->owner == "java.lang.System") return "System." + s->sym->name;
            return expr(s->obj) + "." + ident(s->sym->name);
        }
        if (const auto* p = ir::get<ir::Paren>(n)) return "(" + expr(p->x) + ")";
        if (const auto* c = ir::get<ir::Call>(n)) return call(n, *c);
        if (const auto* lam = ir::get<ir::Lambda>(n)) return lambda(n, *lam);
        if (const auto* mr = ir::get<ir::MethodRef>(n)) return method_ref(n, *mr);
        if (const auto* nw = ir::get<ir::New>(n)) {
            if (nw->body != nullptr) return anonymous_class(n, *nw);
            if (nw->outer != nullptr) decline("an inner class made from its outer instance");
            const auto* k = class_of(n->type);
            if (k == nullptr) decline("a new of something that is not a class");
            std::string name = type_text(n->type);
            return name + "(" + args_text(nw->args, nw->sym) + ")";
        }
        if (const auto* na = ir::get<ir::NewArray>(n)) return new_array(n, *na);
        if (const auto* ix = ir::get<ir::Index>(n)) {
            const std::vector<ir::Node*> idx = ir::statements(ix->index);
            if (idx.size() != 1) decline("an index of several arguments");
            return expr(ix->arr) + "[" + conv(expr(idx[0]), idx[0]->type, ir::i32_type()) + "]";
        }
        if (const auto* ln = ir::get<ir::Length>(n)) return expr(ln->arr) + ".size";
        if (const auto* u = ir::get<ir::Unary>(n)) return unary(n, *u);
        if (const auto* b = ir::get<ir::Binary>(n)) return binary(n, *b);
        if (const auto* cc = ir::get<ir::Concat>(n)) {
            std::string out;
            for (std::size_t i = 0; i < cc->parts.size(); ++i) out += (i ? " + " : "") + part_text(cc->parts[i]);
            if (cc->parts.size() < 2 || !is_string(strip(cc->parts[0])->type)) out = "\"\" + " + out;
            return "(" + out + ")";
        }
        if (const auto* c = ir::get<ir::Cond>(n)) return "(if (" + expr(c->cond) + ") " + convert(c->then, n->type) + " else " + convert(c->orelse, n->type) + ")";
        if (const auto* c = ir::get<ir::Cast>(n)) return cast(n, *c);
        if (const auto* io = ir::get<ir::InstanceOf>(n)) {
            if (io->binding != nullptr) decline("a pattern variable");
            return "(" + expr(io->x) + " is " + type_text(io->test) + ")";
        }
        if (ir::is<ir::Assign>(n)) decline("an assignment used as a value");
        if (const auto* u = ir::get<ir::Unsupported>(n)) decline(u->raw.value_or("a construct the front end does not read"));
        decline(std::string("an expression of kind ") + std::string(ir::kind_name(*n)));
    }

    std::string part_text(ir::Node* part) {
        const ir::TypeP t = strip(part)->type;
        if (is_char(t) || is_string(t) || is_bool(numeric_of(t)) || is_numeric(numeric_of(t)) || class_of(t)) return expr(part);
        return expr(part);
    }

    std::string new_array(ir::Node* n, const ir::NewArray& na) {
        const auto* a = n->type ? std::get_if<ir::ArrayType>(&n->type->body) : nullptr;
        if (a == nullptr) decline("an array of no type");
        const auto* ep = prim_of(a->elem);
        if (!na.init.empty()) {
            std::string out = ep != nullptr ? lower_first(prim_name(ep->prim)) + "ArrayOf(" : "arrayOf(";
            for (std::size_t i = 0; i < na.init.size(); ++i) out += (i ? ", " : "") + convert(na.init[i], a->elem);
            return out + ")";
        }
        if (na.dims.size() != 1) decline("an array of several dimensions");
        if (ep == nullptr) decline("an array of objects made by size (Kotlin has no null element for it)");
        return prim_name(ep->prim) + "Array(" + conv(expr(na.dims[0]), na.dims[0]->type, ir::i32_type()) + ")";
    }
    static std::string lower_first(std::string s) {
        if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
        return s;
    }

    std::string unary(ir::Node* n, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") {   // Kotlin has both forms as expressions, on a variable, a field or an element
            ir::Node* place = strip(u.x);
            if (!ir::is<ir::Name>(place) && !ir::is<ir::Select>(place) && !ir::is<ir::Index>(place)) decline("an increment of something that is not a variable, a field or an element");
            return "(" + (u.postfix ? expr(u.x) + u.op : u.op + expr(u.x)) + ")";
        }
        const std::string x = expr(u.x);
        if (u.op == "!") return "(!" + x + ")";
        if (u.op == "~") return "(" + conv(x, strip(u.x)->type, n->type) + ").inv()";
        if (u.op == "-") return "(-" + conv(x, strip(u.x)->type, n->type) + ")";
        if (u.op == "+") return conv(x, strip(u.x)->type, n->type);
        decline("the unary operator " + u.op);
    }

    std::string binary(ir::Node* n, const ir::Binary& b) {
        const ir::TypeP lt = strip(b.left)->type, rt = strip(b.right)->type;
        const bool comparison = b.op == "==" || b.op == "!=" || b.op == "<" || b.op == ">" || b.op == "<=" || b.op == ">=";
        if (b.op == "&&" || b.op == "||") return "(" + expr(b.left) + " " + b.op + " " + expr(b.right) + ")";
        const bool numbers = is_numeric(numeric_of(lt)) && is_numeric(numeric_of(rt));
        if ((b.op == "==" || b.op == "!=") && !numbers && !(is_bool(numeric_of(lt)) && is_bool(numeric_of(rt)))) {
            const bool null_side = ir::is<ir::Lit>(strip(b.left)) || ir::is<ir::Lit>(strip(b.right));
            return "(" + expr(b.left) + (b.op == "==" ? " === " : " !== ") + expr(b.right) + ")" + (null_side ? "" : "");
        }
        if (b.op == "<<" || b.op == ">>" || b.op == ">>>")
            return "(" + conv(expr(b.left), lt, n->type) + " " + infix(b.op) + " " + conv(expr(b.right), rt, ir::i32_type()) + ")";
        ir::TypeP common = numeric_of(n->type);
        if (comparison && numbers) common = rank_of(lt) >= rank_of(rt) ? numeric_of(lt) : numeric_of(rt);
        if (comparison && numbers && rank_of(common) == 3) common = ir::i32_type();
        std::string left = expr(b.left), right = expr(b.right);
        if (is_numeric(common) && numbers) {
            left = conv(left, lt, common);
            right = conv(right, rt, common);
        }
        std::string text = "(" + left + " " + infix(b.op) + " " + right + ")";
        if (!comparison && is_numeric(common) && numbers) text = conv(text, common, n->type);
        return text;
    }

    std::string cast(ir::Node* n, const ir::Cast& c) {
        const ir::TypeP from = strip(c.x)->type, to = n->type;
        const std::string x = expr(c.x);
        if (c.implicit) return conv(x, from, to);
        if (is_numeric(numeric_of(from)) && is_numeric(numeric_of(to))) return conv(x, from, to);
        if (is_void(to)) return x;
        return "(" + x + " as " + type_text(to) + ")";
    }

    // Java's library as Kotlin has it
    std::string call(ir::Node* n, const ir::Call& c) {
        if (!c.sym || c.form == ir::CallForm::Indirect) decline("a call through a function pointer");
        const std::string owner = c.sym->owner.value_or("");
        const std::string name = c.sym->name;
        const std::string target = c.target != nullptr ? expr(c.target) : std::string();
        const std::size_t argc = c.args.size();
        const auto arg = [&](std::size_t i) { return expr(c.args[i]); };
        if (owner == "java.lang.String" && !c.sym->is_static && c.target != nullptr) {
            if (name == "length" && argc == 0) return target + ".length";
            if (name == "charAt" && argc == 1) return target + "[" + conv(arg(0), c.args[0]->type, ir::i32_type()) + "]";
            if (name == "toUpperCase" && argc == 0) return target + ".uppercase()";
            if (name == "toLowerCase" && argc == 0) return target + ".lowercase()";
            if (name == "isEmpty") return target + ".isEmpty()";
            if (name == "split") decline("String.split (Kotlin's split gives a List and keeps the trailing empty strings Java drops)");
            if ((name == "indexOf" || name == "lastIndexOf") && argc >= 1 && !(c.args[0]->type && class_of(c.args[0]->type) != nullptr)) decline("String." + name + " of a character code (Kotlin's takes a Char)");
        }
        if (owner == "java.lang.Double" && c.sym->is_static && argc == 1) {
            if (name == "isNaN") return "(" + arg(0) + ").isNaN()";
            if (name == "isInfinite") return "(" + arg(0) + ").isInfinite()";
        }
        if ((owner == "java.util.List" || owner == "java.util.ArrayList") && c.target != nullptr) {
            if (name == "size" && argc == 0) return target + ".size";
            if (name == "remove" && argc == 1 && prim_of(c.args[0]->type)) return target + ".removeAt(" + arg(0) + ")";
        }
        if ((owner == "java.lang.StringBuilder" || owner == "java.lang.AbstractStringBuilder" || owner == "java.lang.CharSequence") && name == "length" && argc == 0) return target + ".length";
        if (c.target != nullptr && !ir::is<ir::TypeName>(c.target) && argc == 0 && (name == "ordinal" || name == "name") && (owner == "java.lang.Enum" || (classes_.count(owner) && classes_.at(owner)->kind.value_or("") == "enum")))
            return target + "." + name;
        if (owner == "java.lang.Throwable" || (owner.starts_with("java.lang.") && owner.ends_with("Exception"))) {
            if (name == "getMessage" && argc == 0) return target + ".message";
        }
        const std::string args = args_text(c.args, c.sym);
        const std::string callee = ident(name);
        if (c.sym->is_static || (c.target != nullptr && ir::is<ir::TypeName>(c.target))) {
            const std::string own = owner.starts_with("java.lang.") && owner.find('.', 10) == std::string::npos ? owner.substr(10) : owner;
            return own + "." + callee + "(" + args + ")";
        }
        if (c.target == nullptr) return callee + "(" + args + ")";
        (void)n;
        return target + "." + callee + "(" + args + ")";
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Writer writer(units);
    return writer.write();
}

std::optional<std::filesystem::path> find_kotlinc() {
    if (const auto env = fs::get_env("CB_KOTLINC")) {
        const std::filesystem::path p = fs::from_text(*env);
        if (std::filesystem::is_regular_file(p)) return p;
    }
    const auto path_var = fs::get_env("PATH");
    if (!path_var) return std::nullopt;
    for (const std::string_view dir : text::split(*path_var, ';')) {
        if (dir.empty()) continue;
        for (const char* name : {"kotlinc.bat", "kotlinc.exe", "kotlinc"}) {
            const std::filesystem::path p = fs::from_text(dir) / name;
            if (std::filesystem::is_regular_file(p)) return p;
        }
    }
    // the project's own toolchains folder (toolchains/kotlin/kotlinc/bin/kotlinc.bat), found from the working folder upwards
    std::error_code ec;
    for (std::filesystem::path dir = std::filesystem::current_path(ec); !ec && !dir.empty(); dir = dir.parent_path()) {
        const std::filesystem::path p = dir / "toolchains" / "kotlin" / "kotlinc" / "bin" / "kotlinc.bat";
        if (std::filesystem::is_regular_file(p)) return p;
        if (dir == dir.parent_path()) break;
    }
    return std::nullopt;
}

}  // namespace cb::translate::backends::kotlin_l2
