// translate/backends/java_l2.cpp -- see java_l2.hpp.
#include "translate/backends/java_l2.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "core/text.hpp"

namespace cb::translate::backends::java_l2 {

namespace {

// Java operator precedence (higher binds tighter).
constexpr int kAtom = 17, kPost = 16, kUnary = 15, kMul = 13, kAdd = 12, kShift = 11, kRel = 10, kEq = 9, kBitAnd = 8, kXor = 7, kBitOr = 6, kAnd = 5, kOr = 4,
              kCond = 3, kAssign = 2;

// An expression's text and the precedence of its outermost operator.
struct Ex {
    std::string code;
    int prec = kAtom;
    // the text, in parentheses when its operator binds looser than `min`
    std::string at(int min) const { return prec >= min ? code : "(" + code + ")"; }
};

int binary_prec(std::string_view op) {
    if (op == "*" || op == "/" || op == "%") return kMul;
    if (op == "+" || op == "-") return kAdd;
    if (op == "<<" || op == ">>" || op == ">>>") return kShift;
    if (op == "<" || op == ">" || op == "<=" || op == ">=") return kRel;
    if (op == "==" || op == "!=") return kEq;
    if (op == "&") return kBitAnd;
    if (op == "^") return kXor;
    if (op == "|") return kBitOr;
    if (op == "&&") return kAnd;
    if (op == "||") return kOr;
    return 0;
}

bool is_java_keyword(std::string_view n) {
    static const std::set<std::string_view> words = {
        "abstract", "assert", "boolean", "break", "byte", "case", "catch", "char", "class", "const", "continue", "default", "do", "double", "else", "enum",
        "extends", "final", "finally", "float", "for", "goto", "if", "implements", "import", "instanceof", "int", "interface", "long", "native", "new",
        "package", "private", "protected", "public", "return", "short", "static", "strictfp", "super", "switch", "synchronized", "this", "throw", "throws",
        "transient", "try", "void", "volatile", "while", "true", "false", "null", "_"};
    return words.contains(n);
}

// The last component of a qualified name.
const std::string* class_of(const ir::TypeP& t);
std::string simple_of(const std::string& qname) {
    const std::size_t dot = qname.rfind('.');
    return dot == std::string::npos ? qname : qname.substr(dot + 1);
}

// A name written in Java: a name that is a keyword gets a trailing underscore (a rule set restating another language's names meets them).
std::string ident(const std::string& name) { return is_java_keyword(name) ? name + "_" : name; }

const std::string* class_of(const ir::TypeP& t) {
    const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr;
    return c != nullptr ? &c->name : nullptr;
}

// A class name as Java writes it: java.lang's without the package, a nested class with dots.
std::string class_name(const std::string& qname) {
    constexpr std::string_view kLang = "java.lang.";
    std::string name = qname;
    if (name.starts_with(kLang) && name.find('.', kLang.size()) == std::string::npos) name = name.substr(kLang.size());
    for (char& c : name)
        if (c == '$') c = '.';
    return name;
}

// UTF-8 text as UTF-16 units (a byte that is not well-formed UTF-8 stands for itself).
std::u16string utf16_of(std::string_view s) {
    std::u16string out;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp = c;
        std::size_t len = 1;
        if (c >= 0xF0 && i + 3 < s.size() + 0) cp = c & 0x07, len = 4;
        else if (c >= 0xE0) cp = c & 0x0F, len = 3;
        else if (c >= 0xC0) cp = c & 0x1F, len = 2;
        if (len > 1) {
            if (i + len > s.size()) len = 1, cp = c;
            else
                for (std::size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += static_cast<char16_t>(0xD800 + (cp >> 10));
            out += static_cast<char16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            out += static_cast<char16_t>(cp);
        }
    }
    return out;
}

std::string spell_unit_escape(char32_t c) { return std::format("\\u{:04x}", static_cast<unsigned>(c)); }

// Text in a Java literal's quotes: printable ASCII as itself, the rest as UTF-16 escapes.
std::string escaped(std::string_view utf8, char quote) {
    std::string out;
    const std::u16string units = utf16_of(utf8);
    for (const char16_t u : units) {
        switch (u) {
            case u'\n': out += "\\n"; break;
            case u'\r': out += "\\r"; break;
            case u'\t': out += "\\t"; break;
            case u'\b': out += "\\b"; break;
            case u'\f': out += "\\f"; break;
            case u'\\': out += "\\\\"; break;
            default:
                if (u == static_cast<char16_t>(quote)) {
                    out += '\\';
                    out += quote;
                } else if (u >= 0x20 && u < 0x7f) {
                    out += static_cast<char>(u);
                } else {
                    out += spell_unit_escape(u);
                }
        }
    }
    return out;
}

std::string char_escaped(char16_t u) {
    switch (u) {
        case u'\n': return "\\n";
        case u'\r': return "\\r";
        case u'\t': return "\\t";
        case u'\b': return "\\b";
        case u'\f': return "\\f";
        case u'\\': return "\\\\";
        case u'\'': return "\\'";
        default: break;
    }
    if (u >= 0x20 && u < 0x7f) return std::string(1, static_cast<char>(u));
    return spell_unit_escape(u);
}

std::string double_text(double v) {
    if (std::isnan(v)) return "Double.NaN";
    if (std::isinf(v)) return v > 0 ? "Double.POSITIVE_INFINITY" : "Double.NEGATIVE_INFINITY";
    std::string s = std::format("{}", v);
    if (s.find_first_of(".eE") == std::string::npos) s += ".0";
    return s;
}

std::string float_text(double v) {
    if (std::isnan(v)) return "Float.NaN";
    if (std::isinf(v)) return v > 0 ? "Float.POSITIVE_INFINITY" : "Float.NEGATIVE_INFINITY";
    const float f = static_cast<float>(v);
    std::string s = std::format("{}", f);
    if (s.find_first_of(".eE") == std::string::npos) s += ".0";
    return s + "f";
}

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }

// ---- types ---------------------------------------------------------------------------------------------------------------------------------

std::string type_str(const ir::TypeP& type);

std::string type_args(const std::vector<ir::TypeP>& args) {
    if (args.empty()) return {};
    std::string out = "<";
    for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + type_str(args[i]);
    return out + ">";
}

std::string type_str(const ir::TypeP& type) {
    if (!type) return "void";
    const ir::Type::Body& body = type->body;
    if (const auto* p = std::get_if<ir::PrimType>(&body)) {
        switch (p->prim) {
            case ir::Prim::Bool: return "boolean";
            case ir::Prim::I8: return "byte";
            case ir::Prim::I16: return "short";
            case ir::Prim::I32: return "int";
            case ir::Prim::I64: return "long";
            case ir::Prim::U16: return "char";
            case ir::Prim::F32: return "float";
            case ir::Prim::F64: return "double";
            default: decline("the type " + ir::to_text(*type) + " has no Java form (Java has no unsigned integers and no C types)");
        }
    }
    if (std::holds_alternative<ir::VoidType>(body)) return "void";
    if (std::holds_alternative<ir::NullType>(body)) return "Object";
    if (const auto* c = std::get_if<ir::ClassType>(&body)) return class_name(c->name) + type_args(c->args);
    if (const auto* v = std::get_if<ir::TypeVarType>(&body)) return v->name;
    if (const auto* w = std::get_if<ir::WildcardType>(&body)) {
        if (!w->bound) return "?";
        return std::string("? ") + (w->bound->mode == ir::BoundMode::Extends ? "extends " : "super ") + type_str(w->bound->type);
    }
    if (const auto* a = std::get_if<ir::ArrayType>(&body)) {
        if (a->rank != 1) decline("a rectangular array of " + std::to_string(a->rank) + " dimensions has no Java form");
        return type_str(a->elem) + "[]";
    }
    decline("the type " + ir::to_text(*type) + " has no Java form");
}

// ---- the writer ----------------------------------------------------------------------------------------------------------------------------

class Writer {
public:
    explicit Writer(const std::map<std::string, const ir::ClassDecl*>& classes) : classes_(classes) {}

    std::string unit(const ir::Unit& u) {
        if (u.package && !u.package->empty()) line("package " + *u.package + ";"), blank();
        for (const std::string& i : u.imports) line("import " + i + ";");
        if (!u.imports.empty()) blank();
        for (ir::Node* t : u.types) {
            class_decl(t);
            blank();
        }
        return out_;
    }

private:
    const std::map<std::string, const ir::ClassDecl*>& classes_;   // the program's classes by qualified name

    // Whether class `from` has class `of` among its supertypes (the program's own).
    bool derives(const std::string& from, const std::string& of, int depth = 0) const {
        if (from == of) return true;
        if (depth > 32) return false;
        const auto it = classes_.find(from);
        if (it == classes_.end()) return false;
        const ir::ClassDecl& c = *it->second;
        const auto up = [&](const ir::TypeP& t) {
            const std::string* q = class_of(t);
            return q != nullptr && derives(*q, of, depth + 1);
        };
        if (up(c.extends)) return true;
        for (const ir::TypeP& i : c.implements)
            if (up(i)) return true;
        return false;
    }

    std::string out_;
    int depth_ = 0;
    std::string owner_;          // the simple name of the class being written (a constructor's name)
    std::string current_;        // the qualified name of the class being written ("" for an anonymous one)
    bool anonymous_ = false;     // writing an anonymous class's members: no constructors

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }
    void blank() { out_ += '\n'; }

    // ---- declarations
    static std::string mods_text(const std::vector<std::string>& mods, bool method = false) {
        std::string out;
        for (const std::string& m : mods) {
            if (m == "iterator" || m == "async" || m == "expression_tree") decline("the modifier " + m + " has no Java form");
            if (m == "default" && !method) continue;
            if (m == "GENERATED" || m == "IMPLICIT" || m == "generated" || m == "synthetic") continue;
            if (m == "unsafe" || m == "extern" || m == "partial" || m == "readonly" || m == "internal" || m == "new" || m == "override" || m == "virtual" ||
                m == "params")
                continue;
            out += m + " ";
        }
        return out;
    }

    std::string tparams_text(const std::vector<ir::Node*>& tparams, const std::vector<std::string>& names) {
        if (!tparams.empty()) {
            std::string out = "<";
            bool first = true;
            for (const ir::Node* n : tparams) {
                const auto* tp = ir::get<ir::TypeParam>(n);
                if (tp == nullptr) continue;
                if (!first) out += ", ";
                first = false;
                out += tp->name.value_or("T");
                if (!tp->bounds.empty()) {
                    out += " extends ";
                    for (std::size_t i = 0; i < tp->bounds.size(); ++i) out += (i ? " & " : "") + type_str(tp->bounds[i]);
                }
            }
            return out + "> ";
        }
        if (names.empty()) return {};
        std::string out = "<";
        for (std::size_t i = 0; i < names.size(); ++i) out += (i ? ", " : "") + names[i];
        return out + "> ";
    }

    void class_decl(ir::Node* node) {
        const auto* c = ir::get<ir::ClassDecl>(node);
        if (c == nullptr) decline("a member the Java back end does not know");
        const std::string kind = c->kind.value_or("class");
        if (kind != "class" && kind != "interface" && kind != "enum" && kind != "record") decline("a " + kind + " has no Java form");
        const std::string name = c->name.value_or(simple_of(c->qname.value_or("X")));
        std::string head = mods_text(c->mods);
        const bool saved_anon = anonymous_;
        const std::string saved_owner = owner_;
        anonymous_ = false;
        owner_ = name;
        const std::string saved_current = current_;
        current_ = c->qname.value_or("");
        if (kind == "record") {
            head += "record " + name + tparams_text(c->tparams, c->typeparams);
            head.erase(head.find_last_not_of(' ') + 1);
            head += "(" + record_components(*c) + ")";
        } else {
            head += (kind == "interface" ? "interface " : kind == "enum" ? "enum " : "class ") + name;
            std::string tp = tparams_text(c->tparams, c->typeparams);
            if (!tp.empty()) head += tp.substr(0, tp.size() - 1);
        }
        if (kind == "interface") {
            std::vector<ir::TypeP> supers = c->implements;
            if (c->extends) supers.insert(supers.begin(), c->extends);
            if (!supers.empty()) {
                head += " extends ";
                for (std::size_t i = 0; i < supers.size(); ++i) head += (i ? ", " : "") + type_str(supers[i]);
            }
        } else {
            if (c->extends && kind == "class" && type_str(c->extends) != "Object") head += " extends " + type_str(c->extends);
            if (!c->implements.empty()) {
                head += " implements ";
                for (std::size_t i = 0; i < c->implements.size(); ++i) head += (i ? ", " : "") + type_str(c->implements[i]);
            }
        }
        line(head + " {");
        ++depth_;
        members(*c, kind);
        --depth_;
        line("}");
        anonymous_ = saved_anon;
        owner_ = saved_owner;
        current_ = saved_current;
    }

    std::string record_components(const ir::ClassDecl& c) {
        std::string out;
        bool first = true;
        for (const ir::Node* m : c.members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr || (f->sym && f->sym->is_static)) continue;
            if (!first) out += ", ";
            first = false;
            out += type_str(f->type) + " " + ident(f->sym->name);
        }
        return out;
    }

    void members(const ir::ClassDecl& c, const std::string& kind) {
        bool enum_constants = false;
        for (ir::Node* m : c.members) {
            if (const auto* e = ir::get<ir::EnumConst>(m)) {
                (void)e;
                enum_constants = true;
            }
        }
        if (enum_constants) {
            std::vector<ir::Node*> constants;
            for (ir::Node* m : c.members)
                if (ir::is<ir::EnumConst>(m)) constants.push_back(m);
            for (std::size_t i = 0; i < constants.size(); ++i) {
                const auto* e = ir::get<ir::EnumConst>(constants[i]);
                std::string text = e->sym->name;
                if (!e->args.empty()) {
                    text += "(";
                    for (std::size_t a = 0; a < e->args.size(); ++a) text += (a ? ", " : "") + expr(e->args[a]).at(0);
                    text += ")";
                }
                if (e->body != nullptr) {
                    line(text + " {");
                    ++depth_;
                    const auto* body = ir::get<ir::ClassDecl>(e->body);
                    const bool saved = anonymous_;
                    anonymous_ = true;
                    if (body != nullptr) members(*body, "class");
                    anonymous_ = saved;
                    --depth_;
                    line(std::string("}") + (i + 1 < constants.size() ? "," : ";"));
                } else {
                    line(text + (i + 1 < constants.size() ? "," : ";"));
                }
            }
        } else if (kind == "enum") {
            line(";");
        }
        for (ir::Node* m : c.members) {
            if (ir::is<ir::EnumConst>(m)) continue;
            member(m, kind);
        }
    }

    void member(ir::Node* m, const std::string& kind) {
        if (const auto* f = ir::get<ir::FieldDecl>(m)) {
            if (kind == "record" && f->sym && !f->sym->is_static) return;   // a component, written in the header
            std::string text = mods_text(f->mods) + type_str(f->type) + " " + ident(f->sym->name);
            if (f->init != nullptr) text += " = " + init_expr(f->init, f->type);
            line(text + ";");
            return;
        }
        if (const auto* d = ir::get<ir::MethodDecl>(m)) return method(*d, kind);
        if (ir::is<ir::ClassDecl>(m)) {
            blank();
            class_decl(m);
            return;
        }
        if (ir::is<ir::Property>(m)) decline("a property reached the Java back end (a rule set turns properties into methods)");
        decline(std::string("a member of kind ") + std::string(ir::kind_name(*m)) + " has no Java form");
    }

    void method(const ir::MethodDecl& d, const std::string& class_kind) {
        const std::string kind = d.kind.value_or("method");
        if (kind == "static_init" || kind == "init") {
            blank();
            line(kind == "static_init" ? "static {" : "{");
            ++depth_;
            block_body(d.body);
            --depth_;
            line("}");
            return;
        }
        if (kind == "ctor" && anonymous_) return;
        if (kind != "method" && kind != "ctor") decline("a " + kind + " has no Java form");
        const bool ctor = kind == "ctor";
        if (class_kind == "record" && (std::find(d.mods.begin(), d.mods.end(), "GENERATED") != d.mods.end() || std::find(d.mods.begin(), d.mods.end(), "IMPLICIT") != d.mods.end())) return;   // the record's own members, written by the header
        const bool body_present = ir::present(d.body);
        blank();
        std::string head = mods_text(d.mods, true);
        if (ctor && class_kind == "record" && !body_present) return;
        head += tparams_text(d.tparams, d.typeparams);
        if (!ctor) head += type_str(d.ret) + " ";
        head += ctor ? owner_ : ident(d.name.value_or(d.sym ? d.sym->name : "m"));
        head += "(";
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(d.params[i]);
            if (p == nullptr) decline("a parameter the Java back end does not know");
            if (i) head += ", ";
            head += mods_text(p->mods);
            const bool varargs = d.sym && d.sym->varargs && i + 1 == d.params.size();
            if (varargs) {
                const auto* a = p->type ? std::get_if<ir::ArrayType>(&p->type->body) : nullptr;
                head += (a != nullptr ? type_str(a->elem) : type_str(p->type)) + "... ";
            } else {
                head += type_str(p->type) + " ";
            }
            head += ident(p->sym->name);
        }
        head += ")";
        if (!d.throws.empty()) {
            head += " throws ";
            for (std::size_t i = 0; i < d.throws.size(); ++i) head += (i ? ", " : "") + type_str(d.throws[i]);
        }
        if (!body_present) {
            line(head + ";");
            return;
        }
        line(head + " {");
        ++depth_;
        block_body(d.body);
        --depth_;
        line("}");
    }

    // ---- statements
    void statements(const ir::Suite& suite) {
        for (ir::Node* s : ir::statements(suite)) statement(s);
    }

    // A statement written as the body of a control statement: a block's braces are the control statement's own.
    void body(const ir::Suite& suite, const std::string& head, const std::string& tail = {}) {
        line(head + " {");
        ++depth_;
        const std::vector<ir::Node*> list = ir::statements(suite);
        if (list.size() == 1) {
            if (const auto* b = ir::get<ir::Block>(list[0])) {
                for (ir::Node* s : b->stmts) statement(s);
                --depth_;
                line("}" + tail);
                return;
            }
        }
        for (ir::Node* s : list) statement(s);
        --depth_;
        line("}" + tail);
    }

    std::string local_text(const ir::Local& l) {
        std::string text = mods_text(l.mods) + type_str(l.type) + " " + ident(l.sym->name);
        if (l.init != nullptr) text += " = " + init_expr(l.init, l.type);
        return text;
    }

    // An initialiser: an array initialiser `{...}` is written bare for a declaration.
    std::string init_expr(ir::Node* e, const ir::TypeP&) { return expr(e).at(0); }

    void statement(ir::Node* s) {
        if (s == nullptr) return;
        if (const auto* b = ir::get<ir::Block>(s)) {
            line("{");
            ++depth_;
            for (ir::Node* t : b->stmts) statement(t);
            --depth_;
            line("}");
        } else if (const auto* l = ir::get<ir::Local>(s)) {
            line(local_text(*l) + ";");
        } else if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            line(expr(e->expr).at(0) + ";");
        } else if (const auto* i = ir::get<ir::If>(s)) {
            if_chain(*i, "if");
        } else if (const auto* w = ir::get<ir::While>(s)) {
            body(w->body, "while (" + expr(w->cond).at(0) + ")");
        } else if (const auto* dw = ir::get<ir::DoWhile>(s)) {
            line("do {");
            ++depth_;
            block_body(dw->body);
            --depth_;
            line("} while (" + expr(dw->cond).at(0) + ");");
        } else if (const auto* f = ir::get<ir::For>(s)) {
            std::string head = "for (";
            std::string init;
            bool all_locals = !f->init.empty();
            for (const ir::Node* n : f->init) all_locals = all_locals && ir::is<ir::Local>(n);
            if (all_locals) {
                const auto* first = ir::get<ir::Local>(f->init[0]);
                init = mods_text(first->mods) + type_str(first->type) + " ";
                for (std::size_t k = 0; k < f->init.size(); ++k) {
                    const auto* decl = ir::get<ir::Local>(f->init[k]);
                    if (type_str(decl->type) != type_str(first->type)) decline("a for loop declaring variables of different types");
                    init += (k ? ", " : "") + ident(decl->sym->name) + (decl->init != nullptr ? " = " + expr(decl->init).at(0) : std::string());
                }
            } else {
                for (std::size_t k = 0; k < f->init.size(); ++k) init += (k ? ", " : "") + expr(f->init[k]).at(0);
            }
            head += init + "; " + (f->cond != nullptr ? expr(f->cond).at(0) : std::string()) + "; ";
            for (std::size_t k = 0; k < f->update.size(); ++k) head += (k ? ", " : "") + expr(f->update[k]).at(0);
            body(f->body, head + ")");
        } else if (const auto* fe = ir::get<ir::ForEach>(s)) {
            const auto* v = ir::get<ir::Local>(fe->var);
            body(ir::Suite(fe->body), "for (" + mods_text(v->mods) + type_str(v->type) + " " + ident(v->sym->name) + " : " + expr(fe->iterable).at(0) + ")");
        } else if (const auto* sw = ir::get<ir::Switch>(s)) {
            if (sw->lifted) decline("a switch over a nullable");
            line("switch (" + expr(sw->expr).at(0) + ") {");
            ++depth_;
            cases(sw->cases);
            --depth_;
            line("}");
        } else if (const auto* br = ir::get<ir::Break>(s)) {
            if (br->value != nullptr) decline("a break that carries a value");
            line(br->label ? "break " + *br->label + ";" : "break;");
        } else if (const auto* co = ir::get<ir::Continue>(s)) {
            line(co->label ? "continue " + *co->label + ";" : "continue;");
        } else if (const auto* r = ir::get<ir::Return>(s)) {
            line(r->expr != nullptr ? "return " + expr(r->expr).at(0) + ";" : "return;");
        } else if (const auto* t = ir::get<ir::Throw>(s)) {
            line("throw " + expr(t->expr).at(0) + ";");
        } else if (const auto* tr = ir::get<ir::Try>(s)) {
            try_statement(*tr);
        } else if (const auto* lb = ir::get<ir::Labeled>(s)) {
            line((lb->label ? *lb->label : std::string("L")) + ":");
            for (ir::Node* inner : ir::statements(lb->body)) statement(inner);
        } else if (const auto* sy = ir::get<ir::Sync>(s)) {
            line("synchronized (" + expr(sy->lock).at(0) + ") {");
            ++depth_;
            block_body(ir::Suite(sy->body));
            --depth_;
            line("}");
        } else if (const auto* em = ir::get<ir::Empty>(s)) {
            if (em->note) line("// " + *em->note);
        } else if (const auto* cm = ir::get<ir::Comment>(s)) {
            line("// " + cm->text.value_or(""));
        } else if (const auto* lc = ir::get<ir::LocalClass>(s)) {
            class_decl(lc->decl);
        } else if (const auto* as = ir::get<ir::Assert>(s)) {
            line("assert " + expr(as->cond).at(0) + (as->detail != nullptr ? " : " + expr(as->detail).at(0) : std::string()) + ";");
        } else if (const auto* cc = ir::get<ir::CtorCall>(s)) {
            const std::string kind = cc->kind.value_or("this");
            if (kind.ends_with(":implicit")) return;
            std::string text = kind.starts_with("super") ? "super(" : "this(";
            for (std::size_t k = 0; k < cc->args.size(); ++k) text += (k ? ", " : "") + expr(cc->args[k]).at(0);
            line(text + ");");
        } else if (const auto* y = ir::get<ir::Yield>(s)) {
            line("yield " + expr(y->expr).at(0) + ";");
        } else if (ir::is<ir::Goto>(s) || ir::is<ir::Region>(s)) {
            decline("a goto or an unstructured region has no Java form");
        } else if (ir::is<ir::MachineFragment>(s)) {
            decline("hand-written machine code has no Java form");
        } else if (ir::is<ir::YieldReturn>(s) || ir::is<ir::YieldBreak>(s)) {
            decline("an iterator method (yield) has no Java form");
        } else if (const auto* u = ir::get<ir::Unsupported>(s)) {
            decline(u->raw.value_or("a construct the front end does not read"));
        } else {
            decline(std::string("a statement of kind ") + std::string(ir::kind_name(*s)) + " has no Java form");
        }
    }

    void block_body(const ir::Suite& suite) {
        const std::vector<ir::Node*> list = ir::statements(suite);
        if (list.size() == 1)
            if (const auto* b = ir::get<ir::Block>(list[0])) {
                for (ir::Node* s : b->stmts) statement(s);
                return;
            }
        for (ir::Node* s : list) statement(s);
    }

    void if_chain(const ir::If& i, const std::string& lead) {
        body(i.then, lead + " (" + expr(i.cond).at(0) + ")");
        if (!ir::present(i.orelse)) return;
        const std::vector<ir::Node*> rest = ir::statements(i.orelse);
        if (rest.size() == 1 && ir::is<ir::If>(rest[0])) {
            if_chain(*ir::get<ir::If>(rest[0]), "else if");
            return;
        }
        body(i.orelse, "else");
    }

    void try_statement(const ir::Try& t) {
        if (t.fault_body != nullptr) decline("a fault block has no Java form");
        std::string head = "try";
        if (!t.resources.empty()) {
            head += " (";
            for (std::size_t k = 0; k < t.resources.size(); ++k) {
                head += k ? "; " : "";
                if (const auto* l = ir::get<ir::Local>(t.resources[k])) head += local_text(*l);
                else head += expr(t.resources[k]).at(0);
            }
            head += ")";
        }
        body(ir::Suite(t.body), head);
        for (const ir::Node* cn : t.catches) {
            const auto* c = ir::get<ir::Catch>(cn);
            if (c->filter != nullptr) decline("a catch with a filter (when)");
            std::string types;
            for (std::size_t k = 0; k < c->types.size(); ++k) types += (k ? " | " : "") + type_str(c->types[k]);
            body(ir::Suite(c->body), "catch (" + types + " " + ident(c->sym ? c->sym->name : "e") + ")");
        }
        if (t.finally_body != nullptr) body(ir::Suite(t.finally_body), "finally");
    }

    void cases(const std::vector<ir::Node*>& list) {
        for (const ir::Node* cn : list) {
            const auto* c = ir::get<ir::Case>(cn);
            if (c->null_label || !c->ranges.empty()) decline("a case with null or a range of values");
            for (const ir::Node* l : c->labels) line("case " + case_label(l) + ":");
            if (c->is_default) line("default:");
            ++depth_;
            for (ir::Node* s : c->body) statement(s);
            --depth_;
        }
    }

    std::string case_label(const ir::Node* l) {
        if (const auto* n = ir::get<ir::Name>(l))
            if (n->sym && n->sym->kind == ir::SymKind::EnumConst) return n->sym->name;
        if (const auto* s = ir::get<ir::Select>(l))
            if (s->sym && s->sym->kind == ir::SymKind::EnumConst) return s->sym->name;
        return expr(const_cast<ir::Node*>(l)).at(0);
    }

    // ---- expressions
    std::string args_text(const std::vector<ir::Node*>& args) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + expr(args[i]).at(0);
        return out;
    }

    Ex lit(const ir::Node& n, const ir::Lit& l) {
        const ir::PrimType* prim = n.type ? std::get_if<ir::PrimType>(&n.type->body) : nullptr;
        if (std::holds_alternative<std::monostate>(l.value)) return {"null", kAtom};
        if (const bool* b = std::get_if<bool>(&l.value)) return {*b ? "true" : "false", kAtom};
        if (const std::string* s = std::get_if<std::string>(&l.value)) {
            if (prim != nullptr && prim->prim == ir::Prim::U16) {
                const std::u16string units = utf16_of(*s);
                return {"'" + char_escaped(units.empty() ? u'?' : units[0]) + "'", kAtom};
            }
            return {"\"" + escaped(*s, '"') + "\"", kAtom};
        }
        if (const double* d = std::get_if<double>(&l.value)) {
            if (prim != nullptr && prim->prim == ir::Prim::F32) return {float_text(*d), kAtom};
            std::string t = double_text(*d);
            return {t, (t[0] == '-') ? kUnary : kAtom};
        }
        std::int64_t v = 0;
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) v = *i;
        else v = static_cast<std::int64_t>(std::get<std::uint64_t>(l.value));
        const ir::Prim kind = prim != nullptr ? prim->prim : ir::Prim::I32;
        switch (kind) {
            case ir::Prim::I64: return {std::to_string(v) + "L", v < 0 ? kUnary : kAtom};
            case ir::Prim::I8: return {"(byte) " + std::to_string(v), kUnary};
            case ir::Prim::I16: return {"(short) " + std::to_string(v), kUnary};
            case ir::Prim::U16: return {"'" + char_escaped(static_cast<char16_t>(v)) + "'", kAtom};
            case ir::Prim::F32: return {float_text(static_cast<double>(v)), kAtom};
            case ir::Prim::F64: return {double_text(static_cast<double>(v)), kAtom};
            case ir::Prim::I32:
            case ir::Prim::Bool: return {std::to_string(v), v < 0 ? kUnary : kAtom};
            default: decline("an integer literal of type " + ir::to_text(*n.type) + " has no Java form");
        }
    }

    Ex qualifier(ir::Node* obj) {
        if (obj == nullptr) return {};
        if (ir::is<ir::TypeName>(obj)) return {type_str(obj->type), kAtom};
        return expr(obj);
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) return {"", kAtom};
        if (const auto* l = ir::get<ir::Lit>(n)) return lit(*n, *l);
        if (const auto* nm = ir::get<ir::Name>(n)) return {ident(nm->sym->name), kAtom};
        if (const auto* s = ir::get<ir::Select>(n)) {
            if (s->obj == nullptr) return {ident(s->sym->name), kAtom};
            return {qualifier(s->obj).at(kPost) + "." + ident(s->sym->name), kPost};
        }
        if (ir::is<ir::TypeName>(n)) return {type_str(n->type), kAtom};
        if (const auto* t = ir::get<ir::This>(n)) {
            if (t->qualifier) return {type_str(t->qualifier) + ".this", kAtom};
            const std::string* of = n->type ? class_of(n->type) : nullptr;   // the enclosing instance's `this`: a This typed as another class
            if (of != nullptr && !of->empty() && !derives(current_, *of)) return {type_str(n->type) + ".this", kAtom};
            return {"this", kAtom};
        }
        if (const auto* su = ir::get<ir::Super>(n)) return {su->qualifier ? type_str(su->qualifier) + ".super" : std::string("super"), kAtom};
        if (const auto* c = ir::get<ir::Call>(n)) {
            if (c->form == ir::CallForm::Indirect) decline("a call through a function pointer");
            const std::string name = ident(c->sym->name);
            if (c->target == nullptr) return {name + "(" + args_text(c->args) + ")", kPost};
            return {qualifier(c->target).at(kPost) + "." + name + "(" + args_text(c->args) + ")", kPost};
        }
        if (const auto* nw = ir::get<ir::New>(n)) return new_expr(*n, *nw);
        if (const auto* na = ir::get<ir::NewArray>(n)) return new_array(*n, *na);
        if (const auto* ix = ir::get<ir::Index>(n)) {
            if (ix->sym) decline("an indexer");
            const std::vector<ir::Node*> idx = ir::statements(ix->index);
            if (idx.size() != 1) decline("an array index of several arguments");
            return {expr(ix->arr).at(kPost) + "[" + expr(idx[0]).at(0) + "]", kPost};
        }
        if (const auto* ln = ir::get<ir::Length>(n)) return {expr(ln->arr).at(kPost) + ".length", kPost};
        if (const auto* u = ir::get<ir::Unary>(n)) return unary(*u);
        if (const auto* b = ir::get<ir::Binary>(n)) {
            if (b->op == "??" || b->lift != ir::Lift::None || b->sym) decline("the operator " + b->op + " as the source meant it has no Java form");
            const int p = binary_prec(b->op);
            if (p == 0) decline("the operator " + b->op + " has no Java form");
            return {expr(b->left).at(p) + " " + b->op + " " + expr(b->right).at(p + 1), p};
        }
        if (const auto* cc = ir::get<ir::Concat>(n)) {
            std::string out;
            const auto is_string = [](const ir::Node* part) {
                const auto* c = part->type ? std::get_if<ir::ClassType>(&part->type->body) : nullptr;
                return c != nullptr && c->name == "java.lang.String";
            };
            if (cc->parts.size() < 2 || !(is_string(cc->parts[0]) || is_string(cc->parts[1]))) out = "\"\" + ";
            for (std::size_t i = 0; i < cc->parts.size(); ++i) out += (i ? " + " : "") + expr(cc->parts[i]).at(kAdd + 1);
            return {out, kAdd};
        }
        if (const auto* a = ir::get<ir::Assign>(n)) {
            if (a->sym || a->via || a->eval || a->lift != ir::Lift::None) decline("an assignment through an accessor, an address or a user operator");
            return {expr(a->target).at(kPost) + " " + (a->op ? *a->op : std::string()) + "= " + expr(a->value).at(kAssign), kAssign};
        }
        if (const auto* c = ir::get<ir::Cond>(n))
            return {expr(c->cond).at(kCond + 1) + " ? " + expr(c->then).at(kAssign) + " : " + expr(c->orelse).at(kCond), kCond};
        if (const auto* c = ir::get<ir::Cast>(n)) {
            if (c->implicit) return expr(c->x);
            return {"(" + type_str(n->type) + ") " + expr(c->x).at(kUnary), kUnary};
        }
        if (const auto* io = ir::get<ir::InstanceOf>(n)) {
            std::string text = expr(io->x).at(kRel) + " instanceof " + type_str(io->test);
            if (const auto* b = ir::get<ir::Local>(io->binding)) text += " " + ident(b->sym->name);
            return {text, kRel};
        }
        if (const auto* cl = ir::get<ir::ClassLit>(n)) return {type_str(cl->of) + ".class", kAtom};
        if (const auto* lam = ir::get<ir::Lambda>(n)) return lambda(*lam);
        if (const auto* mr = ir::get<ir::MethodRef>(n)) {
            const std::string mode = mr->mode.value_or("invoke");
            const std::string target = mr->target != nullptr ? qualifier(mr->target).at(kPost) : std::string();
            if (mode == "new") return {target + "::new", kAtom};
            return {target + "::" + ident(mr->sym->name), kAtom};
        }
        if (const auto* se = ir::get<ir::SwitchExpr>(n)) {
            std::string saved;
            std::swap(saved, out_);
            const int d = depth_;
            line("switch (" + expr(se->expr).at(0) + ") {");
            ++depth_;
            cases(se->cases);
            --depth_;
            line("}");
            std::swap(saved, out_);
            std::string text = saved;
            while (!text.empty() && text.back() == '\n') text.pop_back();
            // the text was written at the current depth: join its lines into one expression, each on its own line under the first
            std::string joined;
            for (const std::string_view l : text::lines(text)) {
                std::string_view t = l;
                while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
                joined += (joined.empty() ? "" : " ") + std::string(t);
            }
            (void)d;
            return {joined, kAtom};
        }
        if (const auto* p = ir::get<ir::Paren>(n)) return {"(" + expr(p->x).at(0) + ")", kAtom};
        if (const auto* u = ir::get<ir::Unsupported>(n)) decline(u->raw.value_or("a construct the front end does not read"));
        if (ir::is<ir::Default>(n)) return default_value(n->type);
        decline(std::string("an expression of kind ") + std::string(ir::kind_name(*n)) + " has no Java form");
    }

    Ex default_value(const ir::TypeP& type) {
        if (type && type->is_prim()) {
            const auto& p = std::get<ir::PrimType>(type->body);
            if (p.prim == ir::Prim::Bool) return {"false", kAtom};
            if (p.prim == ir::Prim::U16) return {"'\\u0000'", kAtom};
            if (p.prim == ir::Prim::I64) return {"0L", kAtom};
            if (p.prim == ir::Prim::F32) return {"0.0f", kAtom};
            if (p.prim == ir::Prim::F64) return {"0.0", kAtom};
            if (p.prim == ir::Prim::I8 || p.prim == ir::Prim::I16) return {"(" + type_str(type) + ") 0", kUnary};
            return {"0", kAtom};
        }
        return {"null", kAtom};
    }

    Ex unary(const ir::Unary& u) {
        const std::string& op = u.op;
        if (u.lift != ir::Lift::None || u.overflow) decline("the operator " + op + " as the source meant it has no Java form");
        if (op != "-" && op != "+" && op != "!" && op != "~" && op != "++" && op != "--") decline("the unary operator " + op + " has no Java form");
        if ((op == "++" || op == "--") && u.postfix) return {expr(u.x).at(kPost) + op, kPost};
        std::string operand = expr(u.x).at(kUnary);
        if (!operand.empty() && (operand[0] == op[0] && (op == "-" || op == "+"))) operand = "(" + operand + ")";
        if ((op == "++" || op == "--") && !operand.empty() && (operand[0] == '+' || operand[0] == '-')) operand = "(" + operand + ")";
        return {op + operand, kUnary};
    }

    Ex new_expr(const ir::Node& n, const ir::New& nw) {
        if (nw.memory && *nw.memory != ir::MemoryModel::Gc) decline("an allocation that is not the collector's");
        std::string type = type_str(n.type);
        if (nw.body != nullptr) {
            const auto* body = ir::get<ir::ClassDecl>(nw.body);
            if (body != nullptr) {
                if (body->extends && !(body->extends && type_str(body->extends) == "Object")) type = type_str(body->extends);
                else if (!body->implements.empty()) type = type_str(body->implements[0]);
            }
        }
        std::string text = nw.outer != nullptr ? expr(nw.outer).at(kPost) + ".new " + simple_of(type) : "new " + type;
        text += "(" + args_text(nw.args) + ")";
        if (nw.body != nullptr) {
            std::string saved;
            std::swap(saved, out_);
            const int d = depth_;
            depth_ = 0;
            const bool saved_anon = anonymous_;
            anonymous_ = true;
            const auto* body = ir::get<ir::ClassDecl>(nw.body);
            ++depth_;
            if (body != nullptr) members(*body, "class");
            --depth_;
            anonymous_ = saved_anon;
            depth_ = d;
            std::swap(saved, out_);
            // `saved` now holds the members, written at depth 1: indent them under the current line
            std::string indented;
            for (const std::string_view l : text::lines(saved)) {
                indented.append(static_cast<std::size_t>(depth_) * 4, ' ');
                indented += std::string(l) + "\n";
            }
            text += " {\n" + indented + std::string(static_cast<std::size_t>(depth_) * 4, ' ') + "}";
        }
        return {text, kPost};
    }

    Ex new_array(const ir::Node& n, const ir::NewArray& na) {
        if (!na.init.empty() || na.dims.empty()) {
            std::string t = type_str(n.type);
            return {"new " + t + array_initialiser(na.init, na.elem), kPost};
        }
        // `new T[a][b]` then the array dimensions the element type itself has
        auto [total, inner] = ir::dims(n.type);   // the array's own dimensions: the sized ones first, then those left open (`new int[3][]`)
        std::string text = "new " + type_str(inner);
        for (const ir::Node* d : na.dims) text += "[" + expr(const_cast<ir::Node*>(d)).at(0) + "]";
        for (std::size_t i = na.dims.size(); i < total; ++i) text += "[]";
        return {text, kPost};
    }

    std::string array_initialiser(const std::vector<ir::Node*>& init, const ir::TypeP& elem) {
        std::string out = "{";
        for (std::size_t i = 0; i < init.size(); ++i) {
            out += i ? ", " : "";
            const auto* nested = ir::get<ir::NewArray>(init[i]);
            if (nested != nullptr && !nested->init.empty() && elem && std::holds_alternative<ir::ArrayType>(elem->body))
                out += array_initialiser(nested->init, std::get<ir::ArrayType>(elem->body).elem);
            else
                out += expr(init[i]).at(0);
        }
        return out + "}";
    }

    Ex lambda(const ir::Lambda& l) {
        std::string head = "(";
        for (std::size_t i = 0; i < l.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(l.params[i]);
            head += (i ? ", " : "") + ident(p->sym->name);
        }
        head += ") -> ";
        if (const auto* b = ir::get<ir::Block>(l.body)) {
            std::string saved;
            std::swap(saved, out_);
            const int d = depth_;
            depth_ = 0;
            ++depth_;
            for (ir::Node* s : b->stmts) statement(s);
            --depth_;
            depth_ = d;
            std::swap(saved, out_);
            std::string text = head + "{\n";
            for (const std::string_view line_text : text::lines(saved)) {
                text.append(static_cast<std::size_t>(depth_) * 4, ' ');
                text += std::string(line_text) + "\n";
            }
            text += std::string(static_cast<std::size_t>(depth_) * 4, ' ') + "}";
            return {text, kAssign};
        }
        return {head + expr(l.body).at(kAssign), kAssign};
    }
};

}  // namespace

std::string type_text(const ir::TypeP& type) { return type_str(type); }

std::vector<File> files(std::span<ir::Node* const> units) {
    std::vector<File> out;
    std::map<std::string, const ir::ClassDecl*> classes;
    for (ir::Node* node : units)
        for (ir::Node* n : ir::walk(node))
            if (const auto* c = ir::get<ir::ClassDecl>(n); c != nullptr && c->qname && !c->qname->empty()) classes[*c->qname] = c;
    for (ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) decline("a node that is not a compilation unit");
        // one file for each top-level type, each with the unit's package and imports
        for (ir::Node* type : unit->types) {
            const auto* c = ir::get<ir::ClassDecl>(type);
            if (c == nullptr) decline("a top-level member that is not a type");
            ir::Unit single;
            single.package = unit->package;
            single.imports = unit->imports;
            single.types = {type};
            Writer writer(classes);
            std::string name = c->name.value_or(simple_of(c->qname.value_or("X")));
            std::string folder = unit->package ? *unit->package : std::string();
            for (char& ch : folder)
                if (ch == '.') ch = '/';
            out.push_back({(folder.empty() ? std::string() : folder + "/") + name + ".java", writer.unit(single)});
        }
    }
    return out;
}

}  // namespace cb::translate::backends::java_l2
