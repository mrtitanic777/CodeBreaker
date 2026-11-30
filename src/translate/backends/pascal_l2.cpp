// cb-unity: alone
// translate/backends/pascal_l2.cpp -- see pascal_l2.hpp.
#include "translate/backends/pascal_l2.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <format>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::translate::backends::pascal_l2 {

namespace {

// Pascal operator precedence (higher binds tighter): relational, additive (+ - or xor), multiplicative (* / div mod and shl shr), unary (not -), atom.
constexpr int kRel = 1, kAdd = 2, kMul = 3, kUnary = 4, kAtom = 5;

struct Ex {
    std::string code;
    int prec = kAtom;
    std::string at(int min) const { return prec >= min ? code : "(" + code + ")"; }
};

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }

std::string lower(const std::string& s) { return text::lower(s); }

// Names Pascal reserves or the runtime library defines that a program's own local names must not shadow (compared in lower case: Pascal ignores case).
bool is_reserved(const std::string& name) {
    static const std::set<std::string> words = {
        "and", "array", "as", "asm", "begin", "case", "class", "const", "constructor", "destructor", "div", "do", "downto", "else", "end", "except", "exports",
        "false", "file", "finalization", "finally", "for", "function", "goto", "if", "implementation", "in", "inherited", "initialization", "inline", "interface",
        "is", "label", "library", "mod", "nil", "not", "object", "of", "on", "or", "out", "packed", "private", "procedure", "program", "property", "protected",
        "public", "raise", "record", "repeat", "result", "self", "set", "shl", "shr", "string", "then", "threadvar", "to", "true", "try", "type", "unit", "until",
        "uses", "var", "while", "with", "xor", "write", "writeln", "length", "copy", "inc", "dec", "ord", "chr", "exit", "halt", "break", "continue", "byte",
        "word", "integer", "int64", "boolean", "double", "single", "char", "pos", "high", "low", "abs", "sqr", "sqrt", "trunc", "round", "odd", "new", "dispose",
        "free", "create", "destroy", "message", "default", "cardinal", "smallint", "shortint", "qword", "tobject", "exception", "inttostr", "setlength"};
    return words.contains(lower(name));
}

std::string simple_of(const std::string& qname) {
    const std::size_t dot = qname.rfind('.');
    return dot == std::string::npos ? qname : qname.substr(dot + 1);
}

std::string sanitized(const std::string& qname) {
    std::string out;
    for (const char c : qname) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return out;
}

const ir::ClassType* class_type_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }

bool is_string_name(const std::string& n) { return n == "java.lang.String" || n == "System.String" || n == "string"; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_type_of(t);
    return c != nullptr && is_string_name(c->name);
}

// The library exceptions a program only raises itself (the runtime never raises them), written as classes of the unit.
std::string lib_exception_class(const std::string& n) {
    if (n == "java.lang.IllegalStateException" || n == "System.InvalidOperationException") return "EIllegalState";
    if (n == "java.lang.IllegalArgumentException" || n == "System.ArgumentException") return "EIllegalArgument";
    if (n == "java.lang.UnsupportedOperationException" || n == "System.NotSupportedException") return "EUnsupportedOperation";
    return {};
}

bool is_exception_name(const std::string& n) {
    return n == "java.lang.Exception" || n == "java.lang.RuntimeException" || n == "java.lang.Throwable" || n == "System.Exception";
}

bool is_integral(ir::Prim p) { return p != ir::Prim::Bool && p != ir::Prim::F32 && p != ir::Prim::F64 && p != ir::Prim::F80; }
bool is_float(ir::Prim p) { return p == ir::Prim::F32 || p == ir::Prim::F64 || p == ir::Prim::F80; }

// What the program's classes are, as Pascal names them.
struct Cls {
    const ir::ClassDecl* decl = nullptr;
    std::string qname, pname, kind;       // kind: class interface enum record
    std::string lang;
    std::string base_q;                   // the program class it extends ("" when none)
    std::string lib_base;                 // the mapped library exception class it extends
    bool exception = false;               // derives from a library exception
    std::vector<std::string> ifaces;      // program interfaces it implements
};

std::string guid_of(const std::string& name) {
    std::uint64_t h = 1469598103934665603ull;
    for (const char c : name) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    std::uint64_t g = h * 0x9E3779B97F4A7C15ull + 0x1234567;
    return std::format("{{{:08X}-{:04X}-{:04X}-{:04X}-{:012X}}}", static_cast<std::uint32_t>(h >> 32), static_cast<std::uint32_t>(h >> 16) & 0xFFFF,
                       static_cast<std::uint32_t>(h) & 0xFFFF, static_cast<std::uint32_t>(g >> 48) & 0xFFFF, g & 0xFFFFFFFFFFFFull);
}

class Emitter {
public:
    explicit Emitter(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> run() {
        collect();
        interface_section();   // (first for what its declarations decline: the reason a program is refused is its structure's before its bodies')
        std::string impl;
        for (const std::string& q : class_order_) impl += implementation(classes_.at(q));
        std::string text = "{$mode delphi}{$modeswitch advancedrecords}{$H+}{$SCOPEDENUMS ON}{$INTERFACES CORBA}\nunit Prog;\n\ninterface\n\nuses SysUtils" + std::string(uses_typinfo_ ? ", TypInfo" : "") + ";\n\n";
        text += interface_section();
        text += "implementation\n\n";
        text += "function jbool_java(b: Boolean): string;\nbegin\n  if b then Result := 'true' else Result := 'false';\nend;\n\n";
        text += "function jbool_cs(b: Boolean): string;\nbegin\n  if b then Result := 'True' else Result := 'False';\nend;\n\n";
        text += impl;
        if (!init_.empty()) {
            text += "initialization\n";
            for (const std::string& l : init_) text += "  " + l + "\n";
            text += "\n";
        }
        text += "end.\n";
        std::vector<File> out;
        out.push_back({"Prog.pas", text});
        const std::string entry = entry_();
        if (!entry.empty()) out.push_back({"Main.lpr", "{$mode delphi}{$H+}\nprogram Main;\n{$APPTYPE CONSOLE}\n\nuses Prog;\n\nbegin\n" + entry + "end.\n"});
        return out;
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, Cls> classes_;
    std::vector<std::string> class_order_;      // program order
    std::set<std::string> member_names_;         // every method's name, lower case: locals keep clear of them
    bool uses_typinfo_ = false;
    std::set<std::string> used_lib_exceptions_;

    struct Alias {
        std::string name, decl;
        bool record_elem = false;
    };
    std::vector<Alias> aliases_;
    std::map<std::string, std::string> alias_by_text_;
    std::vector<std::string> init_;              // the unit's initialization

    // ---- one routine being written
    struct Routine {
        std::map<std::string, std::string> names;
        std::set<std::string> used;
        std::vector<std::pair<std::string, std::string>> vars;
        int temps = 0;
        std::string body;
        int depth = 1;
        std::vector<std::string> pre;            // statements a pending expression needs first
        const Cls* owner = nullptr;
        std::string where;
        bool function = false;
        bool in_loop_cond = false;
    };
    Routine r_;
    std::string lang_ = "java";                  // the source language of the class being written

    // ---- the program's classes
    void gather(const ir::ClassDecl& c, const std::string& lang) {
        Cls k;
        k.decl = &c;
        k.qname = c.qname.value_or(c.name.value_or("X"));
        k.lang = lang;
        std::string kind = c.kind.value_or("class");
        if (kind == "struct") kind = "record";
        k.kind = kind;
        if (kind == "enum") k.pname = "T" + sanitized(k.qname);
        else if (kind == "interface") k.pname = "I" + sanitized(k.qname);
        else k.pname = "T" + sanitized(k.qname);
        classes_[k.qname] = k;
        class_order_.push_back(k.qname);
        for (const ir::Node* m : c.members) {
            if (const auto* inner = ir::get<ir::ClassDecl>(m)) gather(*inner, lang);
            if (const auto* meth = ir::get<ir::MethodDecl>(m)) member_names_.insert(lower(pmethod_name(meth->name.value_or(meth->sym ? meth->sym->name : ""))));
            if (const auto* prop = ir::get<ir::Property>(m)) member_names_.insert(lower(prop->sym->name));
        }
    }

    void collect() {
        for (ir::Node* node : units_) {
            const auto* u = ir::get<ir::Unit>(node);
            if (u == nullptr) continue;
            const std::string lang = u->lang.value_or("java");
            for (ir::Node* t : u->types)
                if (const auto* c = ir::get<ir::ClassDecl>(t)) gather(*c, lang);
        }
        for (auto& [q, k] : classes_) {
            const ir::ClassDecl& c = *k.decl;
            if (const auto* e = class_type_of(c.extends)) {
                if (classes_.contains(e->name) && k.kind == "interface") k.ifaces.push_back(e->name);
                else if (classes_.contains(e->name)) k.base_q = e->name;
                else if (is_exception_name(e->name)) k.exception = true;
                else if (!lib_exception_class(e->name).empty()) k.exception = true, k.lib_base = lib_exception_class(e->name), used_lib_exceptions_.insert(k.lib_base);
                else if (e->name != "java.lang.Object" && e->name != "System.Object" && e->name != "java.lang.Enum" && e->name != "System.Enum" &&
                         e->name != "System.ValueType" && e->name != "java.lang.Record")
                    decline("the class " + q + " extends the library class " + e->name + ", which has no Pascal form yet");
            }
            for (const ir::TypeP& i : c.implements) {
                const auto* ic = class_type_of(i);
                if (ic != nullptr && classes_.contains(ic->name)) k.ifaces.push_back(ic->name);
                else if (ic != nullptr) decline("the class " + q + " implements the library interface " + ic->name + ", which has no Pascal form yet");
            }
        }
        for (auto& [q, k] : classes_)   // an exception class is one whose chain reaches a library exception
            for (std::string b = k.base_q; !b.empty() && !k.exception; b = classes_.at(b).base_q)
                if (classes_.at(b).exception) k.exception = true;
    }

    const Cls* find_class(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() ? nullptr : &it->second;
    }

    // ---- names
    static std::string pmethod_name(const std::string& n) {
        if (n == "toString" || n == "ToString") return "ToString";
        if (n == "<init>") return "Create";
        static const std::set<std::string> taken = {"free", "create", "destroy", "classname", "equals", "gethashcode", "classtype", "inheritsfrom", "newinstance",
                                                    "afterconstruction", "beforedestruction", "dispatch", "message", "unitname"};
        if (is_reserved(n) || taken.contains(lower(n))) return n + "_";
        return n;
    }
    static std::string pfield_name(const std::string& n) { return "f_" + n; }

    // ---- types
    std::string alias_for(const std::string& elem, const std::string& decl_rhs, bool record_elem) {
        const std::string key = decl_rhs;
        if (const auto it = alias_by_text_.find(key); it != alias_by_text_.end()) return it->second;
        const std::string name = "TArr" + std::to_string(aliases_.size() + 1) + "_" + sanitized(elem);
        aliases_.push_back({name, name + " = " + decl_rhs + ";", record_elem});
        alias_by_text_[key] = name;
        return name;
    }

    std::string ty(const ir::TypeP& t) {
        if (!t) decline("a value of no type");
        const auto& body = t->body;
        if (const auto* p = std::get_if<ir::PrimType>(&body)) {
            switch (p->prim) {
                case ir::Prim::Bool: return "Boolean";
                case ir::Prim::I8: return "ShortInt";
                case ir::Prim::I16: return "SmallInt";
                case ir::Prim::I32: return "Integer";
                case ir::Prim::I64: return "Int64";
                case ir::Prim::U8: return "Byte";
                case ir::Prim::U16: return "Word";
                case ir::Prim::U32: return "Cardinal";
                case ir::Prim::U64: return "QWord";
                case ir::Prim::F32: return "Single";
                case ir::Prim::F64: return "Double";
                default: decline("the type " + ir::to_text(*t) + " has no Pascal form");
            }
        }
        if (const auto* c = std::get_if<ir::ClassType>(&body)) {
            if (!c->args.empty()) decline("the generic type " + c->name + " has no Pascal form yet");
            if (is_string_name(c->name)) return "string";
            if (c->name == "java.lang.Object" || c->name == "System.Object") return "TObject";
            if (is_exception_name(c->name)) return "Exception";
            if (const std::string lib = lib_exception_class(c->name); !lib.empty()) {
                used_lib_exceptions_.insert(lib);
                return lib;
            }
            if (const Cls* k = find_class(c->name)) return k->pname;
            decline("the library type " + c->name + " has no Pascal form yet");
        }
        if (std::holds_alternative<ir::NullType>(body)) return "TObject";
        if (const auto* a = std::get_if<ir::ArrayType>(&body)) {
            if (a->rank != 1) decline("a rectangular array of " + std::to_string(a->rank) + " dimensions has no Pascal form yet");
            const std::string elem = ty(a->elem);
            const bool record_elem = [&] {
                const auto* ec = class_type_of(a->elem);
                const Cls* k = ec ? find_class(ec->name) : nullptr;
                return k != nullptr && k->kind == "record";
            }();
            if (a->count) return alias_for(elem, "array[0.." + std::to_string(*a->count - 1) + "] of " + elem, record_elem);
            return alias_for(elem, "array of " + elem, record_elem);
        }
        decline("the type " + ir::to_text(*t) + " has no Pascal form");
    }

    bool is_char(const ir::TypeP& t) const {
        const auto* p = prim_of(t);
        return p != nullptr && p->prim == ir::Prim::U16 && (p->encoding.has_value() || lang_ == "java");
    }
    bool integral_type(const ir::TypeP& t) const {
        const auto* p = prim_of(t);
        return p != nullptr && is_integral(p->prim);
    }
    bool float_type(const ir::TypeP& t) const {
        const auto* p = prim_of(t);
        return p != nullptr && is_float(p->prim);
    }
    bool unsigned_type(const ir::TypeP& t) const {
        const auto* p = prim_of(t);
        return p != nullptr && (p->prim == ir::Prim::U8 || p->prim == ir::Prim::U16 || p->prim == ir::Prim::U32 || p->prim == ir::Prim::U64);
    }
    // Arithmetic in a type narrower than 64 bits is done wider by the compiler: the result is cast back to wrap as the source's does.
    bool narrow(const ir::TypeP& t) const {
        const auto* p = prim_of(t);
        return p != nullptr && is_integral(p->prim) && p->prim != ir::Prim::I64 && p->prim != ir::Prim::U64;
    }

    // ---- the routine's variables
    std::string unique_name(const std::string& wanted) {
        std::string base = is_reserved(wanted) || member_names_.contains(lower(wanted)) || classes_.contains(wanted) ? wanted + "_" : wanted;
        std::string name = base;
        for (int i = 1; r_.used.contains(lower(name)); ++i) name = base + "_" + std::to_string(i);
        r_.used.insert(lower(name));
        return name;
    }
    // Every use of a variable carries a symbol of its own: they are one variable when they say the same name, owner and type.
    static std::string sym_key(const ir::SymP& sym) {
        return sym->name + "|" + sym->owner.value_or("") + "|" + (sym->type ? ir::to_text(*sym->type) : std::string());
    }
    std::string lv(const ir::SymP& sym) {
        if (!sym) decline("a variable with no symbol");
        const std::string key = sym_key(sym);
        const auto it = r_.names.find(key);
        if (it != r_.names.end()) return it->second;
        const std::string n = unique_name(sym->name.empty() ? "v" : sym->name);
        r_.names[key] = n;
        return n;
    }
    std::string declare_local(const ir::SymP& sym, const ir::TypeP& type) {
        const std::string n = lv(sym);
        for (const auto& v : r_.vars)
            if (v.first == n) return n;
        r_.vars.emplace_back(n, ty(type ? type : sym->type));
        return n;
    }
    std::string temp(const ir::TypeP& type) {
        std::string n;
        do n = "tmp_" + std::to_string(++r_.temps);
        while (r_.used.contains(lower(n)));
        r_.used.insert(lower(n));
        r_.vars.emplace_back(n, ty(type));
        return n;
    }

    void line(const std::string& s) {
        r_.body.append(static_cast<std::size_t>(r_.depth) * 2, ' ');
        r_.body += s;
        r_.body += '\n';
    }
    void flush_pre() {
        std::vector<std::string> pre = std::move(r_.pre);
        r_.pre.clear();
        for (const std::string& p : pre) line(p);
    }

    // ---- literals and text
    std::string string_literal(const std::string& s) const {
        std::string out;
        bool open = false;
        const auto close = [&] {
            if (open) out += '\'';
            open = false;
        };
        for (const unsigned char c : s) {
            if (c >= 0x80) decline("text that is not ASCII (Pascal's string encoding differs by compiler and mode)");
            if (c >= 0x20 && c < 0x7f) {
                if (!open) out += '\'', open = true;
                out += static_cast<char>(c);
                if (c == '\'') out += '\'';
            } else {
                close();
                out += "#" + std::to_string(c);
            }
        }
        close();
        return out.empty() ? "''" : out;
    }

    std::string jbool() const { return lang_ == "csharp" ? "jbool_cs" : "jbool_java"; }

    // A node's value as a Pascal string.
    Ex strof(ir::Node* n) {
        if (const auto* p = ir::get<ir::Paren>(n)) return strof(p->x);
        const ir::TypeP& t = n->type;
        if (const auto* lit = ir::get<ir::Lit>(n); lit != nullptr && is_string(t) && std::holds_alternative<std::string>(lit->value))
            return {string_literal(std::get<std::string>(lit->value)), kAtom};
        if (const auto* c = ir::get<ir::Concat>(n)) return concat(c->parts);
        if (is_string(t)) return expr(n);
        if (is_char(t)) return {"Chr(" + expr(n).code + ")", kAtom};
        if (const auto* p = prim_of(t)) {
            if (p->prim == ir::Prim::Bool) return {jbool() + "(" + expr(n).code + ")", kAtom};
            if (is_float(p->prim)) decline("a floating-point number in text (" + r_.where + "): Pascal writes it differently from the source language");
            return {"IntToStr(" + expr(n).code + ")", kAtom};
        }
        if (const auto* c = class_type_of(t); c != nullptr && find_class(c->name) != nullptr) return {expr(n).at(kAtom) + ".ToString", kAtom};
        decline("a value of the type " + (t ? ir::to_text(*t) : std::string("?")) + " in text (" + r_.where + ")");
    }
    Ex concat(const std::vector<ir::Node*>& parts) {
        std::string out;
        for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? " + " : "") + strof(parts[i]).at(kMul);
        return {out.empty() ? "''" : out, kAdd};
    }

    // ---- expressions
    static bool pure(ir::Node* n) {
        if (n == nullptr) return true;
        if (ir::is<ir::Lit>(n) || ir::is<ir::Name>(n) || ir::is<ir::This>(n) || ir::is<ir::TypeName>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return pure(s->obj);
        if (const auto* b = ir::get<ir::Binary>(n)) return pure(b->left) && pure(b->right);
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op != "++" && u->op != "--" && pure(u->x);
        if (const auto* p = ir::get<ir::Paren>(n)) return pure(p->x);
        if (const auto* c = ir::get<ir::Cast>(n)) return pure(c->x);
        if (const auto* l = ir::get<ir::Length>(n)) return pure(l->arr);
        if (const auto* c = ir::get<ir::Cond>(n)) return pure(c->cond) && pure(c->then) && pure(c->orelse);
        return false;
    }

    std::string wrap(const ir::TypeP& t, const std::string& code) { return narrow(t) ? ty(t) + "(" + code + ")" : code; }

    Ex arith(const std::string& op, const Ex& l, const Ex& r, const ir::TypeP& result, const ir::TypeP& lt) {
        const bool strings = is_string(result);
        if (op == "+" && strings) return {l.at(kMul) + " + " + r.at(kMul), kAdd};
        if (op == "&&") return {l.at(kUnary) + " and " + r.at(kUnary), kMul};
        if (op == "||") return {l.at(kUnary) + " or " + r.at(kUnary), kAdd};
        const bool boolean = prim_of(result) != nullptr && prim_of(result)->prim == ir::Prim::Bool;
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
            const char* o = op == "==" ? " = " : op == "!=" ? " <> " : op == "<" ? " < " : op == "<=" ? " <= " : op == ">" ? " > " : " >= ";
            return {l.at(kAdd) + o + r.at(kAdd), kRel};
        }
        if (op == "&" || op == "|" || op == "^") {
            const char* o = op == "&" ? " and " : op == "|" ? " or " : " xor ";
            const int level = op == "&" ? kMul : kAdd;
            return {l.at(kUnary) + o + r.at(kUnary), level};
        }
        (void)boolean;
        if (op == "+" || op == "-") return {wrap(result, l.at(kAdd) + " " + op + " " + r.at(kMul)), narrow(result) ? kAtom : kAdd};
        if (op == "*") return {wrap(result, l.at(kMul) + " * " + r.at(kUnary)), narrow(result) ? kAtom : kMul};
        if (op == "/") {
            if (float_type(result)) return {l.at(kMul) + " / " + r.at(kUnary), kMul};
            return {l.at(kMul) + " div " + r.at(kUnary), kMul};
        }
        if (op == "%") {
            if (float_type(result)) decline("the remainder of floating-point numbers (" + r_.where + ")");
            return {l.at(kMul) + " mod " + r.at(kUnary), kMul};
        }
        if (op == "<<") return {wrap(result, l.at(kMul) + " shl " + r.at(kUnary)), narrow(result) ? kAtom : kMul};
        if (op == ">>" || op == ">>>") {
            if (!unsigned_type(lt)) decline("a signed shift to the right (" + r_.where + "): Pascal compilers differ on the sign bit");
            return {l.at(kMul) + " shr " + r.at(kUnary), kMul};
        }
        decline("the operator " + op + " has no Pascal form (" + r_.where + ")");
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }

    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no Pascal form yet (" + r_.where + ")"); }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (std::holds_alternative<std::monostate>(l.value)) return {"nil", kAtom};
        if (const auto* b = std::get_if<bool>(&l.value)) return {*b ? "True" : "False", kAtom};
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            if (*i == std::numeric_limits<std::int64_t>::min()) return {"Low(Int64)", kAtom};
            return {std::to_string(*i), kAtom};
        }
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return {std::to_string(*u), kAtom};
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (std::isnan(*d) || std::isinf(*d)) decline("a floating-point NaN or infinity (" + r_.where + ")");
            std::string s = std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            return {s, kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) {
            if (is_char(n->type)) {
                if (s->empty() || static_cast<unsigned char>((*s)[0]) >= 0x80) decline("a character literal that is not ASCII (" + r_.where + ")");
                const unsigned char c = static_cast<unsigned char>((*s)[0]);
                if (c >= 0x20 && c < 0x7f) return {std::string("Ord('") + (c == '\'' ? "''" : std::string(1, static_cast<char>(c))) + "')", kAtom};
                return {std::to_string(c), kAtom};
            }
            return {string_literal(*s), kAtom};
        }
        decline("a literal of a kind with no Pascal form");
    }

    Ex expr_of(ir::Node*, const ir::Paren& p) { return {"(" + expr(p.x).code + ")", kAtom}; }

    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Field) return {pfield_name(n.sym->name), kAtom};
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) return {lv(n.sym), kAtom};
        decline("the name " + n.sym->name + " (" + std::string(ir::to_text(n.sym->kind)) + ") has no Pascal form (" + r_.where + ")");
    }

    Ex expr_of(ir::Node*, const ir::This&) { return {"Self", kAtom}; }

    std::string member_name(const ir::SymP& sym) {
        if (sym->kind == ir::SymKind::Field) return pfield_name(sym->name);
        if (sym->kind == ir::SymKind::Property) return sym->name;
        if (sym->kind == ir::SymKind::EnumConst) return sym->name;
        return pmethod_name(sym->name);
    }

    Ex expr_of(ir::Node* n, const ir::Select& s) {
        const std::string owner = s.sym->owner.value_or("");
        if (owner == "System.String" && s.sym->name == "Length") return {"Length(" + expr(s.obj).code + ")", kAtom};
        if ((owner == "System.Exception" || owner == "java.lang.Throwable") && s.sym->name == "Message") return {expr(s.obj).at(kAtom) + ".Message", kAtom};
        if (s.sym->kind == ir::SymKind::EnumConst) {
            const Cls* k = find_class(owner);
            if (k == nullptr) decline("the library constant " + owner + "." + s.sym->name);
            return {k->pname + "." + s.sym->name, kAtom};
        }
        if ((owner == "java.lang.Integer" && (s.sym->name == "MAX_VALUE" || s.sym->name == "MIN_VALUE")) || (owner == "System.Int32" && (s.sym->name == "MaxValue" || s.sym->name == "MinValue")))
            return {std::string(s.sym->name.starts_with("MAX") || s.sym->name == "MaxValue" ? "High" : "Low") + "(Integer)", kAtom};
        if ((owner == "java.lang.Long" && (s.sym->name == "MAX_VALUE" || s.sym->name == "MIN_VALUE")) || (owner == "System.Int64" && (s.sym->name == "MaxValue" || s.sym->name == "MinValue")))
            return {std::string(s.sym->name.starts_with("MAX") || s.sym->name == "MaxValue" ? "High" : "Low") + "(Int64)", kAtom};
        if (const auto* tn = ir::get<ir::TypeName>(s.obj)) {
            (void)tn;
            const auto* c = class_type_of(s.obj->type);
            const Cls* k = c ? find_class(c->name) : nullptr;
            if (k == nullptr && !owner.empty()) k = find_class(owner);
            if (k == nullptr) decline("the library member " + owner + "." + s.sym->name + " (" + r_.where + ")");
            if (s.sym->kind == ir::SymKind::Field && !s.sym->is_static) decline("an instance field read through a type name");
            return {k->pname + "." + member_name(s.sym), kAtom};
        }
        if (s.sym->kind == ir::SymKind::Field && s.sym->is_static) {
            const Cls* k = find_class(owner);
            if (k == nullptr) decline("the library field " + owner + "." + s.sym->name);
            return {k->pname + "." + member_name(s.sym), kAtom};
        }
        (void)n;
        return {expr(s.obj).at(kAtom) + "." + member_name(s.sym), kAtom};
    }

    Ex expr_of(ir::Node*, const ir::Length& l) { return {"Length(" + expr(l.arr).code + ")", kAtom}; }

    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* idx = std::get_if<ir::Node*>(&i.index);
        if (idx == nullptr) decline("an index with several arguments (" + r_.where + ")");
        const Ex a = expr(i.arr), x = expr(*idx);
        if (is_string(i.arr->type)) return {"Ord(" + a.at(kAtom) + "[" + x.at(kAdd) + " + 1])", kAtom};
        return {a.at(kAtom) + "[" + x.code + "]", kAtom};
    }

    Ex expr_of(ir::Node* n, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") {
            if (!pure(u.x)) decline("an increment of something with effects (" + r_.where + ")");
            const Ex x = expr(u.x);
            if (u.postfix) {
                const std::string t = temp(n->type);
                r_.pre.push_back(t + " := " + x.code + ";");
                r_.pre.push_back(std::string(u.op == "++" ? "Inc(" : "Dec(") + x.code + ");");
                return {t, kAtom};
            }
            r_.pre.push_back(std::string(u.op == "++" ? "Inc(" : "Dec(") + x.code + ");");
            return x;
        }
        const Ex x = expr(u.x);
        if (u.op == "!") return {"not " + x.at(kUnary), kUnary};
        if (u.op == "~") return {wrap(n->type, "not " + x.at(kUnary)), narrow(n->type) ? kAtom : kUnary};
        if (u.op == "-") return {wrap(n->type, "-" + x.at(kUnary)), narrow(n->type) ? kAtom : kUnary};
        if (u.op == "+") return x;
        decline("the unary operator " + u.op + " has no Pascal form (" + r_.where + ")");
    }

    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + r_.where + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + r_.where + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + r_.where + ")");
        if (b.op == "&&" || b.op == "||") {
            const std::size_t before = r_.pre.size();
            const Ex l = expr(b.left);
            const std::size_t mid = r_.pre.size();
            const Ex r = expr(b.right);
            if (r_.pre.size() != mid) decline("a temporary needed on the right of " + b.op + " (" + r_.where + ")");
            (void)before;
            return arith(b.op, l, r, n->type, b.left->type);
        }
        if (is_string(n->type) && b.op == "+") return {strof(b.left).at(kMul) + " + " + strof(b.right).at(kMul), kAdd};
        const Ex l = expr(b.left), r = expr(b.right);
        return arith(b.op, l, r, n->type, b.left->type);
    }

    Ex expr_of(ir::Node*, const ir::Concat& c) { return concat(c.parts); }

    Ex expr_of(ir::Node* n, const ir::Cond& c) {
        const Ex cond = expr(c.cond);
        const std::string t = temp(n->type);
        // each branch may need statements of its own: they run in that branch only
        const auto branch = [&](ir::Node* b) {
            std::vector<std::string> saved = std::move(r_.pre);
            r_.pre.clear();
            const Ex e = expr(b);
            std::string text;
            for (const std::string& p : r_.pre) text += p + " ";
            r_.pre = std::move(saved);
            return text + t + " := " + e.code + ";";
        };
        const std::string a = branch(c.then), b = branch(c.orelse);
        r_.pre.push_back("if " + cond.code + " then begin " + a + " end else begin " + b + " end;");
        return {t, kAtom};
    }

    Ex expr_of(ir::Node*, const ir::Assign& a) {
        if (!pure(a.target)) decline("an assignment of which the value is used, to something with effects (" + r_.where + ")");
        const std::string text = assign_text(a);
        r_.pre.push_back(text);
        return expr(a.target);
    }

    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        const ir::TypeP& to = n->type;
        const ir::TypeP& from = c.x->type;
        if (c.implicit || (to && from && *to == *from)) return expr(c.x);
        const Ex x = expr(c.x);
        if (const auto* tp = prim_of(to)) {
            if (is_float(tp->prim)) return {ty(to) + "(" + x.code + ")", kAtom};
            if (is_integral(tp->prim)) {
                if (float_type(from)) return {ty(to) + "(Trunc(" + x.code + "))", kAtom};
                return {ty(to) + "(" + x.code + ")", kAtom};
            }
        }
        if (const auto* tc = class_type_of(to)) {
            if (const Cls* k = find_class(tc->name); k != nullptr && k->kind == "class") return {"(" + x.code + " as " + k->pname + ")", kAtom};
        }
        decline("a conversion to " + (to ? ir::to_text(*to) : std::string("?")) + " (" + r_.where + ")");
    }

    Ex expr_of(ir::Node*, const ir::InstanceOf& i) {
        if (i.binding != nullptr) decline("an instanceof with a pattern variable (" + r_.where + ")");
        const auto* c = class_type_of(i.test);
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("a type test against a library type (" + r_.where + ")");
        return {expr(i.x).at(kAtom) + " is " + k->pname, kRel};
    }

    Ex expr_of(ir::Node* n, const ir::Default&) {
        const auto* p = prim_of(n->type);
        if (p != nullptr && p->prim == ir::Prim::Bool) return {"False", kAtom};
        if (p != nullptr) return {"0", kAtom};
        const auto* c = class_type_of(n->type);
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k != nullptr && k->kind == "record") return {"Default(" + k->pname + ")", kAtom};
        return {"nil", kAtom};
    }

    Ex expr_of(ir::Node* n, const ir::NewArray& a) {
        if (a.dims.size() > 1) decline("an array of several dimensions made at once (" + r_.where + ")");
        const std::string t = temp(n->type);
        if (!a.init.empty()) {
            r_.pre.push_back("SetLength(" + t + ", " + std::to_string(a.init.size()) + ");");
            for (std::size_t i = 0; i < a.init.size(); ++i) r_.pre.push_back(t + "[" + std::to_string(i) + "] := " + expr(a.init[i]).code + ";");
        } else if (a.dims.size() == 1) {
            r_.pre.push_back("SetLength(" + t + ", " + expr(a.dims[0]).code + ");");
        } else {
            decline("an array with neither a size nor elements (" + r_.where + ")");
        }
        return {t, kAtom};
    }

    std::string args_text(const std::vector<ir::Node*>& args) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + expr(args[i]).code;
        return out.empty() ? "" : "(" + out + ")";
    }

    Ex expr_of(ir::Node* n, const ir::New& nw) {
        if (nw.body != nullptr) decline("an anonymous class (" + r_.where + ")");
        const auto* c = class_type_of(n->type);
        if (c == nullptr) decline("a new object of no class");
        if (nw.outer != nullptr) decline("an inner class instance with an enclosing object (" + r_.where + ")");
        if (is_exception_name(c->name) || !lib_exception_class(c->name).empty())
            return {ty(n->type) + ".Create(" + (nw.args.empty() ? std::string("''") : strof(nw.args[0]).code) + ")", kAtom};
        const Cls* k = find_class(c->name);
        if (k == nullptr) decline("new of the library class " + c->name + " (" + r_.where + ")");
        if (k->kind == "record" && nw.args.empty() && !has_ctor(*k)) return {"Default(" + k->pname + ")", kAtom};
        return {k->pname + ".Create" + args_text(nw.args), kAtom};
    }

    static bool has_ctor(const Cls& k) {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind == "ctor" && !(md->params.empty() && k.kind == "record")) return true;
        }
        return false;
    }

    // The call of a library member the rule set maps, or nothing.
    std::optional<Ex> lib_call(ir::Node* n, const ir::Call& c) {
        if (!c.sym) return std::nullopt;
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        const auto arg = [&](std::size_t i) { return expr(c.args.at(i)); };
        const auto recv = [&]() { return expr(c.target).at(kAtom); };
        if ((owner == "java.io.PrintStream" && (name == "println" || name == "print")) || (owner == "System.Console" && (name == "WriteLine" || name == "Write"))) {
            const bool line_end = name == "println" || name == "WriteLine";
            if (c.args.size() > 1) decline("a formatted write with several arguments (" + r_.where + ")");
            const std::string call = line_end ? "WriteLn" : "Write";
            if (c.args.empty()) return Ex{line_end ? "WriteLn" : "", kAtom};
            return Ex{call + "(" + strof(c.args[0]).code + ")", kAtom};
        }
        if (owner == "java.lang.String" || owner == "System.String") {
            if (name == "length") return Ex{"Length(" + recv() + ")", kAtom};
            if (name == "isEmpty") return Ex{"(Length(" + recv() + ") = 0)", kAtom};
            if (name == "equals") return Ex{"(" + recv() + " = " + arg(0).at(kAdd) + ")", kAtom};
            if (name == "charAt") return Ex{"Ord(" + recv() + "[" + arg(0).at(kAdd) + " + 1])", kAtom};
            if (name == "substring" && c.args.size() == 2) return Ex{"Copy(" + recv() + ", " + arg(0).at(kAdd) + " + 1, " + arg(1).at(kAdd) + " - " + arg(0).at(kMul) + ")", kAtom};
            if (name == "substring" && c.args.size() == 1) return Ex{"Copy(" + recv() + ", " + arg(0).at(kAdd) + " + 1, MaxInt)", kAtom};
            if (lower(name) == "indexof" && c.args.size() == 1) return Ex{"(Pos(" + strof(c.args[0]).code + ", " + recv() + ") - 1)", kAtom};
            if (lower(name) == "trim" && c.args.empty()) return Ex{"Trim(" + recv() + ")", kAtom};
            if (name == "toUpperCase" || name == "ToUpper") return Ex{"UpperCase(" + recv() + ")", kAtom};
            if (name == "toLowerCase" || name == "ToLower") return Ex{"LowerCase(" + recv() + ")", kAtom};
        }
        if (owner == "java.lang.Math" && name == "abs" && integral_type(n->type)) return Ex{"Abs(" + arg(0).code + ")", kAtom};
        if ((owner == "java.lang.Throwable" && name == "getMessage") || (owner == "System.Exception" && name == "get_Message")) return Ex{recv() + ".Message", kAtom};
        if (owner == "java.lang.Enum" && name == "ordinal") return Ex{"Ord(" + recv() + ")", kAtom};
        if (owner == "java.lang.Enum" && name == "name") {
            uses_typinfo_ = true;
            const auto* t = class_type_of(c.target->type);
            const Cls* k = t ? find_class(t->name) : nullptr;
            if (k == nullptr) decline("the name of an enumeration constant of a library type");
            return Ex{"GetEnumName(TypeInfo(" + k->pname + "), Ord(" + recv() + "))", kAtom};
        }
        if (owner.starts_with("java.") || owner.starts_with("System.") || owner.empty() ? !classes_.contains(owner) : false)
            decline("the library member " + owner + "." + name + " has no Pascal form yet (" + r_.where + ")");
        return std::nullopt;
    }

    Ex expr_of(ir::Node* n, const ir::Call& c) {
        if (c.form == ir::CallForm::Indirect) decline("a call through a function pointer or delegate (" + r_.where + ")");
        if (!c.typeargs.empty()) decline("a call with type arguments (" + r_.where + ")");
        if (const auto lib = lib_call(n, c)) return *lib;
        if (!c.sym) decline("a call with no symbol");
        if (c.sym->varargs) decline("a method with a variable number of arguments (" + r_.where + ")");
        const std::string name = pmethod_name(c.sym->name);
        const std::string args = args_text(c.args);
        const std::string owner = c.sym->owner.value_or("");
        const Cls* ok = find_class(owner);
        if (ir::is<ir::Super>(c.target)) return {"inherited " + name + args, kAtom};
        if (c.target == nullptr || ir::is<ir::TypeName>(c.target)) {
            if (c.sym->is_static || ir::is<ir::TypeName>(c.target)) {
                if (ok == nullptr) decline("a call of " + owner + "." + c.sym->name + ", which is not in the program (" + r_.where + ")");
                if (ok == r_.owner && c.target == nullptr) return {name + args, kAtom};
                return {ok->pname + "." + name + args, kAtom};
            }
            return {name + args, kAtom};
        }
        return {expr(c.target).at(kAtom) + "." + name + args, kAtom};
    }

    // ---- statements
    static bool terminates(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s) || ir::is<ir::Throw>(s) || ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return !b->stmts.empty() && terminates(b->stmts.back());
        return false;
    }

    // Whether a `break` that leaves the construct this statement is in (not one of an inner loop or switch) is among the statements.
    static bool has_break(const ir::Node* s, bool inner = false) {
        if (s == nullptr) return false;
        if (const auto* b = ir::get<ir::Break>(s)) return !inner || b->label.has_value();
        if (const auto* b = ir::get<ir::Block>(s)) {
            for (const ir::Node* x : b->stmts)
                if (has_break(x, inner)) return true;
            return false;
        }
        const auto suite = [&](const ir::Suite& su) {
            if (const auto* one = std::get_if<ir::Node*>(&su)) return has_break(*one, inner);
            for (const ir::Node* x : std::get<std::vector<ir::Node*>>(su))
                if (has_break(x, inner)) return true;
            return false;
        };
        if (const auto* i = ir::get<ir::If>(s)) return suite(i->then) || suite(i->orelse);
        if (const auto* t = ir::get<ir::Try>(s)) {
            if (has_break(t->body, inner) || has_break(t->finally_body, inner)) return true;
            for (const ir::Node* c : t->catches)
                if (has_break(ir::get<ir::Catch>(c)->body, inner)) return true;
            return false;
        }
        return false;
    }
    static bool has_continue(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) {
            for (const ir::Node* x : b->stmts)
                if (has_continue(x)) return true;
            return false;
        }
        const auto suite = [&](const ir::Suite& su) {
            if (const auto* one = std::get_if<ir::Node*>(&su)) return has_continue(*one);
            for (const ir::Node* x : std::get<std::vector<ir::Node*>>(su))
                if (has_continue(x)) return true;
            return false;
        };
        if (const auto* i = ir::get<ir::If>(s)) return suite(i->then) || suite(i->orelse);
        if (const auto* sw = ir::get<ir::Switch>(s)) {
            for (const ir::Node* c : sw->cases)
                for (const ir::Node* x : ir::get<ir::Case>(c)->body)
                    if (has_continue(x)) return true;
            return false;
        }
        if (const auto* t = ir::get<ir::Try>(s)) {
            if (has_continue(t->body) || has_continue(t->finally_body)) return true;
            for (const ir::Node* c : t->catches)
                if (has_continue(ir::get<ir::Catch>(c)->body)) return true;
        }
        return false;
    }

    void suite(const ir::Suite& su) {
        if (const auto* one = std::get_if<ir::Node*>(&su)) {
            if (*one != nullptr) stmt(*one);
        } else {
            for (ir::Node* x : std::get<std::vector<ir::Node*>>(su)) stmt(x);
        }
    }
    void block_of(const ir::Suite& su) {
        line("begin");
        ++r_.depth;
        suite(su);
        --r_.depth;
    }

    std::string cond_text(ir::Node* c) {
        const std::size_t before = r_.pre.size();
        const Ex e = expr(c);
        if (r_.pre.size() != before && r_.in_loop_cond) decline("a loop condition that needs a temporary (" + r_.where + ")");
        return e.code;
    }

    // The statement of an assignment (the statements its value needs are left in `pre`).
    std::string assign_text(const ir::Assign& a) {
        if (a.via && *a.via != ir::Via::Address && *a.via != ir::Via::Accessor) decline("an assignment to a dynamic member");
        if (a.sym) decline("an operator the program defines (" + r_.where + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + r_.where + ")");
        const Ex target = expr(a.target);
        if (!a.op) return target.code + " := " + expr(a.value).code + ";";
        const std::string op = *a.op;
        const bool strings = is_string(a.target->type);
        const Ex v = strings && op == "+" ? strof(a.value) : expr(a.value);
        const Ex result = arith(op, target, v, a.target->type, a.target->type);
        return target.code + " := " + result.code + ";";
    }
    void assignment(const ir::Assign& a) {
        const std::string text = assign_text(a);
        flush_pre();
        line(text);
    }

    void expr_stmt(ir::Node* e) {
        if (const auto* a = ir::get<ir::Assign>(e)) {
            assignment(*a);
            return;
        }
        if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) {
            const Ex x = expr(u->x);
            flush_pre();
            line(std::string(u->op == "++" ? "Inc(" : "Dec(") + x.code + ");");
            return;
        }
        if (ir::is<ir::Call>(e) || ir::is<ir::New>(e)) {
            const Ex x = expr(e);
            flush_pre();
            if (!x.code.empty()) line(x.code + ";");
            return;
        }
        decline(std::string(ir::kind_name(*e)) + " as a statement has no Pascal form (" + r_.where + ")");
    }

    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }

    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no Pascal form yet (" + r_.where + ")"); }

    void stmt_of(ir::Node*, const ir::Block& b) {
        line("begin");
        ++r_.depth;
        for (ir::Node* x : b.stmts) stmt(x);
        --r_.depth;
        line("end;");
    }
    void stmt_of(ir::Node*, const ir::Empty&) {}
    void stmt_of(ir::Node*, const ir::Comment& c) {
        if (c.text && c.text->find('}') == std::string::npos) line("{ " + *c.text + " }");
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) { expr_stmt(e.expr); }
    void stmt_of(ir::Node*, const ir::Local& l) {
        const std::string n = declare_local(l.sym, l.type);
        if (l.init != nullptr) {
            Ex v = expr(l.init);
            flush_pre();
            line(n + " := " + v.code + ";");
        }
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        const std::string c = cond_text(i.cond);
        flush_pre();
        line("if " + c + " then");
        block_of(i.then);
        if (std::holds_alternative<ir::Node*>(i.orelse) ? std::get<ir::Node*>(i.orelse) != nullptr : !std::get<std::vector<ir::Node*>>(i.orelse).empty()) {
            line("end");
            line("else");
            block_of(i.orelse);
        }
        line("end;");
    }
    void stmt_of(ir::Node*, const ir::While& w) {
        r_.in_loop_cond = true;
        const std::string c = cond_text(w.cond);
        r_.in_loop_cond = false;
        line("while " + c + " do");
        block_of(w.body);
        line("end;");
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line("repeat");
        ++r_.depth;
        suite(w.body);
        --r_.depth;
        r_.in_loop_cond = true;
        const std::string c = cond_text(w.cond);
        r_.in_loop_cond = false;
        line("until not (" + c + ");");
    }
    void stmt_of(ir::Node*, const ir::For& f) {
        const auto body_has_continue = [&] {
            if (const auto* one = std::get_if<ir::Node*>(&f.body)) return has_continue(*one);
            for (const ir::Node* x : std::get<std::vector<ir::Node*>>(f.body))
                if (has_continue(x)) return true;
            return false;
        }();
        if (body_has_continue) decline("a for loop whose body continues (" + r_.where + "): its update would be skipped in the while loop Pascal needs");
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) stmt(i);
            else expr_stmt(i);
        }
        r_.in_loop_cond = true;
        const std::string c = f.cond != nullptr ? cond_text(f.cond) : "True";
        r_.in_loop_cond = false;
        line("while " + c + " do");
        block_of(f.body);
        ++r_.depth;
        for (ir::Node* u : f.update) expr_stmt(u);
        --r_.depth;
        line("end;");
    }
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* local = ir::get<ir::Local>(f.var);
        if (local == nullptr) decline("a for-each variable of an unknown form");
        const bool array = f.iterable->type && std::holds_alternative<ir::ArrayType>(f.iterable->type->body);
        if (!array && !is_string(f.iterable->type)) decline("a for-each over a library collection (" + r_.where + ")");
        const std::string v = declare_local(local->sym, local->type);
        const Ex it = expr(f.iterable);
        flush_pre();
        line("for " + v + " in " + it.code + " do");
        line("begin");
        ++r_.depth;
        stmt(f.body);
        --r_.depth;
        line("end;");
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || b.value != nullptr) decline("a labelled break (" + r_.where + ")");
        line("Break;");
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        if (c.label) decline("a labelled continue (" + r_.where + ")");
        line("Continue;");
    }
    void stmt_of(ir::Node*, const ir::Return& r) {
        if (r.expr != nullptr) {
            const Ex v = expr(r.expr);
            flush_pre();
            line("Result := " + v.code + ";");
        }
        line("Exit;");
    }
    void stmt_of(ir::Node*, const ir::Throw& t) {
        if (t.expr == nullptr) {
            line("raise;");
            return;
        }
        const Ex v = expr(t.expr);
        flush_pre();
        line("raise " + v.code + ";");
    }
    void stmt_of(ir::Node*, const ir::Try& t) {
        if (!t.resources.empty() || t.fault_body != nullptr) decline("a try with resources or a fault block (" + r_.where + ")");
        const bool fin = t.finally_body != nullptr, cat = !t.catches.empty();
        if (fin) {
            line("try");
            ++r_.depth;
        }
        if (cat) {
            line("try");
            ++r_.depth;
            stmt(t.body);
            --r_.depth;
            line("except");
            ++r_.depth;
            for (const ir::Node* c : t.catches) {
                const auto* ca = ir::get<ir::Catch>(c);
                if (ca->filter != nullptr) decline("a catch with a filter (" + r_.where + ")");
                for (const ir::TypeP& type : ca->types) {
                    const std::string v = ca->sym ? declare_local(ca->sym, type) : "E_" + std::to_string(++r_.temps);
                    if (!ca->sym) r_.vars.emplace_back(v, ty(type));
                    line("on " + v + ": " + ty(type) + " do");
                    line("begin");
                    ++r_.depth;
                    stmt(ca->body);
                    --r_.depth;
                    line("end;");
                }
            }
            --r_.depth;
            line("end;");
        } else {
            stmt(t.body);
        }
        if (fin) {
            --r_.depth;
            line("finally");
            ++r_.depth;
            stmt(t.finally_body);
            --r_.depth;
            line("end;");
        }
    }

    void stmt_of(ir::Node*, const ir::Switch& sw) {
        if (sw.lifted) decline("a switch over a nullable (" + r_.where + ")");
        if (is_string(sw.expr->type)) decline("a switch on strings (" + r_.where + "): Pascal's case takes ordinals");
        const std::string sel = expr(sw.expr).code;
        flush_pre();
        line("case " + sel + " of");
        ++r_.depth;
        std::vector<std::string> labels;
        bool pending_default = false;
        const ir::Case* default_case = nullptr;
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            if (c->null_label) decline("a case null label");
            for (const ir::Node* l : c->labels) labels.push_back(expr(const_cast<ir::Node*>(l)).code);
            for (const auto& [lo, hi] : c->ranges) labels.push_back(std::to_string(lo) + ".." + std::to_string(hi));
            if (c->is_default) pending_default = true;
            std::vector<ir::Node*> body = c->body;
            if (body.empty()) {
                if (ci + 1 == sw.cases.size() && !pending_default) decline("a case with nothing to do and nothing after it");
                continue;   // grouped with the next case
            }
            // a trailing break ends the case; anything else must end it too, or the case falls through
            ir::Node* last = body.back();
            bool dropped = false;
            if (const auto* b = ir::get<ir::Break>(last); b != nullptr && !b->label) {
                body.pop_back();
                dropped = true;
            }
            const bool last_case = ci + 1 == sw.cases.size();
            if (!dropped && !terminates(last) && !last_case) decline("a switch whose case falls through (" + r_.where + ")");
            for (const ir::Node* x : body)
                if (has_break(x)) decline("a break inside a case other than its last statement (" + r_.where + ")");
            if (pending_default) {
                if (!labels.empty()) decline("a default shared with other cases (" + r_.where + ")");
                default_case = c;
                line("else");
            } else {
                line(text::join(labels, ", ") + ":");
            }
            line("begin");
            ++r_.depth;
            for (ir::Node* x : body) stmt(x);
            --r_.depth;
            line("end;");
            labels.clear();
            pending_default = false;
        }
        (void)default_case;
        --r_.depth;
        line("end;");
    }

    // ---- routines
    std::string params_text(const ir::MethodDecl& m) {
        std::string out;
        for (std::size_t i = 0; i < m.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(m.params[i]);
            const std::string n = lv(p->sym);
            std::string mode;
            if (m.sym && i < m.sym->refs.size()) mode = m.sym->refs[i] == ir::PassMode::Ref ? "var " : m.sym->refs[i] == ir::PassMode::Out ? "out " : "";
            out += (i ? "; " : "") + mode + n + ": " + ty(p->type ? p->type : p->sym->type);
        }
        return out.empty() ? "" : "(" + out + ")";
    }

    bool overrides(const Cls& k, const std::string& name, std::size_t arity) const {
        for (std::string b = k.base_q; !b.empty();) {
            const Cls& base = classes_.at(b);
            for (const ir::Node* m : base.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md != nullptr && md->kind != "ctor" && md->name.value_or("") == name && md->params.size() == arity) return true;
            }
            b = base.base_q;
        }
        return false;
    }

    static bool has_mod(const std::vector<std::string>& mods, const char* m) { return std::find(mods.begin(), mods.end(), m) != mods.end(); }

    void begin_routine(const Cls& k, const std::string& where, bool function) {
        r_ = Routine{};
        r_.owner = &k;
        r_.where = where;
        r_.function = function;
        lang_ = k.lang;
    }

    std::string routine_text(const std::string& header) {
        std::string out = header + "\n";
        if (!r_.vars.empty()) {
            out += "var\n";
            for (const auto& [n, t] : r_.vars) out += "  " + n + ": " + t + ";\n";
        }
        out += "begin\n" + r_.body + "end;\n\n";
        return out;
    }

    // A method's signature as the class declaration and the implementation write it: {declaration text, implementation header}.
    struct Signature {
        std::string decl, impl;
        bool abstract_ = false;
    };

    std::string ret_text(const ir::MethodDecl& m, bool& function) {
        function = m.ret && !std::holds_alternative<ir::VoidType>(m.ret->body);
        return function ? ": " + ty(m.ret) : "";
    }

    void ctor_body(const Cls& k, const ir::MethodDecl& m) {
        const auto* body = ir::get<ir::Block>(std::holds_alternative<ir::Node*>(m.body) ? std::get<ir::Node*>(m.body) : nullptr);
        std::vector<ir::Node*> stmts;
        if (body != nullptr) stmts = body->stmts;
        else if (std::holds_alternative<std::vector<ir::Node*>>(m.body)) stmts = std::get<std::vector<ir::Node*>>(m.body);
        bool chained_this = false;
        std::size_t first = 0;
        if (!stmts.empty()) {
            if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                const std::string kind = cc->kind.value_or("");
                first = 1;
                std::string args = args_text(cc->args);
                if (kind.starts_with("this")) {
                    chained_this = true;
                    flush_pre();
                    line("Create" + args + ";");
                } else if (k.kind != "record") {
                    if (k.exception && args.empty()) args = "('')";
                    flush_pre();
                    line("inherited Create" + args + ";");
                }
            } else if (k.kind != "record") {
                line(k.exception ? "inherited Create('');" : "inherited Create;");
            }
        } else if (k.kind != "record") {
            line(k.exception ? "inherited Create('');" : "inherited Create;");
        }
        if (!chained_this) field_inits(k);
        for (std::size_t i = first; i < stmts.size(); ++i) stmt(stmts[i]);
    }

    void field_inits(const Cls& k) {
        for (const ir::Node* m : k.decl->members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr || f->init == nullptr || f->sym->is_static) continue;
            const Ex v = expr(f->init);
            flush_pre();
            line(pfield_name(f->sym->name) + " := " + v.code + ";");
        }
    }

    std::vector<ir::Node*> body_stmts(const ir::MethodDecl& m) {
        if (const auto* one = std::get_if<ir::Node*>(&m.body)) {
            if (*one == nullptr) return {};
            if (const auto* b = ir::get<ir::Block>(*one)) return b->stmts;
            return {*one};
        }
        return std::get<std::vector<ir::Node*>>(m.body);
    }

    bool has_body(const ir::MethodDecl& m) const {
        if (const auto* one = std::get_if<ir::Node*>(&m.body)) return *one != nullptr;
        return !std::get<std::vector<ir::Node*>>(m.body).empty();
    }

    // ---- the interface section
    std::string interface_section() {
        // the declarations first (they find the array types), then the aliases ahead of them
        std::string enums, records, ifaces, classes, forward;
        std::set<std::string> done;
        std::vector<std::string> order;
        const std::function<void(const std::string&)> visit = [&](const std::string& q) {
            if (done.contains(q)) return;
            done.insert(q);
            const Cls& k = classes_.at(q);
            if (!k.base_q.empty()) visit(k.base_q);
            for (const std::string& i : k.ifaces) visit(i);
            order.push_back(q);
        };
        for (const std::string& q : class_order_) visit(q);
        for (const std::string& q : order) {
            const Cls& k = classes_.at(q);
            if (k.kind == "class") forward += "  " + k.pname + " = class;\n";
            if (k.kind == "interface") forward += "  " + k.pname + " = interface;\n";
        }
        for (const std::string& q : order) {
            const Cls& k = classes_.at(q);
            begin_routine(k, k.qname, false);
            const std::string text = declaration(k);
            (k.kind == "enum" ? enums : k.kind == "record" ? records : k.kind == "interface" ? ifaces : classes) += text;
        }
        std::string plain_aliases, record_aliases;
        for (const Alias& a : aliases_) (a.record_elem ? record_aliases : plain_aliases) += "  " + a.decl + "\n";
        std::string main_array = "";
        std::string lib_exceptions;
        for (const std::string& e : used_lib_exceptions_) lib_exceptions += "  " + e + " = class(Exception);\n";
        return "type\n" + forward + lib_exceptions + (forward.empty() ? "" : "\n") + enums + plain_aliases + records + record_aliases + ifaces + classes + "\n";
    }

    std::string declaration(const Cls& k) {
        if (k.kind == "enum") return enum_decl(k);
        const ir::ClassDecl& c = *k.decl;
        if (!c.tparams.empty() || !c.typeparams.empty()) decline("the generic class " + k.qname + " has no Pascal form yet");
        if (c.kind == "record" || c.kind == "record struct" || c.kind == "delegate" || c.kind == "annotation")
            decline(std::format("a {} ({}) has no Pascal form: {}", c.kind.value_or("?"), k.qname,
                                c.kind == "record" ? "its equals, hashCode and toString are implicit" : "not written yet"));
        std::string out;
        if (k.kind == "interface") {
            std::string parents;
            for (const std::string& i : k.ifaces) parents += (parents.empty() ? "" : ", ") + classes_.at(i).pname;
            out += "  " + k.pname + " = interface" + (parents.empty() ? "" : "(" + parents + ")") + "\n    ['" + guid_of(k.qname) + "']\n";
        } else if (k.kind == "record") {
            out += "  " + k.pname + " = record\n";
        } else {
            std::string base = k.base_q.empty() ? (k.exception ? (k.lib_base.empty() ? "Exception" : k.lib_base) : "TObject") : classes_.at(k.base_q).pname;
            for (const std::string& i : k.ifaces) base += ", " + classes_.at(i).pname;
            out += "  " + k.pname + " = class" + (has_mod(c.mods, "abstract") ? " abstract" : "") + "(" + base + ")\n";
        }
        std::string members;
        std::set<std::string> overloaded = overloaded_names(k);
        for (const ir::Node* m : c.members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                const std::string n = pfield_name(f->sym->name);
                members += f->sym->is_static ? "    class var " + n + ": " + ty(f->type ? f->type : f->sym->type) + ";\n" : "    " + n + ": " + ty(f->type ? f->type : f->sym->type) + ";\n";
            }
        }
        for (const ir::Node* m : c.members) {
            if (const auto* md = ir::get<ir::MethodDecl>(m)) members += method_decl(k, *md, overloaded);
            else if (const auto* p = ir::get<ir::Property>(m)) members += property_decl(k, *p);
            else if (!ir::is<ir::FieldDecl>(m) && !ir::is<ir::ClassDecl>(m)) decline(std::string(ir::kind_name(*m)) + " as a member has no Pascal form yet (" + k.qname + ")");
        }
        if (k.kind == "class" && !has_ctor(k) && !has_mod(c.mods, "abstract")) {
            // the default constructor the source left to the compiler
        }
        out += members + "  end;\n\n";
        return out;
    }

    std::set<std::string> overloaded_names(const Cls& k) {
        std::map<std::string, int> count;
        for (const ir::Node* m : k.decl->members)
            if (const auto* md = ir::get<ir::MethodDecl>(m)) ++count[lower(pmethod_name(md->name.value_or(md->sym ? md->sym->name : "")))];
        std::set<std::string> out;
        for (const auto& [n, c] : count)
            if (c > 1) out.insert(n);
        return out;
    }

    std::string enum_decl(const Cls& k) {
        std::string out = "  " + k.pname + " = (";
        bool first = true;
        for (const ir::Node* m : k.decl->members) {
            if (const auto* e = ir::get<ir::EnumConst>(m)) {
                if (!e->args.empty() || e->body != nullptr) decline("the enumeration " + k.qname + " has constants with data or bodies (" + e->sym->name + ")");
                out += (first ? "" : ", ") + e->sym->name;
                first = false;
            } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                const std::string n = md->name.value_or("");
                if (!(n.starts_with("<") || n == "values" || n == "valueOf")) decline("the enumeration " + k.qname + " has a method (" + n + ")");
            } else if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                if (!f->sym->name.starts_with("$")) decline("the enumeration " + k.qname + " has a field (" + f->sym->name + ")");
            }
        }
        return out + ");\n";
    }

    std::string method_decl(const Cls& k, const ir::MethodDecl& m, const std::set<std::string>& overloaded) {
        const std::string kind = m.kind.value_or("method");
        const std::string name = pmethod_name(m.name.value_or(m.sym ? m.sym->name : ""));
        if (kind == "static_init") return "    class procedure StaticInit_;\n";
        if (kind == "init" || kind == "get" || kind == "set") return {};
        if (!m.tparams.empty() || !m.typeparams.empty()) decline("the generic method " + name + " (" + k.qname + ")");
        if (m.sym && m.sym->varargs) decline("the method " + name + " takes a variable number of arguments");
        if (has_mod(m.mods, "iterator") || has_mod(m.mods, "async")) decline("the method " + name + " is an iterator or async");
        begin_routine(k, k.qname + "." + name, false);
        const std::string params = params_text(m);
        const bool over = overloaded.contains(lower(name)) || kind == "ctor";
        if (kind == "ctor") {
            if (k.kind == "interface") return {};
            if (k.kind == "record" && m.params.empty()) return {};
            return "    constructor Create" + params + "; overload;\n";
        }
        bool fn = false;
        const std::string ret = ret_text(m, fn);
        const bool is_static = m.sym && m.sym->is_static;
        std::string out = std::string("    ") + (is_static ? "class " : "") + (fn ? "function " : "procedure ") + name + params + ret + ";";
        if (k.kind == "interface") {
            if (has_body(m) || is_static) decline("the interface " + k.qname + " has " + (is_static ? "a static" : "a default") + " method " + name + " (Pascal's interfaces hold no code)");
            return out + "\n";
        }
        if (is_static) out += " static;";
        else if (k.kind == "class" && !has_mod(m.mods, "private")) {
            // Java's methods are virtual unless private; C# says so: virtual, abstract, override (a `new` hides, and is not a virtual method of its own)
            const bool cs = k.lang == "csharp";
            const bool ov = cs ? has_mod(m.mods, "override") : overrides(k, m.name.value_or(""), m.params.size()) || (name == "ToString" && m.params.empty());
            const bool virt = !cs || has_mod(m.mods, "virtual") || has_mod(m.mods, "abstract");
            if (ov) out += " override;";
            else if (virt) out += " virtual;";
            else if (cs && has_mod(m.mods, "new")) out += " reintroduce;";
            if (has_mod(m.mods, "abstract") && !ov) out += " abstract;";
        }
        if (over) out += " overload;";
        return out + "\n";
    }

    std::string property_decl(const Cls& k, const ir::Property& p) {
        if (!p.params.empty()) decline("an indexer (" + k.qname + "." + p.sym->name + ")");
        if (p.sym->is_static) decline("a static property (" + k.qname + "." + p.sym->name + ")");
        begin_routine(k, k.qname, false);
        const std::string type = ty(p.type ? p.type : p.sym->type);
        const ir::MethodDecl* get = nullptr;
        const ir::MethodDecl* set = nullptr;
        for (const ir::Node* a : p.accessors) {
            const auto* ad = ir::get<ir::MethodDecl>(a);
            if (ad == nullptr) continue;
            const std::string kind = ad->kind.value_or("");
            if (kind == "get") get = ad;
            if (kind == "set" || kind == "init") set = ad;
        }
        const bool auto_prop = (get == nullptr || !has_body(*get)) && (set == nullptr || !has_body(*set));
        const std::string n = p.sym->name;
        if (auto_prop) {
            std::string out = "    pf_" + n + ": " + type + ";\n";
            out += "    property " + n + ": " + type + (get ? " read pf_" + n : "") + (set ? " write pf_" + n : "") + ";\n";
            return out;
        }
        std::string out;
        if (get != nullptr) out += "    function get_" + n + ": " + type + ";\n";
        if (set != nullptr) out += "    procedure set_" + n + "(value: " + type + ");\n";
        out += "    property " + n + ": " + type + (get ? " read get_" + n : "") + (set ? " write set_" + n : "") + ";\n";
        return out;
    }

    // ---- the implementation section
    std::string implementation(const Cls& k) {
        if (k.kind == "enum" || k.kind == "interface") return {};
        std::string out;
        std::vector<std::string> statics;
        for (const ir::Node* m : k.decl->members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m); f != nullptr && f->sym->is_static && f->init != nullptr) {
                begin_routine(k, k.qname + "." + f->sym->name, false);
                const Ex v = expr(f->init);
                if (!r_.pre.empty() || !r_.vars.empty()) decline("a static initialiser that needs a temporary (" + k.qname + "." + f->sym->name + ")");
                init_.push_back(k.pname + "." + pfield_name(f->sym->name) + " := " + v.code + ";");
            }
        }
        bool wrote_ctor = false;
        const std::set<std::string> overloaded = overloaded_names(k);
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr) {
                if (const auto* p = ir::get<ir::Property>(m)) out += property_impl(k, *p);
                continue;
            }
            const std::string kind = md->kind.value_or("method");
            if (kind == "get" || kind == "set" || kind == "init") continue;
            const std::string name = pmethod_name(md->name.value_or(md->sym ? md->sym->name : ""));
            begin_routine(k, k.qname + "." + name, false);
            if (kind == "static_init") {
                // the source runs it at the first use of the class: here it would run at the start, which shows when it does more than assign
                for (ir::Node* st : body_stmts(*md))
                    for (ir::Node* x : ir::walk(st))
                        if (ir::is<ir::Call>(x)) decline("a static initialiser with effects (" + k.qname + "): the source runs it at the first use of the class, Pascal's unit at the start");
                for (ir::Node* s : body_stmts(*md)) stmt(s);
                out += routine_text("class procedure " + k.pname + ".StaticInit_;");
                init_.push_back(k.pname + ".StaticInit_;");
                continue;
            }
            if (kind == "ctor") {
                if (k.kind == "record" && md->params.empty()) continue;
                const std::string params = params_text(*md);
                ctor_body(k, *md);
                out += routine_text("constructor " + k.pname + ".Create" + params + ";");
                wrote_ctor = true;
                continue;
            }
            if (!has_body(*md)) {
                if (has_mod(md->mods, "abstract") || k.kind == "interface") continue;
                decline("the method " + k.qname + "." + name + " has no body");
            }
            const bool is_static = md->sym && md->sym->is_static;
            const std::string params = params_text(*md);
            bool fn = false;
            const std::string ret = ret_text(*md, fn);
            r_.function = fn;
            for (ir::Node* s : body_stmts(*md)) stmt(s);
            out += routine_text(std::string(is_static ? "class " : "") + (fn ? "function " : "procedure ") + k.pname + "." + name + params + ret + ";");
        }
        (void)overloaded;
        (void)wrote_ctor;
        return out;
    }

    std::string property_impl(const Cls& k, const ir::Property& p) {
        std::string out;
        const std::string type = ty(p.type ? p.type : p.sym->type);
        for (const ir::Node* a : p.accessors) {
            const auto* ad = ir::get<ir::MethodDecl>(a);
            if (ad == nullptr || !has_body(*ad)) continue;
            const std::string kind = ad->kind.value_or("");
            begin_routine(k, k.qname + "." + p.sym->name, kind == "get");
            if (kind == "get") {
                for (ir::Node* s : body_stmts(*ad)) stmt(s);
                out += routine_text("function " + k.pname + ".get_" + p.sym->name + ": " + type + ";");
            } else {
                std::string value = "value";
                if (!ad->params.empty()) {
                    const auto* prm = ir::get<ir::Param>(ad->params[0]);
                    r_.names[sym_key(prm->sym)] = "value";
                    r_.used.insert("value");
                } else {
                    r_.used.insert("value");
                }
                // the implicit `value` of a setter is a name the front end gave a symbol of its own: any Name called `value` reads it
                for (ir::Node* s : body_stmts(*ad)) stmt(s);
                out += routine_text("procedure " + k.pname + ".set_" + p.sym->name + "(value: " + type + ");");
            }
        }
        return out;
    }

    // ---- the program
    std::string entry_() {
        for (const std::string& q : class_order_) {
            const Cls& k = classes_.at(q);
            if (k.kind != "class") continue;
            for (const ir::Node* m : k.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md == nullptr || !md->sym || !md->sym->is_static) continue;
                const std::string n = md->name.value_or("");
                if (n != "main" && n != "Main") continue;
                std::string args;
                if (md->params.size() == 1) args = "(nil)";
                else if (!md->params.empty()) continue;
                const bool int_result = md->ret && prim_of(md->ret) != nullptr && prim_of(md->ret)->prim == ir::Prim::I32;
                const std::string call = k.pname + "." + pmethod_name(n) + args;
                return int_result ? "  Halt(" + call + ");\n" : "  " + call + ";\n";
            }
        }
        return {};
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Emitter emitter(units);
    return emitter.run();
}

std::optional<std::filesystem::path> find_fpc() {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto env = fs::get_env("CB_FPC"); env && is_file(fs::from_text(*env))) return fs::from_text(*env);
    if (const auto path = fs::get_env("PATH")) {
#ifdef _WIN32
        constexpr char kSeparator = ';';
        const char* name = "fpc.exe";
#else
        constexpr char kSeparator = ':';
        const char* name = "fpc";
#endif
        for (const std::string_view dir : text::split(*path, kSeparator))
            if (!dir.empty() && is_file(fs::from_text(dir) / name)) return fs::from_text(dir) / name;
    }
    // the project's own toolchains folder (toolchains/fpc/bin/<target>/fpc.exe), found from the working folder upwards
    {
        std::error_code ec;
        for (stdfs::path dir = stdfs::current_path(ec); !ec && !dir.empty(); dir = dir.parent_path()) {
            for (stdfs::directory_iterator target(dir / "toolchains" / "fpc" / "bin", ec), end; !ec && target != end; target.increment(ec))
                if (is_file(target->path() / "fpc.exe")) return target->path() / "fpc.exe";
            ec.clear();
            if (dir == dir.parent_path()) break;
        }
    }
    for (const char* root : {"C:/FPC", "C:/lazarus/fpc"}) {
        std::error_code ec;
        for (stdfs::directory_iterator version(root, ec), end; !ec && version != end; version.increment(ec)) {
            std::error_code ec2;
            for (stdfs::directory_iterator target(version->path() / "bin", ec2), end2; !ec2 && target != end2; target.increment(ec2))
                if (is_file(target->path() / "fpc.exe")) return target->path() / "fpc.exe";
        }
    }
    return std::nullopt;
}

std::vector<std::string> compile_arguments() { return {"-Mdelphi", "-O1", "-FUobj", "-FEout", "Main.lpr"}; }

}  // namespace cb::translate::backends::pascal_l2
