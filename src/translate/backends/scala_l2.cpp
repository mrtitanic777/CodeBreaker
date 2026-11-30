// cb-unity: alone
// translate/backends/scala_l2.cpp -- see scala_l2.hpp.
#include "translate/backends/scala_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::translate::backends::scala_l2 {

namespace {

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }

bool has(const std::vector<std::string>& v, const char* x) { return std::find(v.begin(), v.end(), x) != v.end(); }

bool is_keyword(const std::string& n) {
    static const std::set<std::string> words = {"abstract", "case", "catch", "class", "def", "do", "else", "enum", "export", "extends", "false", "final", "finally", "for", "given",
                                                "if", "implicit", "import", "lazy", "match", "new", "null", "object", "override", "package", "private", "protected", "return",
                                                "sealed", "super", "then", "this", "throw", "trait", "true", "try", "type", "val", "var", "while", "with", "yield", "end", "opaque",
                                                "open", "transparent", "using", "inline"};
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
ir::Node* strip(ir::Node* e) {
    while (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
    return e;
}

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
bool is_number(const ir::TypeP& t) {
    const auto* p = prim_of(numeric_of(t));
    return p != nullptr && p->prim != ir::Prim::Bool;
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
                if (const auto* c = ir::get<ir::ClassDecl>(n); c != nullptr && c->qname && !c->qname->empty()) {
                    classes_[*c->qname] = c;
                    for (const ir::Node* m : c->members)
                        if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->kind != "ctor" && d->name) method_names_[*c->qname].insert(*d->name);
                }
        std::vector<File> out;
        for (ir::Node* node : units_) {
            const auto* unit = ir::get<ir::Unit>(node);
            if (unit == nullptr) decline("a node that is not a compilation unit");
            for (ir::Node* type : unit->types) {
                const auto* c = ir::get<ir::ClassDecl>(type);
                if (c == nullptr) decline("a top-level member that is not a type");
                out_.clear();
                depth_ = 0;
                if (unit->package && !unit->package->empty()) {
                    line("package " + *unit->package);
                    blank();
                }
                class_decl(type);
                std::string folder = unit->package.value_or("");
                for (char& ch : folder)
                    if (ch == '.') ch = '/';
                out.push_back({(folder.empty() ? std::string() : folder + "/") + c->name.value_or("X") + ".scala", out_});
            }
        }
        return out;
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, const ir::ClassDecl*> classes_;
    std::map<std::string, std::set<std::string>> method_names_;
    // a field and a method of one name are two members in Java, and one in Scala: the field is `f_name`
    std::string field_id(const ir::SymP& sym) {
        const std::string owner = sym->owner.value_or("");
        const auto it = method_names_.find(owner);
        if (it != method_names_.end() && it->second.count(sym->name)) return "f_" + sym->name;
        return ident(sym->name);
    }
    std::string out_;
    int depth_ = 0;
    ir::TypeP ret_type_;
    std::string pending_label_;

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 2, ' ');
        out_ += s;
        out_ += '\n';
    }
    void blank() { out_ += '\n'; }
    // a block on a line of its own after a call would be read as the body of an anonymous class (`new T()` then `{`): the call ends first
    void open_block() {
        if (out_.size() >= 2 && out_[out_.size() - 2] == ')') out_.insert(out_.size() - 1, ";");
        line("{");
    }

    // ---- types
    std::string type_text(const ir::TypeP& t) {
        if (is_void(t)) return "Unit";
        if (const auto* p = prim_of(t)) return prim_name(p->prim);
        if (const auto* c = class_of(t)) {
            std::string name;
            if (c->name == "java.lang.String") name = "String";
            else if (c->name == "java.lang.Object") name = "AnyRef";
            else if (c->name.starts_with("java.lang.") && c->name.find('.', 10) == std::string::npos) name = "java.lang." + c->name.substr(10);
            else name = c->name;
            if (!c->args.empty()) {
                name += "[";
                for (std::size_t i = 0; i < c->args.size(); ++i) name += (i ? ", " : "") + type_text(c->args[i]);
                name += "]";
            }
            return name;
        }
        if (const auto* v = std::get_if<ir::TypeVarType>(&t->body)) return v->name;
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
            if (a->rank != 1) decline("a rectangular array");
            return "Array[" + type_text(a->elem) + "]";
        }
        decline("the type " + ir::to_text(*t));
    }

    // ---- classes
    void class_decl(ir::Node* node) {
        const auto* c = ir::get<ir::ClassDecl>(node);
        if (c == nullptr) decline("a member that is not a class");
        const std::string kind = c->kind.value_or("class");
        if (kind != "class" && kind != "interface" && kind != "enum" && kind != "record") decline("a " + kind);
        if (c->name.value_or("").empty()) decline("an anonymous class");
        for (const char* own : {"Unit", "Any", "AnyRef", "AnyVal", "Nothing", "Null", "Int", "Long", "Short", "Byte", "Char", "Float", "Double", "Boolean", "String", "Array", "Option", "List", "Seq", "Map", "Set", "Either", "Some", "None"})
            if (c->name.value_or("") == own) decline("a class named " + std::string(own) + " (the name of a Scala type)");
        if (!c->tparams.empty() || !c->typeparams.empty()) no_calls_on_type_variables(node);
        const std::string name = ident(c->name.value_or("?"));
        std::vector<const ir::MethodDecl*> ctors;
        std::vector<ir::Node*> statics;
        for (ir::Node* m : c->members) {
            if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->kind == "ctor") ctors.push_back(d);
        }
        if (ctors.size() > 1) decline("a class with several constructors");
        std::string head;
        std::string supers;
        if (kind == "interface") {
            std::vector<ir::TypeP> all = c->implements;
            if (c->extends) all.insert(all.begin(), c->extends);
            head = "trait " + name + tparams_text(c->tparams, c->typeparams);
            for (std::size_t i = 0; i < all.size(); ++i) supers += (i == 0 ? " extends " : " with ") + type_text(all[i]);
        } else {
            head = kind == "enum" ? "enum " + name : std::string(has(c->mods, "abstract") ? "abstract " : has(c->mods, "final") ? "" : "open ") + "class " + name + tparams_text(c->tparams, c->typeparams);
            ctor_names_.clear();
            if (!ctors.empty()) {
                // the constructor's parameters are the class's: named apart from the fields (a Scala class cannot have a parameter and a var of one name)
                const std::set<std::string> assigned = assigned_params(*ctors[0]);
                for (ir::Node* pn : ctors[0]->params) {
                    const std::string& n = ir::get<ir::Param>(pn)->sym->name;
                    if (!assigned.count(n)) ctor_names_.insert(n);
                }
                head += "(" + params_text(*ctors[0], true) + ")";
            }
            std::string base;
            if (const auto* e = class_of(c->extends); e != nullptr && e->name != "java.lang.Object") {
                base = type_text(c->extends);
                std::string args;
                if (!ctors.empty()) {
                    std::vector<ir::Node*> stmts = ir::statements(ctors[0]->body);
                    if (stmts.size() == 1)
                        if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
                    if (!stmts.empty())
                        if (const auto* cc = ir::get<ir::CtorCall>(stmts[0]); cc != nullptr && !cc->kind.value_or("").starts_with("this"))
                            for (std::size_t i = 0; i < cc->args.size(); ++i) args += (i ? ", " : "") + expr(cc->args[i]);
                }
                supers = " extends " + base + "(" + args + ")";
            }
            for (std::size_t i = 0; i < c->implements.size(); ++i) supers += std::string(supers.empty() && i == 0 ? " extends " : " with ") + type_text(c->implements[i]);
        }
        line(head + supers + " {");
        ++depth_;
        if (kind == "enum") {
            for (ir::Node* m : c->members) {
                const auto* e = ir::get<ir::EnumConst>(m);
                if (e == nullptr) continue;
                if (e->body != nullptr) decline("an enum constant with a body");
                std::string args;
                for (std::size_t i = 0; i < e->args.size(); ++i) args += (i ? ", " : "") + expr(e->args[i]);
                line("case " + ident(e->sym->name) + (e->args.empty() ? std::string() : " extends " + name + "(" + args + ")"));
            }
        }
        for (ir::Node* m : c->members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                if (f->sym->is_static) statics.push_back(m);
                else field(*f);
            } else if (const auto* d = ir::get<ir::MethodDecl>(m)) {
                if (d->sym && d->sym->is_static) statics.push_back(m);
                else if (d->kind == "ctor") continue;
                else if (d->kind == "init") decline("an instance initialiser block");
                else if (d->kind == "static_init") statics.push_back(m);
                else if (has(d->mods, "GENERATED")) generated_method(*c, *d);
                else method(*c, *d);
            }
        }
        if (!ctors.empty()) constructor_body(*ctors[0]);
        ctor_names_.clear();
        std::vector<ir::Node*> nested;
        for (ir::Node* m : c->members)
            if (ir::is<ir::ClassDecl>(m)) {
                const auto* nc = ir::get<ir::ClassDecl>(m);
                if (!(has(nc->mods, "static") || kind == "interface" || nc->kind.value_or("") != "class")) decline("an inner class that reaches its outer instance");
                nested.push_back(m);
            }
        --depth_;
        line("}");
        if (!statics.empty() || !nested.empty()) {
            blank();
            line("object " + name + " {");
            ++depth_;
            for (ir::Node* m : statics) {
                if (const auto* f = ir::get<ir::FieldDecl>(m)) field(*f);
                else {
                    const auto* d = ir::get<ir::MethodDecl>(m);
                    if (d->kind == "static_init") {
                        ret_type_ = ir::TypeP();
                        body(*d);
                    } else {
                        method(*c, *d, true);
                    }
                }
            }
            for (ir::Node* m : nested) {
                blank();
                class_decl(m);
            }
            --depth_;
            line("}");
        }
    }

    std::string default_value(const ir::TypeP& t) {
        if (const auto* p = prim_of(t)) {
            switch (p->prim) {
                case ir::Prim::Bool: return "false";
                case ir::Prim::U16: return "'\\u0000'";
                case ir::Prim::I64: return "0L";
                case ir::Prim::F32: return "0.0f";
                case ir::Prim::F64: return "0.0";
                case ir::Prim::I8: return "0.toByte";
                case ir::Prim::I16: return "0.toShort";
                default: return "0";
            }
        }
        if (t && std::holds_alternative<ir::TypeVarType>(t->body)) return "null.asInstanceOf[" + type_text(t) + "]";
        return "null";
    }

    // `[T]` or `[T <: Bound]`
    std::string tparams_text(const std::vector<ir::Node*>& tp, const std::vector<std::string>& names) {
        std::string out;
        if (!tp.empty()) {
            for (const ir::Node* n : tp) {
                const auto* t = ir::get<ir::TypeParam>(n);
                if (t == nullptr) decline("a type parameter that is not a name");
                if (!t->bounds.empty()) decline("a bounded type parameter (a bound has not been proved yet)");
                out += std::string(out.empty() ? "" : ", ") + t->name.value_or("T") + (t->bounds.empty() ? std::string() : " <: " + type_text(t->bounds[0]));
            }
        } else {
            for (const std::string& n : names) out += std::string(out.empty() ? "" : ", ") + n;
        }
        return out.empty() ? out : "[" + out + "]";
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
            for (std::size_t i = 0; i < comps.size(); ++i) text += std::string(i ? ", " : "") + comps[i]->sym->name + "=\" + this." + field_id(comps[i]->sym) + " + \"";
            line("override def toString(): String = {");
            line("  return " + text + "]\"");
            line("}");
        } else if (name == "hashCode" && d.params.empty()) {
            line("override def hashCode(): Int = {");
            line("  var h = 0");
            for (const ir::FieldDecl* f : comps) line("  h = 31 * h + java.util.Objects.hashCode(this." + field_id(f->sym) + ")");
            line("  return h");
            line("}");
        } else if (name == "equals" && d.params.size() == 1) {
            line("override def equals(other: Any): Boolean = {");
            line("  if (!other.isInstanceOf[" + self + "]) return false");
            line("  val o = other.asInstanceOf[" + self + "]");
            std::string all = "true";
            for (const ir::FieldDecl* f : comps) all += " && java.util.Objects.equals(this." + field_id(f->sym) + ", o." + field_id(f->sym) + ")";
            line("  return " + all);
            line("}");
        } else if (d.params.empty()) {
            for (const ir::FieldDecl* f : comps)
                if (f->sym->name == name) {
                    line("def " + ident(name) + "(): " + type_text(f->type) + " = {");
                    line("  return this." + field_id(f->sym));
                    line("}");
                    return;
                }
            decline("a generated method " + name);
        } else {
            decline("a generated method " + name);
        }
    }

    void field(const ir::FieldDecl& f) {
        const std::string vis = has(f.mods, "private") ? "private " : has(f.mods, "protected") ? "protected " : "";
        const bool fin = has(f.mods, "final") && f.init != nullptr;
        line(vis + (fin ? "val " : "var ") + field_id(f.sym) + ": " + type_text(f.type) + " = " + (f.init != nullptr ? convert(f.init, f.type) : default_value(f.type)));
    }

    // the parameters the body assigns (or steps): Scala's are values, so they come in as `_name` and are copied into a var of their name
    std::set<std::string> assigned_params(const ir::MethodDecl& d) {
        std::set<std::string> names, params;
        for (ir::Node* pn : d.params) params.insert(ir::get<ir::Param>(pn)->sym->name);
        for (ir::Node* st : ir::statements(d.body)) {
            for (ir::Node* x : ir::walk(st)) {
                ir::Node* target = nullptr;
                if (const auto* a = ir::get<ir::Assign>(x)) target = a->target;
                else if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                const auto* name = target != nullptr ? ir::get<ir::Name>(target) : nullptr;
                if (name != nullptr && name->sym && params.count(name->sym->name)) names.insert(name->sym->name);
            }
        }
        return names;
    }
    void copy_assigned_params(const ir::MethodDecl& d) {
        const std::set<std::string> assigned = assigned_params(d);
        for (ir::Node* pn : d.params) {
            const auto* p = ir::get<ir::Param>(pn);
            if (assigned.count(p->sym->name)) line("var " + ident(p->sym->name) + ": " + type_text(p->type) + " = " + ident("_" + p->sym->name));
        }
    }
    std::set<std::string> ctor_names_;

    std::string params_text(const ir::MethodDecl& d, bool ctor = false) {
        const std::set<std::string> assigned = assigned_params(d);
        std::string out;
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(d.params[i]);
            const std::string pname = ident((assigned.count(p->sym->name) || (ctor && ctor_names_.count(p->sym->name)) ? "_" : "") + p->sym->name);
            const bool varargs = d.sym && d.sym->varargs && i + 1 == d.params.size();
            if (varargs) {
                const auto* a = p->type ? std::get_if<ir::ArrayType>(&p->type->body) : nullptr;
                out += std::string(i ? ", " : "") + pname + ": " + type_text(a != nullptr ? a->elem : p->type) + "*";
            } else {
                out += (i ? ", " : "") + pname + ": " + type_text(p->type);
            }
        }
        return out;
    }

    // the constructor's statements run in the class body, after the fields
    void constructor_body(const ir::MethodDecl& d) {
        std::vector<ir::Node*> stmts = ir::statements(d.body);
        if (stmts.size() == 1)
            if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
        if (!stmts.empty() && ir::is<ir::CtorCall>(stmts[0])) stmts.erase(stmts.begin());
        ret_type_ = ir::TypeP();
        copy_assigned_params(d);
        statements(stmts);
    }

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
        std::string name = ident(d.name.value_or("?"));
        const bool abstract_method = !ir::present(d.body);
        std::string head = has(d.mods, "private") ? "private " : has(d.mods, "protected") ? "protected " : "";
        if (!is_static && overrides(c, d.name.value_or(""), d.params.size())) head += "override ";
        const std::string signature = "def " + name + generic + "(" + params_text(d) + "): " + type_text(d.ret);
        if (abstract_method) {
            line(head + signature);
            return;
        }
        line(head + signature + " = {");
        ++depth_;
        ret_type_ = d.ret;
        body(d);
        --depth_;
        line("}");
    }

    void body(const ir::MethodDecl& d) {
        std::vector<ir::Node*> stmts = ir::statements(d.body);
        if (stmts.size() == 1)
            if (const auto* b = ir::get<ir::Block>(stmts[0])) stmts = b->stmts;
        copy_assigned_params(d);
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

    // a break or a continue of this loop, in its body (not in a loop inside it)
    static void find_jumps(ir::Node* x, int depth, bool& brk, bool& cont) {
        if (x == nullptr) return;
        if (const auto* b = ir::get<ir::Break>(x)) {
            if (depth == 0 || b->label) brk = true;
            return;
        }
        if (ir::is<ir::Continue>(x)) {
            if (depth == 0) cont = true;
            return;
        }
        const bool loop = ir::is<ir::While>(x) || ir::is<ir::DoWhile>(x) || ir::is<ir::For>(x) || ir::is<ir::ForEach>(x) || ir::is<ir::Switch>(x);
        for (ir::Node* c : ir::children(*x)) find_jumps(c, depth + (loop ? 1 : 0), brk, cont);
    }

    // `while` with the break and continue Scala 3 has no word for: boundary.
    void loop(const std::string& head, const ir::Suite& body_suite, bool is_do, ir::Node* cond, const std::vector<ir::Node*>& update) {
        bool brk = false, cont = false;
        for (ir::Node* st : ir::statements(body_suite)) find_jumps(st, 0, brk, cont);
        if (brk && cont) decline("a loop with both a break and a continue");
        if (cont && !update.empty()) {
            // (the update runs after the boundary that continue leaves)
        }
        if (!pending_label_.empty()) decline("a labelled loop");
        if (brk) {
            line("scala.util.boundary {");
            ++depth_;
        }
        if (is_do) {
            line("while ({");
            ++depth_;
            emit_body(body_suite, cont);
            line(expr(cond));
            --depth_;
            line("}) ()");
        } else {
            line(head + " {");
            ++depth_;
            emit_body(body_suite, cont);
            for (ir::Node* u : update) expr_statement(u);
            --depth_;
            line("}");
        }
        if (brk) {
            --depth_;
            line("}");
        }
    }
    void emit_body(const ir::Suite& su, bool in_boundary) {
        if (in_boundary) {
            line("scala.util.boundary {");
            ++depth_;
        }
        block(su);
        if (in_boundary) {
            --depth_;
            line("}");
        }
        loop_continue_ = in_boundary;
    }
    bool loop_continue_ = false;

    void statement(ir::Node* s) {
        if (const auto* b = ir::get<ir::Block>(s)) {
            open_block();
            ++depth_;
            statements(b->stmts);
            --depth_;
            line("}");
        } else if (const auto* l = ir::get<ir::Local>(s)) {
            const bool fin = has(l->mods, "final") && l->init != nullptr;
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
            loop("while (" + expr(w->cond) + ")", w->body, false, nullptr, {});
        } else if (const auto* d = ir::get<ir::DoWhile>(s)) {
            loop("", d->body, true, d->cond, {});
        } else if (const auto* f = ir::get<ir::For>(s)) {
            open_block();
            ++depth_;
            for (ir::Node* init_node : f->init) {
                if (ir::is<ir::Local>(init_node)) statement(init_node);
                else expr_statement(init_node);
            }
            bool brk = false, cont = false;
            for (ir::Node* st : ir::statements(f->body)) find_jumps(st, 0, brk, cont);
            if (cont && !f->update.empty()) decline("a continue in a for loop that has an update");
            loop("while (" + (f->cond != nullptr ? expr(f->cond) : std::string("true")) + ")", f->body, false, nullptr, f->update);
            --depth_;
            line("}");
        } else if (const auto* fe = ir::get<ir::ForEach>(s)) {
            const auto* v = ir::get<ir::Local>(fe->var);
            const bool array = fe->iterable->type && std::holds_alternative<ir::ArrayType>(fe->iterable->type->body);
            loop("for (" + ident(v->sym->name) + " <- " + (array ? expr(fe->iterable) : "scala.jdk.CollectionConverters.IterableHasAsScala(" + expr(fe->iterable) + ").asScala") + ")",
                 ir::Suite(fe->body), false, nullptr, {});
        } else if (const auto* sw = ir::get<ir::Switch>(s)) {
            switch_statement(*sw);
        } else if (const auto* r = ir::get<ir::Return>(s)) {
            line(r->expr != nullptr ? "return " + convert(r->expr, ret_type_) : std::string("return"));
        } else if (const auto* br = ir::get<ir::Break>(s)) {
            if (br->label) decline("a labelled break");
            line("scala.util.boundary.break()");
        } else if (const auto* co = ir::get<ir::Continue>(s)) {
            if (co->label) decline("a labelled continue");
            line("scala.util.boundary.break()");
        } else if (const auto* t = ir::get<ir::Throw>(s)) {
            line("throw " + expr(t->expr));
        } else if (const auto* tr = ir::get<ir::Try>(s)) {
            try_statement(*tr);
        } else if (ir::is<ir::Labeled>(s)) {
            decline("a labelled statement");
        } else if (ir::is<ir::Empty>(s) || ir::is<ir::Comment>(s)) {
            // nothing
        } else if (const auto* u = ir::get<ir::Unsupported>(s)) {
            decline(u->raw.value_or("a construct the front end does not read"));
        } else {
            decline(std::string("a statement of kind ") + std::string(ir::kind_name(*s)));
        }
    }

    void switch_statement(const ir::Switch& sw) {
        if (sw.lifted) decline("a switch over a nullable");
        line(expr(sw.expr) + " match {");
        ++depth_;
        std::string labels;
        bool has_default = false;
        for (std::size_t i = 0; i < sw.cases.size(); ++i) {
            const auto* c = ir::get<ir::Case>(sw.cases[i]);
            if (!c->ranges.empty() || c->null_label) decline("a case range or null case");
            for (const ir::Node* l : c->labels) labels += std::string(labels.empty() ? "" : " | ") + case_label(l, sw.expr->type);
            if (c->is_default) {
                labels += std::string(labels.empty() ? "" : " | ") + "_";
                has_default = true;
            }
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
            line("case " + labels + " =>");
            labels.clear();
            ++depth_;
            statements(list);
            if (list.empty()) line("()");
            --depth_;
        }
        if (!has_default) line("case _ => ()");
        --depth_;
        line("}");
    }

    std::string case_label(const ir::Node* l, const ir::TypeP& type) {
        ir::Node* n = strip(const_cast<ir::Node*>(l));
        if (const auto* s = ir::get<ir::Select>(n); s != nullptr && s->sym && s->sym->kind == ir::SymKind::EnumConst) return type_text(n->type) + "." + ident(s->sym->name);
        return literal(n, type);
    }

    // whether the last statement of the suite is a return or a throw (a handler that ends so has no value to give: `()` would be the wrong type)
    static bool ends_in_jump(const ir::Suite& su) {
        std::vector<ir::Node*> list = ir::statements(su);
        while (!list.empty()) {
            ir::Node* last = list.back();
            if (const auto* b = ir::get<ir::Block>(last)) {
                list = b->stmts;
                continue;
            }
            return ir::is<ir::Return>(last) || ir::is<ir::Throw>(last);
        }
        return false;
    }

    void try_statement(const ir::Try& t) {
        if (!t.resources.empty()) decline("try-with-resources");
        if (t.fault_body != nullptr) decline("a fault block");
        line("try {");
        ++depth_;
        block(ir::Suite(t.body));
        --depth_;
        if (!t.catches.empty()) {
            line("} catch {");
            ++depth_;
            for (const ir::Node* cn : t.catches) {
                const auto* c = ir::get<ir::Catch>(cn);
                if (c->types.size() != 1) decline("a multi-catch");
                if (c->filter != nullptr) decline("a catch filter");
                line("case " + ident(c->sym ? c->sym->name : "e") + ": " + type_text(c->types[0]) + " =>");
                ++depth_;
                block(ir::Suite(c->body));
                if (!ends_in_jump(ir::Suite(c->body))) line("()");
                --depth_;
            }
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

    void expr_statement(ir::Node* e) {
        e = strip(e);
        if (const auto* a = ir::get<ir::Assign>(e)) {
            line(assignment(*a));
        } else if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) {
            const ir::TypeP t = strip(u->x)->type;
            const std::string p = place(u->x);
            const std::string op = u->op == "++" ? "+" : "-";
            if (is_char(numeric_of(t))) line(p + " = (" + p + " " + op + " 1).toChar");
            else if (rank_of(t) == 3 && !prim_name_is_int(t)) line(p + " = (" + p + " " + op + " 1)." + conv_name(prim_of(numeric_of(t))->prim));
            else line(p + " " + op + "= 1");
        } else if (ir::is<ir::Call>(e) || ir::is<ir::New>(e)) {
            line(expr(e));
        } else {
            decline(std::string("an expression statement of kind ") + std::string(ir::kind_name(*e)));
        }
    }
    static bool prim_name_is_int(const ir::TypeP& t) {
        const auto* p = prim_of(numeric_of(t));
        return p != nullptr && p->prim == ir::Prim::I32;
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
        if (is_bool(numeric_of(tt))) return target + " = (" + target + " " + *a.op + " " + expr(a.value) + ")";
        ir::TypeP wide = numeric_of(tt);
        if (is_number(vt) && rank_of(vt) > rank_of(tt)) wide = numeric_of(vt);
        if (rank_of(wide) == 3) wide = ir::i32_type();
        if (*a.op == "<<" || *a.op == ">>" || *a.op == ">>>") return target + " = " + conv("(" + target + " " + *a.op + " " + conv(expr(a.value), vt, ir::i32_type()) + ")", ir::i32_type(), tt);
        return target + " = " + conv("(" + target + " " + *a.op + " " + conv(expr(a.value), vt, wide) + ")", wide, tt);
    }

    // ---- expressions
    std::string convert(ir::Node* x, const ir::TypeP& type) {
        ir::Node* e = strip(x);
        if (const auto* l = ir::get<ir::Lit>(e); l != nullptr && is_number(type) && !std::holds_alternative<std::string>(l->value) && !std::holds_alternative<std::monostate>(l->value) &&
                                                  !std::holds_alternative<bool>(l->value) && is_number(e->type) && is_char(numeric_of(type)) == is_char(numeric_of(e->type)))
            return literal(e, numeric_of(type));
        return conv(expr(x), e->type, type);
    }

    std::string conv(const std::string& text, const ir::TypeP& from_in, const ir::TypeP& to_in) {
        const ir::TypeP from = numeric_of(from_in), to = numeric_of(to_in);
        if (!prim_of(from) || !prim_of(to) || !is_number(from) || !is_number(to)) return text;
        const ir::Prim f = prim_of(from)->prim, t = prim_of(to)->prim;
        if (f == t) return text;
        return "(" + text + ")." + conv_name(t);
    }
    static std::string conv_name(ir::Prim p) {
        switch (p) {
            case ir::Prim::I8: return "toByte";
            case ir::Prim::I16: return "toShort";
            case ir::Prim::U16: return "toChar";
            case ir::Prim::I32: return "toInt";
            case ir::Prim::I64: return "toLong";
            case ir::Prim::F32: return "toFloat";
            case ir::Prim::F64: return "toDouble";
            default: decline("a conversion Scala has no word for");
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
        if (std::holds_alternative<std::monostate>(l->value)) return "null";
        const ir::PrimType* p = prim_of(numeric_of(type));
        if (p == nullptr) p = prim_of(numeric_of(e->type));
        if (p == nullptr) decline("a number of no type");
        if (const double* d = std::get_if<double>(&l->value)) {
            if (std::isnan(*d)) return p->prim == ir::Prim::F32 ? "Float.NaN" : "Double.NaN";
            if (std::isinf(*d)) return *d > 0 ? (p->prim == ir::Prim::F32 ? "Float.PositiveInfinity" : "Double.PositiveInfinity") : (p->prim == ir::Prim::F32 ? "Float.NegativeInfinity" : "Double.NegativeInfinity");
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
                if (v == INT32_MIN) return "Int.MinValue";
                return v < 0 ? "(" + std::to_string(v) + ")" : std::to_string(v);
            case ir::Prim::I64:
                if (v == INT64_MIN) return "Long.MinValue";
                return v < 0 ? "(" + std::to_string(v) + "L)" : std::to_string(v) + "L";
            case ir::Prim::I8: return "(" + std::to_string(v) + ").toByte";
            case ir::Prim::I16: return "(" + std::to_string(v) + ").toShort";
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
        
        const std::string args = args_text(nw.args, nw.sym);
        return "new " + type_text(ac->extends ? ac->extends : n->type) + (interface_base ? std::string() : "(" + args + ")") + " {\n" + members + std::string(static_cast<std::size_t>(depth_) * 2, ' ') + "}";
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

    std::string lambda(ir::Node* n, const ir::Lambda& lam) {
        (void)n;
        std::string ps;
        for (const ir::Node* pn : lam.params) ps += std::string(ps.empty() ? "" : ", ") + ident(ir::get<ir::Param>(pn)->sym->name);
        const std::string head = "((" + ps + ") => ";
        if (!ir::is<ir::Block>(lam.body)) return head + expr(lam.body) + ")";
        std::string value;
        const std::string lines = lambda_lines(lam, value);
        return head + "{\n" + lines + (value.empty() ? std::string() : std::string(static_cast<std::size_t>(depth_ + 1) * 2, ' ') + value + "\n") + std::string(static_cast<std::size_t>(depth_) * 2, ' ') + "})";
    }

    std::string method_ref(ir::Node* n, const ir::MethodRef& m) {
        (void)n;
        const RefCall r = method_ref_call(m);
        return "((" + r.params + ") => " + r.call + ")";
    }

    std::string args_text(const std::vector<ir::Node*>& args, const ir::SymP& sym) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const ir::TypeP want = sym && i < sym->params.size() ? sym->params[i] : ir::TypeP();
            const bool spread = sym && sym->varargs && args.size() == sym->params.size() && i + 1 == args.size() && args[i]->type && std::get_if<ir::ArrayType>(&args[i]->type->body) != nullptr;
            out += (i ? ", " : "") + (spread ? expr(args[i]) + "*" : want && prim_of(want) ? convert(args[i], want) : expr(args[i]));
        }
        return out;
    }

    std::string expr(ir::Node* n) {
        if (n == nullptr) return "()";
        if (ir::is<ir::Lit>(n)) return literal(n, n->type);
        if (const auto* nm = ir::get<ir::Name>(n)) return nm->sym->kind == ir::SymKind::Field ? field_id(nm->sym) : ident((ctor_names_.count(nm->sym->name) ? "_" : "") + nm->sym->name);
        if (ir::is<ir::This>(n)) return "this";
        if (ir::is<ir::Super>(n)) return "super";
        if (ir::is<ir::TypeName>(n)) {
            const auto* c = class_of(n->type);
            if (c == nullptr) decline("a type used as a value");
            return c->name;
        }
        if (const auto* s = ir::get<ir::Select>(n)) {
            if (s->obj == nullptr) return field_id(s->sym);
            return expr(s->obj) + "." + field_id(s->sym);
        }
        if (const auto* p = ir::get<ir::Paren>(n)) return "(" + expr(p->x) + ")";
        if (const auto* c = ir::get<ir::Call>(n)) return call(n, *c);
        if (const auto* lam = ir::get<ir::Lambda>(n)) return lambda(n, *lam);
        if (const auto* mr = ir::get<ir::MethodRef>(n)) return method_ref(n, *mr);
        if (const auto* nw = ir::get<ir::New>(n)) {
            if (nw->body != nullptr) return anonymous_class(n, *nw);
            if (nw->outer != nullptr) decline("an inner class made from its outer instance");
            if (class_of(n->type) == nullptr) decline("a new of something that is not a class");
            return "new " + type_text(n->type) + "(" + args_text(nw->args, nw->sym) + ")";
        }
        if (const auto* na = ir::get<ir::NewArray>(n)) return new_array(n, *na);
        if (const auto* ix = ir::get<ir::Index>(n)) {
            const std::vector<ir::Node*> idx = ir::statements(ix->index);
            if (idx.size() != 1) decline("an index of several arguments");
            return expr(ix->arr) + "(" + conv(expr(idx[0]), idx[0]->type, ir::i32_type()) + ")";
        }
        if (const auto* ln = ir::get<ir::Length>(n)) return expr(ln->arr) + ".length";
        if (const auto* u = ir::get<ir::Unary>(n)) return unary(n, *u);
        if (const auto* b = ir::get<ir::Binary>(n)) return binary(n, *b);
        if (const auto* cc = ir::get<ir::Concat>(n)) {
            std::string out;
            for (std::size_t i = 0; i < cc->parts.size(); ++i) out += (i ? " + " : "") + expr(cc->parts[i]);
            if (cc->parts.size() < 2 || !is_string(strip(cc->parts[0])->type)) out = "\"\" + " + out;
            return "(" + out + ")";
        }
        if (const auto* c = ir::get<ir::Cond>(n)) return "(if (" + expr(c->cond) + ") " + convert(c->then, n->type) + " else " + convert(c->orelse, n->type) + ")";
        if (const auto* c = ir::get<ir::Cast>(n)) return cast(n, *c);
        if (const auto* io = ir::get<ir::InstanceOf>(n)) {
            if (io->binding != nullptr) decline("a pattern variable");
            return "(" + expr(io->x) + ".isInstanceOf[" + type_text(io->test) + "])";
        }
        if (ir::is<ir::Assign>(n)) decline("an assignment used as a value");
        if (const auto* u = ir::get<ir::Unsupported>(n)) decline(u->raw.value_or("a construct the front end does not read"));
        decline(std::string("an expression of kind ") + std::string(ir::kind_name(*n)));
    }

    std::string new_array(ir::Node* n, const ir::NewArray& na) {
        const auto* a = n->type ? std::get_if<ir::ArrayType>(&n->type->body) : nullptr;
        if (a == nullptr) decline("an array of no type");
        if (!na.init.empty()) {
            std::string out = "Array[" + type_text(a->elem) + "](";
            for (std::size_t i = 0; i < na.init.size(); ++i) out += (i ? ", " : "") + convert(na.init[i], a->elem);
            return out + ")";
        }
        if (na.dims.empty()) decline("an array of no size");
        ir::TypeP elem = a->elem;
        for (std::size_t k = 1; k < na.dims.size(); ++k) {
            const auto* inner = elem ? std::get_if<ir::ArrayType>(&elem->body) : nullptr;
            if (inner == nullptr) decline("an array made with more sizes than it has dimensions");
            elem = inner->elem;
        }
        std::string out = "Array.ofDim[" + type_text(elem) + "](";
        for (std::size_t i = 0; i < na.dims.size(); ++i) out += (i ? ", " : "") + conv(expr(na.dims[i]), na.dims[i]->type, ir::i32_type());
        return out + ")";
    }

    std::string unary(ir::Node* n, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") {   // Scala has neither form: a block steps the variable and gives the old or the new value
            ir::Node* place = strip(u.x);
            const auto* sel = ir::get<ir::Select>(place);
            const bool simple = ir::is<ir::Name>(place) || (sel != nullptr && (sel->obj == nullptr || ir::is<ir::This>(sel->obj) || ir::is<ir::TypeName>(sel->obj) || ir::is<ir::Name>(sel->obj)));
            if (!simple) decline("an increment of something that is not a variable or a field");
            const std::string p = expr(u.x);
            const ir::TypeP t = place->type;
            const std::string op = u.op == "++" ? "+" : "-";
            std::string step;
            if (is_char(numeric_of(t))) step = p + " = (" + p + " " + op + " 1).toChar";
            else if (rank_of(t) == 3 && !prim_name_is_int(t)) step = p + " = (" + p + " " + op + " 1)." + conv_name(prim_of(numeric_of(t))->prim);
            else step = p + " " + op + "= 1";
            return u.postfix ? "({ val __v = " + p + "; " + step + "; __v })" : "({ " + step + "; " + p + " })";
        }
        const std::string x = expr(u.x);
        if (u.op == "!") return "(!" + x + ")";
        if (u.op == "~") return "(~" + conv(x, strip(u.x)->type, n->type) + ")";
        if (u.op == "-") return "(-" + conv(x, strip(u.x)->type, n->type) + ")";
        if (u.op == "+") return conv(x, strip(u.x)->type, n->type);
        decline("the unary operator " + u.op);
    }

    std::string binary(ir::Node* n, const ir::Binary& b) {
        const ir::TypeP lt = strip(b.left)->type, rt = strip(b.right)->type;
        const bool comparison = b.op == "==" || b.op == "!=" || b.op == "<" || b.op == ">" || b.op == "<=" || b.op == ">=";
        if (b.op == "&&" || b.op == "||") return "(" + expr(b.left) + " " + b.op + " " + expr(b.right) + ")";
        const bool numbers = is_number(lt) && is_number(rt);
        if ((b.op == "==" || b.op == "!=") && !numbers && !(is_bool(numeric_of(lt)) && is_bool(numeric_of(rt)))) {
            const std::string eq = "(" + expr(b.left) + ".asInstanceOf[AnyRef] eq " + expr(b.right) + ".asInstanceOf[AnyRef])";
            return b.op == "==" ? eq : "(!" + eq + ")";
        }
        if (b.op == "<<" || b.op == ">>" || b.op == ">>>") return "(" + conv(expr(b.left), lt, n->type) + " " + b.op + " " + conv(expr(b.right), rt, ir::i32_type()) + ")";
        ir::TypeP common = numeric_of(n->type);
        if (comparison && numbers) common = rank_of(lt) >= rank_of(rt) ? numeric_of(lt) : numeric_of(rt);
        if (comparison && numbers && rank_of(common) == 3) common = ir::i32_type();
        std::string left = expr(b.left), right = expr(b.right);
        if (is_number(common) && numbers) {
            left = conv(left, lt, common);
            right = conv(right, rt, common);
        }
        std::string text = "(" + left + " " + b.op + " " + right + ")";
        if (!comparison && is_number(common) && numbers) text = conv(text, common, n->type);
        return text;
    }

    std::string cast(ir::Node* n, const ir::Cast& c) {
        const ir::TypeP from = strip(c.x)->type, to = n->type;
        const std::string x = expr(c.x);
        if (c.implicit) return conv(x, from, to);
        if (is_number(from) && is_number(to)) return conv(x, from, to);
        if (is_void(to)) return x;
        return "(" + x + ".asInstanceOf[" + type_text(to) + "])";
    }

    std::string call(ir::Node* n, const ir::Call& c) {
        if (!c.sym || c.form == ir::CallForm::Indirect) decline("a call through a function pointer");
        const std::string owner = c.sym->owner.value_or("");
        const std::string callee = ident(c.sym->name);
        const std::string args = args_text(c.args, c.sym);
        const bool of_enum = owner == "java.lang.Enum" || (classes_.count(owner) && classes_.at(owner)->kind.value_or("") == "enum");
        if (of_enum && c.args.empty()) {
            if (c.sym->is_static && c.sym->name == "values") return owner + ".values";
            if (!c.sym->is_static && c.target != nullptr && c.sym->name == "ordinal") return expr(c.target) + ".ordinal";
            if (!c.sym->is_static && c.target != nullptr && c.sym->name == "name") return expr(c.target) + ".toString";
        }
        if (owner == "java.lang.Character" && c.sym->is_static && (c.sym->name == "toUpperCase" || c.sym->name == "toLowerCase") && c.args.size() == 1) {
            const bool as_int = n->type && prim_of(n->type) && prim_of(n->type)->prim == ir::Prim::I32;
            return "java.lang.Character." + c.sym->name + "(" + args + ")" + (as_int ? ".toInt" : "");
        }
        if (c.sym->is_static || (c.target != nullptr && ir::is<ir::TypeName>(c.target))) return owner + "." + callee + "(" + args + ")";
        if (c.target == nullptr) return callee + "(" + args + ")";
        return expr(c.target) + "." + callee + "(" + args + ")";
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Writer writer(units);
    return writer.write();
}

std::optional<std::filesystem::path> find_scalac() {
    if (const auto env = fs::get_env("CB_SCALAC")) {
        const std::filesystem::path p = fs::from_text(*env);
        if (std::filesystem::is_regular_file(p)) return p;
    }
    const auto path_var = fs::get_env("PATH");
    if (!path_var) return std::nullopt;
    for (const std::string_view dir : text::split(*path_var, ';')) {
        if (dir.empty()) continue;
        for (const char* name : {"scalac.bat", "scalac.exe", "scalac"}) {
            const std::filesystem::path p = fs::from_text(dir) / name;
            if (std::filesystem::is_regular_file(p)) return p;
        }
    }
    // the project's own toolchains folder (toolchains/scala/scala3-<version>/bin/scalac.bat), found from the working folder upwards
    std::error_code ec;
    for (std::filesystem::path dir = std::filesystem::current_path(ec); !ec && !dir.empty(); dir = dir.parent_path()) {
        for (std::filesystem::directory_iterator version(dir / "toolchains" / "scala", ec), end; !ec && version != end; version.increment(ec)) {
            const std::filesystem::path p = version->path() / "bin" / "scalac.bat";
            if (std::filesystem::is_regular_file(p)) return p;
        }
        ec.clear();
        if (dir == dir.parent_path()) break;
    }
    return std::nullopt;
}

}  // namespace cb::translate::backends::scala_l2
