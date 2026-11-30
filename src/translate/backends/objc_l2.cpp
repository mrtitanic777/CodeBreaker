// cb-unity: alone
// translate/backends/objc_l2.cpp -- see objc_l2.hpp.
#include "translate/backends/objc_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "translate/backends/toolfind.hpp"

namespace cb::translate::backends::objc_l2 {

namespace {

// C operator precedence (higher binds tighter).
constexpr int kAssign = 1, kCond = 2, kOr = 3, kAnd = 4, kBitOr = 5, kXor = 6, kBitAnd = 7, kEq = 8, kRel = 9, kShift = 10, kAdd = 11, kMul = 12, kUnary = 13, kPost = 14, kAtom = 15;

struct Ex {
    std::string code;
    int prec = kAtom;
    std::string at(int min) const { return prec >= min ? code : "(" + code + ")"; }
};

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }
bool has_mod(const std::vector<std::string>& mods, const char* m) { return std::find(mods.begin(), mods.end(), m) != mods.end(); }
const ir::ClassType* class_type_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_type_of(t);
    return c != nullptr && (c->name == "System.String" || c->name == "java.lang.String");
}
bool is_void(const ir::TypeP& t) { return !t || std::holds_alternative<ir::VoidType>(t->body); }

std::string sanitized(const std::string& q) {
    std::string out;
    for (const char c : q) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return out;
}
std::string simple_of(const std::string& q) {
    const std::size_t d = q.rfind('.');
    return d == std::string::npos ? q : q.substr(d + 1);
}

// the library's exceptions, each with the one it extends: written as classes of their own so that a catch tells them apart
const std::vector<std::pair<std::string, std::string>>& library_exceptions() {
    static const std::vector<std::pair<std::string, std::string>> table = {
        {"java.lang.Throwable", ""},
        {"java.lang.Exception", "java.lang.Throwable"},
        {"java.lang.RuntimeException", "java.lang.Exception"},
        {"java.lang.IllegalArgumentException", "java.lang.RuntimeException"},
        {"java.lang.IllegalStateException", "java.lang.RuntimeException"},
        {"java.lang.ArithmeticException", "java.lang.RuntimeException"},
        {"java.lang.UnsupportedOperationException", "java.lang.RuntimeException"},
        {"System.Exception", ""},
        {"System.InvalidOperationException", "System.Exception"},
        {"System.ArgumentException", "System.Exception"}};
    return table;
}
bool is_exception_name(const std::string& n) {
    for (const auto& [name, parent] : library_exceptions())
        if (name == n) return true;
    return false;
}
std::string exception_class(const std::string& n) { return std::string(n.starts_with("System.") ? "Cb_S" : "Cb_") + n.substr(n.rfind('.') + 1); }

struct Cls {
    const ir::ClassDecl* decl = nullptr;
    std::string qname, cname, lang, kind, base_q;
    std::string exc_base;              // the library exception it extends
    std::vector<std::string> ifaces;   // the interfaces (protocols) of the program it implements (an interface: those it extends)
};

class Emitter {
public:
    explicit Emitter(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> run() {
        collect();
        std::string out = "// written by CodeBreaker's Objective-C back end; build with -fwrapv\n#import <Foundation/Foundation.h>\n#include <stdbool.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <math.h>\n\n";
        std::string forward, structs, statics, interfaces, impls, entry;
        std::vector<std::string> order;
        std::set<std::string> done;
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
            lang_ = k.lang;
            owner_ = &k;
            if (k.kind == "struct") {
                structs += struct_decl(k);
                continue;
            }
            forward += (k.kind == "interface" ? "@protocol " + k.cname + ";\n" : std::string()) + "@class " + k.cname + ";\n";
            interfaces += interface_decl(k);
            statics += static_fields(k);
            impls += implementation(k);
        }
        for (const std::string& q : order) {
            const Cls& k = classes_.at(q);
            if (k.kind != "class") continue;
            for (const ir::Node* m : k.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md == nullptr || !md->sym || !md->sym->is_static) continue;
                const std::string n = md->name.value_or("");
                if ((n != "main" && n != "Main") || md->params.size() > 1) continue;
                const bool code = md->ret && prim_of(md->ret) != nullptr && prim_of(md->ret)->prim == ir::Prim::I32;
                const std::string call = "[" + k.cname + " " + n + (md->params.empty() ? "" : ":NULL") + "]";
                entry = code ? "int main(int argc, const char *argv[]) {\n    return " + call + ";\n}\n" : "int main(int argc, const char *argv[]) {\n    " + call + ";\n    return 0;\n}\n";
                break;
            }
            if (!entry.empty()) break;
        }
        const std::string helpers = (sprintf_ ? sprintf_text() : std::string()) + (exceptions_ ? exception_text() : std::string()) + (jfloat_ ? jfloat_text() : std::string()) + (d2_ ? d2_text() : std::string()) + (divide_ ? std::string("#define cb_div(a, b) ({ __typeof__(a) cb_a = (a); __typeof__(b) cb_b = (b); cb_b == -1 ? (__typeof__(a))(0 - (unsigned long long)cb_a) : cb_a / cb_b; })\n#define cb_rem(a, b) ({ __typeof__(a) cb_a = (a); __typeof__(b) cb_b = (b); cb_b == -1 ? (__typeof__(a))0 : cb_a % cb_b; })\n\n") : std::string()) + (strhash_ ? std::string("static int cb_strhash(const char *s) {\n    int h = 0;\n    for (; *s; s++) h = (int)(31u * (unsigned)h + (unsigned char)*s);\n    return h;\n}\n\n") : std::string()) + array_helpers();
        out += forward + "\n" + helpers + structs + (structs.empty() ? "" : "\n") + statics + (statics.empty() ? "" : "\n") + array_inits_ + (array_inits_.empty() ? "" : "\n") + interfaces + impls + enum_inits_ + entry;
        return {{"Program.m", out}};
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, Cls> classes_;
    std::vector<std::string> class_order_;
    std::string lang_ = "java";
    const Cls* owner_ = nullptr;
    std::string where_;
    std::string out_;
    int depth_ = 0;

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }

    void gather(const ir::ClassDecl& c, const std::string& lang) {
        Cls k;
        k.decl = &c;
        k.qname = c.qname.value_or(c.name.value_or("X"));
        k.cname = sanitized(k.qname);
        k.lang = lang;
        k.kind = c.kind.value_or("class");
        if (k.kind == "record" && lang == "java") k.kind = "class";   // (a Java record's own members are all in the L2: components, accessors, toString, hashCode, equals)
        if (k.kind != "class" && k.kind != "struct" && k.kind != "interface" && !(k.kind == "enum" && (lang == "java" || lang == "csharp"))) decline("the " + k.kind + " " + k.qname + " has no Objective-C form here (" + (k.kind == "interface" ? "protocols are not written yet" : "not written yet") + ")");
        if (!c.typeparams.empty() || !c.tparams.empty()) decline("the generic class " + k.qname);
        classes_[k.qname] = k;
        class_order_.push_back(k.qname);
        for (const ir::Node* m : c.members)
            if (const auto* inner = ir::get<ir::ClassDecl>(m)) gather(*inner, lang);
    }
    void collect() {
        for (ir::Node* node : units_)
            if (const auto* u = ir::get<ir::Unit>(node))
                for (ir::Node* t : u->types)
                    if (const auto* c = ir::get<ir::ClassDecl>(t)) gather(*c, u->lang.value_or("java"));
        for (auto& [q, k] : classes_) {
            const auto* e = class_type_of(k.decl->extends);
            if (k.kind == "enum") {   // (an enum is a class of the program whose constants are made before main)
            } else if (e != nullptr && classes_.contains(e->name) && k.kind == "interface") k.ifaces.push_back(e->name);
            else if (e != nullptr && classes_.contains(e->name)) k.base_q = e->name;
            else if (e != nullptr && is_exception_name(e->name)) {
                k.exc_base = exception_class(e->name);
                exceptions_ = true;
            } else if (e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object" && e->name != "System.ValueType" && e->name != "java.lang.Record")
                decline("the class " + q + " extends the library class " + e->name);
            for (const ir::TypeP& i : k.decl->implements) {
                const auto* ic = class_type_of(i);
                if (ic != nullptr && classes_.contains(ic->name) && classes_.at(ic->name).kind == "interface") k.ifaces.push_back(ic->name);
                else decline("the class " + q + " implements the library interface " + (ic ? ic->name : std::string("?")));
            }
        }
    }
    const Cls* find_class(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() ? nullptr : &it->second;
    }

    // ---- types
    std::string ty(const ir::TypeP& t) {
        if (!t) decline("a value of no type");
        if (const auto* p = prim_of(t)) {
            if (p->prim == ir::Prim::U16 && (p->encoding || lang_ == "java")) return "unsigned short";
            switch (p->prim) {
                case ir::Prim::Bool: return "bool";
                case ir::Prim::I8: return "signed char";
                case ir::Prim::I16: return "short";
                case ir::Prim::I32: return "int";
                case ir::Prim::I64: return "long long";
                case ir::Prim::U8: return "unsigned char";
                case ir::Prim::U16: return "unsigned short";
                case ir::Prim::U32: return "unsigned int";
                case ir::Prim::U64: return "unsigned long long";
                case ir::Prim::F32: return "float";
                case ir::Prim::F64: return "double";
                default: decline("the type " + ir::to_text(*t) + " has no Objective-C form");
            }
        }
        if (std::holds_alternative<ir::VoidType>(t->body)) return "void";
        if (is_string(t)) return "const char *";
        if (const auto* c = class_type_of(t)) {
            if (!c->args.empty()) decline("the generic type " + c->name);
            if (c->name == "java.lang.Object" || c->name == "System.Object") return "id";
            if (is_exception_name(c->name)) {
                exceptions_ = true;
                return exception_class(c->name) + " *";
            }
            if (const Cls* k = find_class(c->name)) return k->kind == "struct" ? k->cname : k->kind == "interface" ? "id<" + k->cname + ">" : k->cname + " *";
            decline("the library type " + c->name + " has no Objective-C form here (" + where_ + ")");
        }
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body); arr != nullptr && arr->rank == 1 && is_string(arr->elem)) return "const char **";   // (main's arguments: never indexed here)
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body)) {
            if (arr->rank != 1 || arr->count) decline("a multi-dimensional or fixed-size array (" + where_ + ")");
            if (prim_of(arr->elem) == nullptr && !is_class_elem(arr->elem)) decline("an array of strings or arrays (" + where_ + ")");
            return "CBArr_" + array_name(arr->elem) + " *";   // (a reference, as the sources' arrays are: a length and the elements in one allocation)
        }
        decline("the type " + ir::to_text(*t) + " has no Objective-C form");
    }
    static std::string field_name(const std::string& n) { return "f_" + n; }
    bool is_class_elem(const ir::TypeP& t) const {
        const auto* c = class_type_of(t);
        const Cls* k = c ? find_class(c->name) : nullptr;
        return k != nullptr && (k->kind == "class" || k->kind == "enum" || k->kind == "interface");
    }
    const Cls* enum_of(const ir::TypeP& t) const {
        const auto* c = class_type_of(t);
        const Cls* k = c != nullptr ? find_class(c->name) : nullptr;
        return k != nullptr && k->kind == "enum" ? k : nullptr;
    }
    bool declares(const Cls& k, const std::string& name) const {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.empty()) return true;
        }
        return false;
    }
    std::size_t enum_ordinal(const Cls& k, const ir::Node* label) const {
        ir::SymP sym;
        if (const auto* sl = ir::get<ir::Select>(label)) sym = sl->sym;
        else if (const auto* nm = ir::get<ir::Name>(label)) sym = nm->sym;
        std::size_t i = 0;
        for (const ir::Node* m : k.decl->members)
            if (const auto* ec = ir::get<ir::EnumConst>(m)) {
                if (sym && ec->sym->name == sym->name) return static_cast<std::size_t>(ec->value.value_or(static_cast<std::int64_t>(i)));
                ++i;
            }
        decline("a case label that is not a constant of the enumeration (" + where_ + ")");
    }
    std::string array_name(const ir::TypeP& elem) {
        std::string c = ty(elem), n;
        for (const char ch : c) n += std::isalnum(static_cast<unsigned char>(ch)) ? ch : '_';
        arr_types_[n] = c;
        return n;
    }
    std::string array_helpers() const {
        std::string out;
        for (const auto& [n, c] : arr_types_) {
            out += "typedef struct { int length; " + c + " data[]; } CBArr_" + n + ";" + "\n" + "static CBArr_" + n + " *cb_new_" + n + "(int n) {" + "\n" + "    CBArr_" + n + " *a = calloc(1, sizeof(CBArr_" + n + ") + sizeof(" + c + ") * (size_t)n);" + "\n" +
                   "    a->length = n;" + "\n" + "    return a;" + "\n" + "}" + "\n" + "static CBArr_" + n + " *cb_lit_" + n + "(int n, " + c + " const *v) {" + "\n" + "    CBArr_" + n + " *a = cb_new_" + n + "(n);" + "\n" +
                   "    for (int i = 0; i < n; i++) a->data[i] = v[i];" + "\n" + "    return a;" + "\n" + "}" + "\n" + "\n";
        }
        return out;
    }
    bool jfloat_ = false, d2_ = false, sprintf_ = false, strhash_ = false, divide_ = false;
    bool has_to_string(const Cls& k) const {
        for (const Cls* c = &k;; c = &classes_.at(c->base_q)) {
            if (declares(*c, "toString")) return true;
            if (c->base_q.empty()) return false;
        }
    }
    bool declares(const Cls& k, const std::string& name, std::size_t arity) const {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.size() == arity && !(md->sym && md->sym->is_static)) return true;
        }
        return false;
    }
    static std::string sprintf_text() {
        return "#include <stdarg.h>\nstatic const char *cb_sprintf(const char *f, ...) {\n    va_list a, b;\n    va_start(a, f);\n    va_copy(b, a);\n    int n = vsnprintf(0, 0, f, a);\n    va_end(a);\n    char *s = malloc((size_t)n + 1);\n    vsnprintf(s, (size_t)n + 1, f, b);\n    va_end(b);\n    return s;\n}\n\n";
    }
    static std::string jfloat_text() {
        return R"CBO(// Double.toString and Float.toString of Java: the shortest digits that read back, in Java's layout
static char cb_jbuf[8][48];
static int cb_jn = 0;
static const char *cb_jlayout(double v, int fl) {
    char *out = cb_jbuf[cb_jn++ & 7];
    if (v != v) return "NaN";
    if (v > 1.7976931348623157e308) return "Infinity";
    if (v < -1.7976931348623157e308) return "-Infinity";
    if (v == 0) return signbit(v) ? "-0.0" : "0.0";
    char s[40];
    for (int p = 1; p <= 17; p++) {
        snprintf(s, sizeof s, "%.*e", p - 1, v);
        if (fl ? (float)strtod(s, 0) == (float)v : strtod(s, 0) == v) break;
    }
    char digits[24];
    int n = 0, o = 0, neg = 0;
    char *q = s;
    if (*q == '-') { neg = 1; q++; }
    for (; *q && *q != 'e'; q++) if (*q != '.') digits[n++] = *q;
    int e10 = atoi(q + 1);
    while (n > 1 && digits[n - 1] == '0') n--;
    if (neg) out[o++] = '-';
    if (e10 >= -3 && e10 < 7) {
        if (e10 >= 0) {
            for (int k = 0; k <= e10; k++) out[o++] = k < n ? digits[k] : '0';
            out[o++] = '.';
            if (n > e10 + 1) for (int k = e10 + 1; k < n; k++) out[o++] = digits[k];
            else out[o++] = '0';
        } else {
            out[o++] = '0';
            out[o++] = '.';
            for (int k = 0; k < -e10 - 1; k++) out[o++] = '0';
            for (int k = 0; k < n; k++) out[o++] = digits[k];
        }
    } else {
        out[o++] = digits[0];
        out[o++] = '.';
        if (n > 1) for (int k = 1; k < n; k++) out[o++] = digits[k];
        else out[o++] = '0';
        o += sprintf(out + o, "E%d", e10);
    }
    out[o] = 0;
    return out;
}
static const char *cb_jdouble(double v) { return cb_jlayout(v, 0); }
static const char *cb_jfloat32(float v) { return cb_jlayout(v, 1); }
#define cb_jfloat(x) _Generic((x), float: cb_jfloat32, default: cb_jdouble)(x)

)CBO";
    }
    static std::string d2_text() {
        return "static int cb_d2i(double x) {\n    if (x != x) return 0;\n    if (x >= 2147483647.0) return 2147483647;\n    if (x <= -2147483648.0) return -2147483647 - 1;\n    return (int)x;\n}\n"
               "static long long cb_d2l(double x) {\n    if (x != x) return 0;\n    if (x >= 9223372036854775807.0) return 9223372036854775807LL;\n    if (x <= -9223372036854775808.0) return -9223372036854775807LL - 1;\n    return (long long)x;\n}\n\n";
    }
    std::map<std::string, std::string> arr_types_;   // the element types arrays were made of: name, C type
    std::string enum_inits_;                         // the functions that make each enum's constants before main runs (after the interfaces: they send messages)
    std::string array_inits_;                        // constructors that set the static arrays before main runs

    // ---- selectors
    static std::string label(std::size_t i) { return "arg" + std::to_string(i); }
    std::string method_sel_decl(const ir::MethodDecl& md, const std::string& name, bool ctor) {
        std::string head = ctor ? "initWith" : name;
        if (md.params.empty()) return ctor ? "init" : name;
        std::string out;
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const std::string part = i == 0 ? (ctor ? "initWithArg0" : name) : label(i);
            out += (i ? " " : "") + part + ":(" + ty(p->type ? p->type : p->sym->type) + ")" + ident(p->sym->name);
        }
        (void)head;
        return out;
    }
    static std::string call_sel(const std::string& name, std::size_t n, bool ctor, const std::vector<std::string>& args) {
        if (n == 0) return ctor ? "init" : name;
        std::string out;
        for (std::size_t i = 0; i < n; ++i) out += (i ? " " : "") + (i == 0 ? (ctor ? std::string("initWithArg0") : name) : label(i)) + ":" + args[i];
        return out;
    }
    static std::string ident(const std::string& n) {
        static const std::set<std::string> words = {"auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum", "extern", "float", "for", "goto", "if", "int", "long",
                                                    "register", "return", "short", "signed", "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned", "void", "volatile", "while", "id",
                                                    "self", "super", "class", "bool", "nil", "NULL", "main", "in", "out", "inout", "bycopy", "byref", "oneway", "SEL", "IMP", "BOOL", "YES", "NO"};
        return words.contains(n) ? n + "_" : n;
    }

    // ---- expressions
    std::string string_literal(const std::string& s) const {
        std::string out = "\"";
        for (const unsigned char c : s) {
            if (c >= 0x80) decline("text that is not ASCII (" + where_ + ")");
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c >= 0x20 && c != 0x7f) out += static_cast<char>(c);
                    else out += std::format("\\{:03o}", c);
            }
        }
        return out + "\"";
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no Objective-C form yet (" + where_ + ")"); }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (std::holds_alternative<std::monostate>(l.value)) return {"nil", kAtom};
        if (const auto* b = std::get_if<bool>(&l.value)) return {*b ? "true" : "false", kAtom};
        const auto* p = prim_of(n->type);
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            std::string suffix;
            if (p != nullptr) {
                if (p->prim == ir::Prim::I64) suffix = "LL";
                if (p->prim == ir::Prim::U32) suffix = "u";
                if (p->prim == ir::Prim::U64) suffix = "ULL";
                if (p->prim == ir::Prim::F32) suffix = ".0f";
                if (p->prim == ir::Prim::F64) suffix = ".0";
            }
            if (*i == std::numeric_limits<std::int64_t>::min()) return {"(-9223372036854775807LL - 1)", kAtom};
            if (*i == -2147483647 - 1 && (p == nullptr || p->prim == ir::Prim::I32)) return {"(-2147483647 - 1)", kAtom};
            return {std::to_string(*i) + suffix, *i < 0 ? kUnary : kAtom};
        }
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return {std::to_string(*u) + "ULL", kAtom};
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (std::isnan(*d) || std::isinf(*d)) decline("a floating-point NaN or infinity (" + where_ + ")");
            std::string s = std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            return {s + (p != nullptr && p->prim == ir::Prim::F32 ? "f" : ""), *d < 0 ? kUnary : kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) {
            if (p != nullptr && p->prim == ir::Prim::U16) return {std::to_string(static_cast<unsigned char>(s->empty() ? 0 : (*s)[0])), kAtom};
            return {string_literal(*s), kAtom};
        }
        decline("a literal of a kind with no Objective-C form");
    }
    Ex expr_of(ir::Node*, const ir::Paren& p) { return {"(" + expr(p.x).code + ")", kAtom}; }
    Ex expr_of(ir::Node*, const ir::This&) { return {"self", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Super&) { return {"super", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) return {ident(n.sym->name), kAtom};
        if (n.sym->kind == ir::SymKind::Field) return {"self->" + field_name(n.sym->name), kPost};
        if (n.sym->kind == ir::SymKind::EnumConst)
            if (const Cls* k = find_class(n.sym->owner.value_or(""))) return {k->cname + "_" + field_name(n.sym->name), kAtom};
        decline("the name " + n.sym->name + " has no Objective-C form (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Select& s) {
        const std::string owner = s.sym->owner.value_or("");
        {
            static const std::map<std::pair<std::string, std::string>, std::string> constants = {
                {{"java.lang.Integer", "MAX_VALUE"}, "2147483647"}, {{"java.lang.Integer", "MIN_VALUE"}, "(-2147483647 - 1)"}, {{"java.lang.Long", "MAX_VALUE"}, "9223372036854775807LL"},
                {{"java.lang.Long", "MIN_VALUE"}, "(-9223372036854775807LL - 1)"}, {{"java.lang.Short", "MAX_VALUE"}, "32767"}, {{"java.lang.Short", "MIN_VALUE"}, "(-32768)"},
                {{"java.lang.Byte", "MAX_VALUE"}, "127"}, {{"java.lang.Byte", "MIN_VALUE"}, "(-128)"}, {{"System.Int32", "MaxValue"}, "2147483647"},
                {{"System.Int32", "MinValue"}, "(-2147483647 - 1)"}, {{"System.Int64", "MaxValue"}, "9223372036854775807LL"}, {{"System.Int64", "MinValue"}, "(-9223372036854775807LL - 1)"},
                {{"System.UInt32", "MaxValue"}, "4294967295u"}, {{"System.UInt64", "MaxValue"}, "18446744073709551615ULL"}, {{"System.Byte", "MaxValue"}, "255"}};
            if (const auto it = constants.find({owner, s.sym->name}); it != constants.end()) return {it->second, kAtom};
        }
        if (s.sym->is_static || ir::is<ir::TypeName>(s.obj)) {
            const Cls* k = find_class(owner);
            if (k == nullptr) decline("the library member " + owner + "." + s.sym->name + " has no Objective-C form here (" + where_ + ")");
            return {k->cname + "_" + field_name(s.sym->name), kAtom};
        }
        const auto* c = class_type_of(s.obj->type);
        const Cls* k = c ? find_class(c->name) : nullptr;
        const std::string sep = k != nullptr && k->kind == "struct" ? "." : "->";
        return {expr(s.obj).at(kPost) + sep + field_name(s.sym->name), kPost};
    }
    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* one = std::get_if<ir::Node*>(&i.index);
        if (one == nullptr || i.sym || !i.arr->type || !std::holds_alternative<ir::ArrayType>(i.arr->type->body)) decline("an index of a kind with no Objective-C form (" + where_ + ")");
        return {expr(i.arr).at(kPost) + "->data[" + expr(*one).code + "]", kPost};
    }
    Ex expr_of(ir::Node*, const ir::Length& l) { return {expr(l.arr).at(kPost) + "->length", kPost}; }
    Ex expr_of(ir::Node*, const ir::NewArray& na) {
        if (na.dims.size() > 1 || (prim_of(na.elem) == nullptr && !is_class_elem(na.elem))) decline("an array of several dimensions or of strings (" + where_ + ")");
        const std::string n = array_name(na.elem), c = ty(na.elem);
        if (na.init.empty()) return {"cb_new_" + n + "(" + expr(na.dims.at(0)).code + ")", kPost};
        std::string items;
        for (std::size_t k = 0; k < na.init.size(); ++k) items += (k ? ", " : "") + expr(na.init[k]).at(kAssign);
        return {"cb_lit_" + n + "(" + std::to_string(na.init.size()) + ", (" + c + "[]){" + items + "})", kPost};
    }
    Ex expr_of(ir::Node* n, const ir::Unary& u) {
        const Ex x = expr(u.x);
        if (u.op == "++" || u.op == "--") return u.postfix ? Ex{x.at(kPost) + u.op, kPost} : Ex{u.op + x.at(kUnary), kUnary};
        if (u.op == "!" || u.op == "~" || u.op == "-" || u.op == "+") return {u.op + x.at(kUnary), kUnary};
        (void)n;
        decline("the unary operator " + u.op + " (" + where_ + ")");
    }
    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + where_ + ")");
        if (is_string(n->type) && b.op == "+") return sprintf_value(n, "", "");
        const auto* rp = prim_of(n->type);
        const bool integral_result = rp != nullptr && rp->prim != ir::Prim::Bool && rp->prim != ir::Prim::F32 && rp->prim != ir::Prim::F64;
        if (b.op == ">>>") {   // (an unsigned shift: the bits of the left side as an unsigned number, the count taken modulo the width)
            if (!integral_result) decline("an unsigned shift to the right (" + where_ + ")");
            const bool wide = rp->prim == ir::Prim::I64 || rp->prim == ir::Prim::U64;
            return {"(" + ty(n->type) + ")((" + (wide ? "unsigned long long" : "unsigned int") + ")" + expr(b.left).at(kUnary) + " >> (" + expr(b.right).at(kAnd) + " & " + (wide ? "63" : "31") + "))", kUnary};
        }
        if ((b.op == "<<" || b.op == ">>") && integral_result) {   // (the count is taken modulo the width, as in the sources)
            const bool wide = rp->prim == ir::Prim::I64 || rp->prim == ir::Prim::U64;
            return {expr(b.left).at(kShift) + " " + b.op + " (" + expr(b.right).at(kAnd) + " & " + (wide ? "63" : "31") + ")", kShift};
        }
        if ((b.op == "/" || b.op == "%") && integral_result && rp->prim != ir::Prim::U8 && rp->prim != ir::Prim::U16 && rp->prim != ir::Prim::U32 && rp->prim != ir::Prim::U64) {
            const auto* d = ir::get<ir::Lit>(b.right);
            const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
            if (v == nullptr || *v == -1 || *v == 0) {   // (the processor traps on the smallest value over -1: the sources define it)
                divide_ = true;
                return {std::string(b.op == "/" ? "cb_div(" : "cb_rem(") + expr(b.left).code + ", " + expr(b.right).code + ")", kPost};
            }
        }
        if ((b.op == "==" || b.op == "!=") && (is_string(b.left->type) || is_string(b.right->type))) decline("a comparison of strings (" + where_ + "): they are C pointers here");
        static const std::map<std::string, int> level = {{"*", kMul}, {"/", kMul}, {"%", kMul}, {"+", kAdd}, {"-", kAdd}, {"<<", kShift}, {">>", kShift}, {"<", kRel}, {"<=", kRel}, {">", kRel}, {">=", kRel},
                                                         {"==", kEq}, {"!=", kEq}, {"&", kBitAnd}, {"^", kXor}, {"|", kBitOr}, {"&&", kAnd}, {"||", kOr}};
        const auto it = level.find(b.op);
        if (it == level.end()) decline("the operator " + b.op + " (" + where_ + ")");
        return {expr(b.left).at(it->second) + " " + b.op + " " + expr(b.right).at(it->second + 1), it->second};
    }
    Ex expr_of(ir::Node*, const ir::Cond& c) { return {expr(c.cond).at(kOr) + " ? " + expr(c.then).at(kCond) + " : " + expr(c.orelse).at(kCond), kCond}; }
    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        if (c.implicit || (n->type && c.x->type && *n->type == *c.x->type)) return expr(c.x);
        if (enum_of(c.x->type) != nullptr && prim_of(n->type) != nullptr) return {"(" + ty(n->type) + ")" + expr(c.x).at(kPost) + "->cb_ordinal", kUnary};   // (C#: the number of the constant)
        if (const auto* cc = class_type_of(n->type); cc != nullptr && find_class(cc->name) != nullptr && find_class(cc->name)->kind == "class") return {"((" + ty(n->type) + ")" + expr(c.x).at(kUnary) + ")", kAtom};
        if (prim_of(n->type) == nullptr) decline("a conversion to a class or string type (" + where_ + ")");
        if (prim_of(c.x->type) != nullptr && (prim_of(c.x->type)->prim == ir::Prim::F32 || prim_of(c.x->type)->prim == ir::Prim::F64) && prim_of(n->type)->prim != ir::Prim::F32 && prim_of(n->type)->prim != ir::Prim::F64) {
            if (prim_of(n->type)->prim != ir::Prim::I32 && prim_of(n->type)->prim != ir::Prim::I64) decline("a conversion of a floating-point number to that type (" + where_ + ")");
            d2_ = true;
            return {std::string(prim_of(n->type)->prim == ir::Prim::I32 ? "cb_d2i(" : "cb_d2l(") + expr(c.x).code + ")", kPost};
        }
        return {"(" + ty(n->type) + ")" + expr(c.x).at(kUnary), kUnary};
    }
    Ex expr_of(ir::Node*, const ir::InstanceOf& i) {
        if (i.binding != nullptr) decline("a type test with a pattern variable (" + where_ + ")");
        const auto* c = class_type_of(i.test);
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("a type test against a library type (" + where_ + ")");
        return {"[" + expr(i.x).code + " isKindOfClass:[" + k->cname + " class]]", kAtom};
    }
    Ex expr_of(ir::Node* n, const ir::Concat&) { return sprintf_value(n, "", ""); }
    Ex expr_of(ir::Node* n, const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        const std::string op = a.op ? *a.op : "";
        if (op == ">>>") decline("an unsigned shift to the right (" + where_ + ")");
        if (is_string(a.target->type) && op == "+") {
            const std::string t = expr(a.target).code;
            return {t + " = " + sprintf_value(a.value, "%s", ", " + t).code, kAssign};
        }
        (void)n;
        return {expr(a.target).at(kUnary) + " " + op + "= " + expr(a.value).at(kAssign), kAssign};
    }
    Ex expr_of(ir::Node* n, const ir::New& nw) {
        if (nw.body != nullptr) decline("an anonymous class (" + where_ + ")");
        const auto* c = class_type_of(n->type);
        if (c != nullptr && is_exception_name(c->name)) {
            exceptions_ = true;
            return {"[[" + exception_class(c->name) + " alloc] " + (nw.args.empty() ? std::string("init") : "initWithArg0:" + expr(nw.args[0]).code) + "]", kAtom};
        }
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("new of a library class (" + where_ + ")");
        if (k->kind == "struct") {
            if (!nw.args.empty()) decline("a struct made with arguments (" + where_ + ")");
            return {"(" + k->cname + "){0}", kAtom};
        }
        std::vector<std::string> args;
        for (ir::Node* a : nw.args) args.push_back(expr(a).code);
        return {"[[" + k->cname + " alloc] " + call_sel("", args.size(), true, args) + "]", kAtom};
    }

    // the format and arguments of printf for a print's argument
    void flatten(ir::Node* n, std::vector<ir::Node*>& out) {
        if (const auto* p = ir::get<ir::Paren>(n)) return flatten(p->x, out);
        if (const auto* c = ir::get<ir::Concat>(n)) {
            for (ir::Node* x : c->parts) flatten(x, out);
            return;
        }
        if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && b->op == "+" && is_string(n->type)) {
            flatten(b->left, out);
            flatten(b->right, out);
            return;
        }
        out.push_back(n);
    }
    void text_parts(ir::Node* arg, std::string& format, std::string& args) {
        std::vector<ir::Node*> parts;
        if (arg != nullptr) flatten(arg, parts);
        for (ir::Node* p : parts) {
            const auto* lit = ir::get<ir::Lit>(p);
            if (lit != nullptr && is_string(p->type) && std::holds_alternative<std::string>(lit->value)) {
                for (const char c : std::get<std::string>(lit->value)) format += c == '%' ? std::string("%%") : std::string(1, c);
                continue;
            }
            const ir::TypeP& t = p->type;
            const Ex e = expr(p);
            if (is_string(t)) {
                format += "%s";
                args += ", " + e.at(kAssign);
            } else if (const Cls* en = enum_of(t)) {
                if (declares(*en, "toString")) decline("an enumeration with its own toString (" + where_ + ")");
                format += "%s";
                args += ", " + e.at(kPost) + "->cb_name";
            } else if (const auto* pp = prim_of(t)) {
                const bool character = pp->prim == ir::Prim::U16 && (pp->encoding || lang_ == "java");
                switch (pp->prim) {
                    case ir::Prim::Bool:
                        format += "%s";
                        args += ", " + e.at(kOr) + (lang_ == "csharp" ? " ? \"True\" : \"False\"" : " ? \"true\" : \"false\"");
                        break;
                    case ir::Prim::I8: case ir::Prim::I16: case ir::Prim::I32: format += "%d"; args += ", " + e.at(kAssign); break;
                    case ir::Prim::U8: case ir::Prim::U32: format += "%u"; args += ", " + e.at(kAssign); break;
                    case ir::Prim::U16: format += character ? "%c" : "%u"; args += ", " + e.at(kAssign); break;
                    case ir::Prim::I64: format += "%lld"; args += ", " + e.at(kAssign); break;
                    case ir::Prim::U64: format += "%llu"; args += ", " + e.at(kAssign); break;
                    default:
                        if (lang_ != "java") decline("a floating-point number in text (" + where_ + "): C#'s layout is not written");
                        jfloat_ = true;
                        format += "%s";
                        args += ", cb_jfloat(" + e.code + ")";
                }
            } else if (const auto* oc = class_type_of(t); oc != nullptr && find_class(oc->name) != nullptr && find_class(oc->name)->kind == "class" && has_to_string(*find_class(oc->name))) {
                format += "%s";   // (an object of the program: its toString)
                args += ", [" + e.code + " toString]";
            } else {
                decline("a value of that type in text (" + where_ + ")");
            }
        }
    }
    // a string made of the parts: C's strings are values nobody owns, so it is formatted into an allocation
    Ex sprintf_value(ir::Node* arg, const std::string& prefix_format, const std::string& prefix_args) {
        std::string format = prefix_format, args = prefix_args;
        text_parts(arg, format, args);
        std::string lit;
        for (const char c : format) lit += c == '"' ? std::string("\\\"") : c == '\\' ? std::string("\\\\") : c == '\n' ? std::string("\\n") : std::string(1, c);
        sprintf_ = true;
        return {"cb_sprintf(" + std::string(1, '"') + lit + std::string(1, '"') + args + ")", kPost};
    }
    std::string printf_call(ir::Node* arg, bool newline) {
        std::string format, args;
        text_parts(arg, format, args);
        if (newline) format += "\n";
        std::string lit;
        for (const char c : format) lit += c == '\n' ? std::string("\\n") : c == '"' ? std::string("\\\"") : c == '\\' ? std::string("\\\\") : std::string(1, c);
        return "printf(\"" + lit + "\"" + args + ")";
    }

    Ex expr_of(ir::Node*, const ir::Call& c) {
        if (!c.sym) decline("a call with no symbol");
        if (const Cls* en = c.target != nullptr && !ir::is<ir::TypeName>(c.target) ? enum_of(c.target->type) : nullptr; en != nullptr && c.args.empty() && (c.sym->name == "ordinal" || c.sym->name == "name" || c.sym->name == "toString") && !declares(*en, c.sym->name))
            return {expr(c.target).at(kPost) + (c.sym->name == "ordinal" ? "->cb_ordinal" : "->cb_name"), kPost};
        if (c.sym->is_static && c.args.empty() && c.sym->name == "values")
            if (const Cls* ok = find_class(c.sym->owner.value_or("")); ok != nullptr && ok->kind == "enum") return {ok->cname + "_cb_values", kAtom};
        if (c.sym->owner.value_or("") == "System.Enum" && c.sym->name == "GetValues" && c.args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(c.args[0]); cl != nullptr && class_type_of(cl->of) != nullptr && find_class(class_type_of(cl->of)->name) != nullptr && find_class(class_type_of(cl->of)->name)->kind == "enum")
                return {find_class(class_type_of(cl->of)->name)->cname + "_cb_values", kAtom};
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if ((owner == "java.io.PrintStream" && (name == "println" || name == "print")) || (owner == "System.Console" && (name == "WriteLine" || name == "Write"))) {
            if (c.args.size() > 1) decline("a formatted write (" + where_ + ")");
            return {printf_call(c.args.empty() ? nullptr : c.args[0], name == "println" || name == "WriteLine"), kAtom};
        }
        if ((owner == "java.lang.Math" || owner == "System.Math") && (name == "abs" || name == "Abs") && prim_of(c.args.at(0)->type) != nullptr &&
            prim_of(c.args.at(0)->type)->prim != ir::Prim::F32 && prim_of(c.args.at(0)->type)->prim != ir::Prim::F64)
            return {"abs(" + expr(c.args[0]).code + ")", kAtom};
        if (owner == "java.lang.Integer" && name == "hashCode" && c.args.size() == 1) return {expr(c.args[0]).code, kAtom};
        if (owner == "java.lang.Long" && name == "hashCode" && c.args.size() == 1) return {"(int) (" + expr(c.args[0]).at(kXor) + " ^ ((unsigned long long) " + expr(c.args[0]).at(kUnary) + " >> 32))", kAtom};
        if (owner == "java.lang.Boolean" && name == "hashCode" && c.args.size() == 1) return {"(" + expr(c.args[0]).at(kOr) + " ? 1231 : 1237)", kAtom};
        if (owner == "java.util.Objects" && c.args.size() == 1 && name == "hashCode") {
            const ir::TypeP t = c.args[0]->type;
            if (is_string(t)) {
                strhash_ = true;
                return {"cb_strhash(" + expr(c.args[0]).code + ")", kAtom};
            }
            const auto* oc = class_type_of(t);
            if (oc != nullptr && find_class(oc->name) != nullptr) return {"(" + expr(c.args[0]).at(kPost) + " == nil ? 0 : [" + expr(c.args[0]).code + " hashCode])", kAtom};
            if (prim_of(t) != nullptr && prim_of(t)->prim == ir::Prim::I32) return {expr(c.args[0]).code, kAtom};
        }
        if (owner == "java.util.Objects" && c.args.size() == 2 && name == "equals") {
            const ir::TypeP t = c.args[0]->type;
            const auto* oc = class_type_of(t);
            const Cls* ok2 = oc != nullptr ? find_class(oc->name) : nullptr;
            if (is_string(t)) return {"(strcmp(" + expr(c.args[0]).code + ", " + expr(c.args[1]).code + ") == 0)", kAtom};
            if (prim_of(t) != nullptr) return {"(" + expr(c.args[0]).at(kEq) + " == " + expr(c.args[1]).at(kEq + 1) + ")", kAtom};
            if (ok2 != nullptr && declares(*ok2, "equals", 1)) return {"(" + expr(c.args[0]).at(kPost) + " == nil ? " + expr(c.args[1]).at(kEq + 1) + " == nil : [" + expr(c.args[0]).code + " equals:" + expr(c.args[1]).code + "])", kAtom};
        }
        if ((owner == "java.lang.String" || owner == "System.String") && c.target != nullptr) {   // (a string is a `const char *`)
            if (name == "length" && c.args.empty()) return {"(int) strlen(" + expr(c.target).code + ")", kUnary};
            if ((name == "equals" || name == "Equals") && c.args.size() == 1 && is_string(c.args[0]->type)) return {"(strcmp(" + expr(c.target).code + ", " + expr(c.args[0]).code + ") == 0)", kAtom};
        }
        if (name == "getMessage" && (owner == "java.lang.Throwable" || is_exception_name(owner)) && c.target != nullptr) return {"[" + expr(c.target).code + " getMessage]", kAtom};
        const Cls* ok = find_class(owner);
        if (ok == nullptr) decline("the library member " + owner + "." + name + " has no Objective-C form here (" + where_ + ")");
        if (c.sym->varargs) decline("a method with a variable number of arguments (" + where_ + ")");
        std::vector<std::string> args;
        for (ir::Node* a : c.args) args.push_back(expr(a).code);
        const std::string sel = call_sel(name == "<init>" ? "init" : name, args.size(), false, args);
        std::string recv;
        if (ir::is<ir::Super>(c.target)) recv = "super";
        else if (c.target == nullptr) recv = c.sym->is_static ? ok->cname : "self";
        else if (ir::is<ir::TypeName>(c.target)) recv = ok->cname;
        else recv = expr(c.target).code;
        return {"[" + recv + " " + sel + "]", kAtom};
    }

    // ---- statements
    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no Objective-C form yet (" + where_ + ")"); }
    void suite(const ir::Suite& su) {
        if (const auto* one = std::get_if<ir::Node*>(&su)) {
            if (*one != nullptr) stmt(*one);
        } else {
            for (ir::Node* x : std::get<std::vector<ir::Node*>>(su)) stmt(x);
        }
    }
    void braced(const ir::Suite& su) {
        ++depth_;
        suite(su);
        --depth_;
    }
    void stmt_of(ir::Node*, const ir::Block& b) {
        for (ir::Node* x : b.stmts) stmt(x);
    }
    void stmt_of(ir::Node*, const ir::Empty&) {}
    void stmt_of(ir::Node*, const ir::Throw& t) { line("@throw " + expr(t.expr).code + ";"); }
    void stmt_of(ir::Node*, const ir::Try& t) {
        if (!t.resources.empty() || t.fault_body != nullptr) decline("a try with resources or a fault block (" + where_ + ")");
        line("@try {");
        ++depth_;
        stmt(t.body);
        --depth_;
        for (const ir::Node* cn : t.catches) {
            const auto* ca = ir::get<ir::Catch>(cn);
            if (ca->filter != nullptr) decline("a catch with a filter (" + where_ + ")");
            for (const ir::TypeP& type : ca->types) {
                line("} @catch (" + ty(type) + (ca->sym ? ident(ca->sym->name) : "ex_") + ") {");
                ++depth_;
                stmt(ca->body);
                --depth_;
            }
        }
        if (t.finally_body != nullptr) {
            line("} @finally {");
            ++depth_;
            stmt(t.finally_body);
            --depth_;
        }
        line("}");
    }
    void stmt_of(ir::Node*, const ir::Comment& c) {
        if (c.text && c.text->find('\n') == std::string::npos) line("// " + *c.text);
    }
    void stmt_of(ir::Node*, const ir::Local& l) {
        const std::string type = ty(l.type ? l.type : l.sym->type);
        line(type + (type.back() == '*' ? "" : " ") + ident(l.sym->name) + (l.init != nullptr ? " = " + expr(l.init).at(kAssign) : "") + ";");
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) { line(expr(e.expr).code + ";"); }
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* v = ir::get<ir::Local>(f.var);
        if (const auto* gv = ir::get<ir::Call>(f.iterable); gv != nullptr && gv->sym && gv->sym->owner.value_or("") == "System.Enum" && gv->sym->name == "GetValues" && gv->args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(gv->args[0]); cl != nullptr) f.iterable->type = ir::array_of(cl->of);   // (Enum.GetValues(typeof(T)): the array of the constants)
        if (v == nullptr || !f.iterable->type || !std::holds_alternative<ir::ArrayType>(f.iterable->type->body)) decline("a for-each over something that is not an array (" + where_ + ")");
        const std::string a = "cb_a" + std::to_string(depth_), k = "cb_k" + std::to_string(depth_);
        const std::string type = ty(v->type ? v->type : v->sym->type);
        line("{");
        ++depth_;
        line(ty(f.iterable->type) + a + " = " + expr(f.iterable).at(kAssign) + ";");
        line("for (int " + k + " = 0; " + k + " < " + a + "->length; " + k + "++) {");
        ++depth_;
        line(type + " " + ident(v->sym->name) + " = " + a + "->data[" + k + "];");
        --depth_;
        braced(f.body);
        line("}");
        --depth_;
        line("}");
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        line("if (" + expr(i.cond).code + ") {");
        braced(i.then);
        const bool has_else = std::holds_alternative<ir::Node*>(i.orelse) ? std::get<ir::Node*>(i.orelse) != nullptr : !std::get<std::vector<ir::Node*>>(i.orelse).empty();
        if (has_else) {
            line("} else {");
            braced(i.orelse);
        }
        line("}");
    }
    void stmt_of(ir::Node*, const ir::While& w) {
        line("while (" + expr(w.cond).code + ") {");
        braced(w.body);
        line("}");
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line("do {");
        braced(w.body);
        line("} while (" + expr(w.cond).code + ");");
    }
    void stmt_of(ir::Node*, const ir::For& f) {
        line("{");
        ++depth_;
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) stmt(i);
            else line(expr(i).code + ";");
        }
        std::string update;
        for (std::size_t k = 0; k < f.update.size(); ++k) update += (k ? ", " : "") + expr(f.update[k]).code;
        line("for (; " + (f.cond ? expr(f.cond).code : std::string()) + "; " + update + ") {");
        braced(f.body);
        line("}");
        --depth_;
        line("}");
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || b.value != nullptr) decline("a labelled break (" + where_ + ")");
        line("break;");
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        if (c.label) decline("a labelled continue (" + where_ + ")");
        line("continue;");
    }
    void stmt_of(ir::Node*, const ir::Return& r) { line(r.expr ? "return " + expr(r.expr).code + ";" : "return;"); }
    void stmt_of(ir::Node*, const ir::Goto& g) { line("goto " + ident(g.label.value_or("L")) + ";"); }
    void stmt_of(ir::Node*, const ir::Labeled& l) {
        line(ident(l.label.value_or("L")) + ":;");
        suite(l.body);
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        if (sw.lifted || is_string(sw.expr->type)) decline("a switch on strings or a nullable (" + where_ + ")");
        const Cls* en = enum_of(sw.expr->type);
        line("switch (" + (en != nullptr ? expr(sw.expr).at(kPost) + "->cb_ordinal" : expr(sw.expr).code) + ") {");
        for (ir::Node* cn : sw.cases) {
            const auto* c = ir::get<ir::Case>(cn);
            for (ir::Node* l : c->labels) line("case " + (en != nullptr ? std::to_string(enum_ordinal(*en, l)) : expr(l).code) + ":");
            for (const auto& [lo, hi] : c->ranges) line("case " + std::to_string(lo) + " ... " + std::to_string(hi) + ":");
            if (c->is_default) line("default:");
            ++depth_;
            for (ir::Node* x : c->body) stmt(x);
            --depth_;
        }
        line("}");
    }

    // ---- declarations
    std::string struct_decl(const Cls& k) {
        std::string out = "typedef struct {\n";
        for (const ir::Node* m : k.decl->members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                where_ = k.qname + "." + f->sym->name;
                const std::string type = ty(f->type ? f->type : f->sym->type);
                out += "    " + type + (type.back() == '*' ? "" : " ") + field_name(f->sym->name) + ";\n";
            } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                if (md->kind == "ctor" && md->params.empty()) continue;
                decline("a method or constructor of the struct " + k.qname + " (" + md->name.value_or("?") + "): a C struct holds data only");
            } else if (!ir::is<ir::ClassDecl>(m)) {
                decline("a member of the struct " + k.qname + " a C struct cannot hold");
            }
        }
        return out + "} " + k.cname + ";\n";
    }
    std::string static_fields(const Cls& k) {
        std::string out;
        if (k.kind == "enum") {   // the constants and `values()`, made by one function before main
            std::string made, all;
            std::size_t n = 0;
            ir::TypeP type;
            for (const ir::Node* m : k.decl->members)
                if (const auto* ec = ir::get<ir::EnumConst>(m)) {
                    where_ = k.qname;
                    type = ec->sym->type;
                    const std::string g = k.cname + "_" + field_name(ec->sym->name);
                    out += "static " + k.cname + " *" + g + ";\n";
                    std::vector<std::string> args;
                    for (ir::Node* a : ec->args) args.push_back(expr(a).code);
                    made += "    " + g + " = [[" + k.cname + " alloc] " + call_sel("", args.size(), true, args) + "]; " + g + "->cb_name = \"" + ec->sym->name + "\"; " + g + "->cb_ordinal = " + std::to_string(ec->value.value_or(static_cast<std::int64_t>(n))) + ";\n";
                    all += (n ? ", " : "") + g;
                    ++n;
                }
            const std::string an = array_name(type);
            out += "static CBArr_" + an + " *" + k.cname + "_cb_values;\n";
            enum_inits_ += "__attribute__((constructor)) static void cb_init_enum_" + k.cname + "(void) {\n" + made + "    " + k.cname + "_cb_values = cb_lit_" + an + "(" + std::to_string(n) + ", (" + k.cname + " *[]){" + all + "});\n}\n\n";
        }
        for (const ir::Node* m : k.decl->members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr || !f->sym->is_static) continue;
            where_ = k.qname + "." + f->sym->name;
            const std::string type = ty(f->type ? f->type : f->sym->type);
            out += "static " + type + (type.back() == '*' ? "" : " ") + k.cname + "_" + field_name(f->sym->name);
            if (f->init != nullptr && (std::holds_alternative<ir::ArrayType>((f->type ? f->type : f->sym->type)->body) || !ir::is<ir::Lit>(f->init))) {   // (not a constant: set by a function that runs before main)
                const std::string name = k.cname + "_" + field_name(f->sym->name);
                array_inits_ += "__attribute__((constructor)) static void cb_init_" + name + "(void) { " + name + " = " + expr(f->init).at(kAssign) + "; }" + "\n";
            } else if (f->init != nullptr) {
                out += " = " + expr(f->init).at(kAssign);
            }
            out += ";\n";
        }
        return out;
    }
    std::string base_name(const Cls& k) const { return !k.base_q.empty() ? classes_.at(k.base_q).cname : !k.exc_base.empty() ? k.exc_base : "NSObject"; }
    bool exceptions_ = false;
    static std::string exception_text() {
        std::string out = "// the library's exceptions: one class each, so that a catch tells them apart\n";
        for (const auto& [name, parent] : library_exceptions()) {
            const std::string c = exception_class(name);
            if (parent.empty()) out += "@interface " + c + " : NSObject {\n@public\n    const char *cb_msg;\n}\n- (instancetype)initWithArg0:(const char *)m;\n- (const char *)getMessage;\n@end\n@implementation " + c + "\n- (instancetype)initWithArg0:(const char *)m {\n    self = [super init];\n    if (self) cb_msg = m;\n    return self;\n}\n- (const char *)getMessage {\n    return cb_msg;\n}\n@end\n\n";
            else out += "@interface " + c + " : " + exception_class(parent) + "\n@end\n@implementation " + c + "\n@end\n\n";
        }
        return out;
    }

    // the interfaces a class implements, those they extend included
    void all_ifaces(const std::string& q, std::set<std::string>& out) const {
        for (const std::string& i : classes_.at(q).ifaces)
            if (out.insert(i).second) all_ifaces(i, out);
    }
    static std::vector<ir::Node*> body_of(const ir::MethodDecl& md) {
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one == nullptr) return {};
            if (const auto* b = ir::get<ir::Block>(*one)) return b->stmts;
            return {*one};
        }
        return std::get<std::vector<ir::Node*>>(md.body);
    }
    static bool is_static_method(const ir::MethodDecl& md) { return md.sym && md.sym->is_static; }
    // a protocol declares each method (its default methods are written in each class that does not supply its own: a protocol holds no body); the static methods are in a class of the same name
    std::string protocol_decl(const Cls& k) {
        std::string out = "@protocol " + k.cname;
        if (!k.ifaces.empty()) {
            out += " <";
            for (std::size_t i = 0; i < k.ifaces.size(); ++i) out += (i ? ", " : "") + classes_.at(k.ifaces[i]).cname;
            out += ">";
        }
        out += "\n";
        std::string statics;
        for (const ir::Node* m : k.decl->members) {
            if (ir::is<ir::FieldDecl>(m) || ir::is<ir::Property>(m)) decline("a constant or property of the interface " + k.qname);
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr || md->kind.value_or("method") != "method") continue;
            where_ = k.qname + "." + md->name.value_or("?");
            if (!md->tparams.empty() || !md->typeparams.empty() || (md->sym && md->sym->varargs)) decline("a generic or variable-argument method (" + where_ + ")");
            const std::string decl = std::string(is_static_method(*md) ? "+ (" : "- (") + (is_void(md->ret) ? "void" : ty(md->ret)) + ")" + method_sel_decl(*md, md->name.value_or(""), false) + ";\n";
            (is_static_method(*md) ? statics : out) += decl;
        }
        out += "@end\n\n";
        if (!statics.empty()) out += "@interface " + k.cname + " : NSObject\n" + statics + "@end\n\n";
        return out;
    }
    // the default methods of the interfaces a class implements, written in the class where neither it nor a base class supplies the method
    std::string default_copies(const Cls& k) {
        std::set<std::string> mine, inherited;
        all_ifaces(k.qname, mine);
        for (std::string b = k.base_q; !b.empty(); b = classes_.at(b).base_q) all_ifaces(b, inherited);
        std::string out;
        for (const std::string& iq : mine) {
            if (inherited.contains(iq)) continue;
            const Cls& ik = classes_.at(iq);
            for (const ir::Node* m : ik.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md == nullptr || md->kind.value_or("method") != "method" || is_static_method(*md)) continue;
                const std::vector<ir::Node*> stmts = body_of(*md);
                if (stmts.empty()) continue;
                const std::string name = md->name.value_or("");
                bool provided = false;
                for (const Cls* c = &k;; c = &classes_.at(c->base_q)) {
                    for (const ir::Node* cm : c->decl->members) {
                        const auto* cd = ir::get<ir::MethodDecl>(cm);
                        if (cd != nullptr && cd->kind.value_or("method") == "method" && cd->name.value_or("") == name && cd->params.size() == md->params.size() && !is_static_method(*cd)) provided = true;
                    }
                    if (provided || c->base_q.empty()) break;
                }
                if (provided) continue;
                where_ = ik.qname + "." + name;
                out_.clear();
                depth_ = 1;
                for (ir::Node* x : stmts) stmt(x);
                out += std::string("- (") + (is_void(md->ret) ? "void" : ty(md->ret)) + ")" + method_sel_decl(*md, name, false) + " {\n" + out_ + "}\n";
            }
        }
        return out;
    }
    std::string interface_decl(const Cls& k) {
        if (k.kind == "interface") return protocol_decl(k);
        std::string out = "@interface " + k.cname + " : " + base_name(k);
        if (!k.ifaces.empty()) {
            out += " <";
            for (std::size_t i = 0; i < k.ifaces.size(); ++i) out += (i ? ", " : "") + classes_.at(k.ifaces[i]).cname;
            out += ">";
        }
        out += " {\n@public\n";
        for (const ir::Node* m : k.decl->members)
            if (ir::is<ir::Property>(m) || (ir::is<ir::EnumConst>(m) && k.kind != "enum")) decline("a property or enumeration constant (" + k.qname + ")");
            else if (const auto* ec = ir::get<ir::EnumConst>(m); ec != nullptr && ec->body != nullptr) decline("an enumeration constant with a body of its own (" + k.qname + ")");
        if (k.kind == "enum") out += "    int cb_ordinal;\n    const char *cb_name;\n";
        for (const ir::Node* m : k.decl->members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr || f->sym->is_static) continue;
            where_ = k.qname + "." + f->sym->name;
            const std::string type = ty(f->type ? f->type : f->sym->type);
            out += "    " + type + (type.back() == '*' ? "" : " ") + field_name(f->sym->name) + ";\n";
        }
        out += "}\n";
        std::set<std::string> seen;
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr) continue;
            const std::string kind = md->kind.value_or("method");
            if (kind == "static_init" || kind == "init") continue;
            where_ = k.qname + "." + md->name.value_or("?");
            if (!md->tparams.empty() || !md->typeparams.empty() || (md->sym && md->sym->varargs)) decline("a generic or variable-argument method (" + where_ + ")");
            if (has_mod(md->mods, "operator") || has_mod(md->mods, "iterator") || has_mod(md->mods, "async")) decline("an operator, iterator or async method (" + where_ + ")");
            const bool ctor = kind == "ctor";
            const std::string decl = (ctor ? "- (instancetype)" : std::string(md->sym && md->sym->is_static ? "+ (" : "- (") + (is_void(md->ret) ? "void" : ty(md->ret)) + ")") + method_sel_decl(*md, md->name.value_or(""), ctor);
            const std::string key = std::string(ctor ? "-init" : md->sym && md->sym->is_static ? "+" : "-") + std::to_string(md->params.size()) + (ctor ? "" : md->name.value_or(""));
            if (!seen.insert(key).second) decline("two " + std::string(ctor ? "constructors" : "methods named " + md->name.value_or("")) + " of the same number of parameters in " + k.qname + " (the selector would be the same)");
            out += decl + ";\n";
        }
        return out + "@end\n\n";
    }

    std::string implementation(const Cls& k) {
        if (k.kind == "interface") {   // only its static methods have a body here
            bool any = false;
            for (const ir::Node* m : k.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                any = any || (md != nullptr && md->kind.value_or("method") == "method" && is_static_method(*md));
            }
            if (!any) return "";
        }
        std::string out = "@implementation " + k.cname + "\n";
        bool has_ctor = k.kind == "interface";
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr) continue;
            if (k.kind == "interface" && (md->kind.value_or("method") != "method" || !is_static_method(*md))) continue;
            const std::string kind = md->kind.value_or("method");
            if (kind == "static_init" || kind == "init") {
                if (kind == "static_init") decline("a static initialiser (" + k.qname + ")");
                continue;
            }
            const std::string name = md->name.value_or("");
            where_ = k.qname + "." + name;
            if (kind == "method" && has_mod(md->mods, "new") && !k.base_q.empty()) decline("the method " + k.qname + "." + name + " hides one of its base class (a message is sent to the object's own class)");
            out_.clear();
            depth_ = 1;
            const bool ctor = kind == "ctor";
            has_ctor = has_ctor || ctor;
            std::vector<ir::Node*> stmts;
            if (const auto* one = std::get_if<ir::Node*>(&md->body)) {
                if (*one != nullptr) {
                    if (const auto* b = ir::get<ir::Block>(*one)) stmts = b->stmts;
                    else stmts = {*one};
                }
            } else {
                stmts = std::get<std::vector<ir::Node*>>(md->body);
            }
            if (ctor) {
                std::size_t first = 0;
                std::string super_call = "[super init]";
                bool chained = false;
                if (!stmts.empty()) {
                    if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                        first = 1;
                        std::vector<std::string> args;
                        for (ir::Node* a : cc->args) args.push_back(expr(a).code);
                        const std::string ck = cc->kind.value_or("");
                        chained = ck.starts_with("this");
                        super_call = "[" + std::string(chained ? "self" : "super") + " " + call_sel("", args.size(), true, args) + "]";
                        if (!chained && k.base_q.empty() && k.exc_base.empty()) super_call = "[super init]";
                    }
                }
                line("self = " + super_call + ";");
                line("if (self) {");
                ++depth_;
                if (!chained)
                    for (const ir::Node* fm : k.decl->members) {
                        const auto* f = ir::get<ir::FieldDecl>(fm);
                        if (f != nullptr && !f->sym->is_static && f->init != nullptr) line("self->" + field_name(f->sym->name) + " = " + expr(f->init).at(kAssign) + ";");
                    }
                for (std::size_t i = first; i < stmts.size(); ++i) stmt(stmts[i]);
                --depth_;
                line("}");
                line("return self;");
                out += "- (instancetype)" + method_sel_decl(*md, name, true) + " {\n" + out_ + "}\n";
                continue;
            }
            if (has_mod(md->mods, "abstract") && stmts.empty()) {
                out += std::string(md->sym && md->sym->is_static ? "+ (" : "- (") + (is_void(md->ret) ? "void" : ty(md->ret)) + ")" + method_sel_decl(*md, name, false) + " {\n    abort();\n}\n";
                continue;
            }
            for (ir::Node* s : stmts) stmt(s);
            out += std::string(md->sym && md->sym->is_static ? "+ (" : "- (") + (is_void(md->ret) ? "void" : ty(md->ret)) + ")" + method_sel_decl(*md, name, false) + " {\n" + out_ + "}\n";
        }
        if (k.kind != "interface") out += default_copies(k);
        if (!has_ctor) {
            // the default constructor the source left to the compiler: its field initialisers run
            out_.clear();
            depth_ = 1;
            where_ = k.qname;
            line("self = [super init];");
            line("if (self) {");
            ++depth_;
            for (const ir::Node* fm : k.decl->members) {
                const auto* f = ir::get<ir::FieldDecl>(fm);
                if (f != nullptr && !f->sym->is_static && f->init != nullptr) line("self->" + field_name(f->sym->name) + " = " + expr(f->init).at(kAssign) + ";");
            }
            --depth_;
            line("}");
            line("return self;");
            out += "- (instancetype)init {\n" + out_ + "}\n";
        }
        return out + "@end\n\n";
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Emitter emitter(units);
    return emitter.run();
}

std::string stub_foundation_header() {
    // a root class on the runtime alone (libobjc2 has none: NSObject is GNUstep's base library's): what the generated programs need of NSObject
    return "#pragma once\n#include <stdio.h>\n#include <stdlib.h>\n#include <stdbool.h>\n#import <objc/runtime.h>\n"
           "__attribute__((objc_root_class)) @interface NSObject { @public Class isa; }\n+ (instancetype)alloc;\n- (instancetype)init;\n- (BOOL)isKindOfClass:(Class)c;\n+ (Class)class;\n@end\n"
           "@implementation NSObject\n+ (instancetype)alloc { return class_createInstance(self, 0); }\n- (instancetype)init { return self; }\n+ (Class)class { return self; }\n"
           "- (BOOL)isKindOfClass:(Class)c { for (Class k = object_getClass(self); k; k = class_getSuperclass(k)) if (k == c) return YES; return NO; }\n@end\n";
}

std::optional<std::filesystem::path> find_clang() {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto env = fs::get_env("CB_CLANG"); env && is_file(fs::from_text(*env))) return fs::from_text(*env);
    if (const auto own = toolfind::in_toolchains("msys2/mingw64/bin/clang.exe")) return *own;
    if (const auto path = fs::get_env("PATH"))
        for (const std::string_view dir : text::split(*path, ';'))
            if (!dir.empty() && is_file(fs::from_text(dir) / "clang.exe")) return fs::from_text(dir) / "clang.exe";
    const stdfs::path vs = "C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/Llvm/x64/bin/clang.exe";
    if (is_file(vs)) return vs;
    return std::nullopt;
}

std::optional<std::filesystem::path> find_runtime() {
    if (const auto own = toolfind::in_toolchains("msys2/mingw64/lib/libobjc.dll.a")) return own->parent_path().parent_path();   // <root>
    return std::nullopt;
}

}  // namespace cb::translate::backends::objc_l2
