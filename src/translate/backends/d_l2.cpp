// cb-unity: alone
// translate/backends/d_l2.cpp -- see d_l2.hpp.
#include "translate/backends/d_l2.hpp"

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

namespace cb::translate::backends::d_l2 {

namespace {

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
// the D class that stands for a library exception
std::string exception_class(const std::string& n) { return std::string(n.starts_with("System.") ? "Cb_S" : "Cb_") + n.substr(n.rfind('.') + 1); }

struct Cls {
    const ir::ClassDecl* decl = nullptr;
    std::string qname, dname, lang, kind, base_q;
    bool exception = false;
    std::string exc_base;   // the library exception it extends
    std::vector<std::string> ifaces;
};

class Emitter {
public:
    explicit Emitter(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> run() {
        collect();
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
            lang_ = classes_.at(q).lang;
            class_decl(classes_.at(q));
            out_ += "\n";
        }
        std::string entry;
        for (const std::string& q : order) {
            const Cls& k = classes_.at(q);
            if (k.kind != "class") continue;
            for (const ir::Node* m : k.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md == nullptr || !md->sym || !md->sym->is_static || md->params.size() > 1) continue;
                const std::string n = md->name.value_or("");
                if (n != "main" && n != "Main") continue;
                const bool code = md->ret && prim_of(md->ret) != nullptr && prim_of(md->ret)->prim == ir::Prim::I32;
                const std::string call = k.dname + "." + ident(n) + (md->params.empty() ? "()" : "(null)");
                entry = code ? "int main() {\n    return " + call + ";\n}\n" : "void main() {\n    " + call + ";\n}\n";
                break;
            }
            if (!entry.empty()) break;
        }
        return {{"app.d", "// written by CodeBreaker's D back end\nimport std.stdio;\nimport std.conv;\nimport std.string;\nimport std.uni;\n\n" + (exceptions_ ? exception_text() : std::string()) + (helpers_ ? helper_text() : std::string()) + (floats_ ? float_text() : std::string()) + out_ + entry}};
    }

    static std::string floats() { return float_text(); }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, Cls> classes_;
    std::vector<std::string> class_order_;
    std::string lang_ = "java";
    std::string where_;
    std::string out_;
    int depth_ = 0;
    bool helpers_ = false;
    bool floats_ = false;
    static bool is_unsigned_prim(ir::Prim p) { return p == ir::Prim::U8 || p == ir::Prim::U16 || p == ir::Prim::U32 || p == ir::Prim::U64; }

    // D starts a floating-point field at NaN and a wchar at 0xFFFF; the sources start them at zero
    static std::string default_value(const ir::TypeP& t) {
        const auto* p = prim_of(t);
        if (p == nullptr) return "";
        if (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64) return " = 0.0";
        if (p->prim == ir::Prim::U16) return " = 0";
        return "";
    }
    static std::string float_text() {
        return R"CBD(// Double.toString (Java) and double.ToString() (C#): the shortest digits that read back as the same number, in the source's layout
string cb_digits(T)(T v, out int e10)
{
    foreach (p; 1 .. (is(T == float) ? 10 : 18))
    {
        string s = format("%.*e", p - 1, v);
        if (cast(T) to!double(s) == v)
        {
            auto k = s.indexOf('e');
            e10 = to!int(s[k + 1 .. $]);
            string d;
            foreach (ch; s[0 .. k]) if (ch >= '0' && ch <= '9') d ~= ch;
            while (d.length > 1 && d[$ - 1] == '0') d = d[0 .. $ - 1];
            return d;
        }
    }
    return "0";
}
string cb_jfloat(T)(T v)
{
    if (v != v) return "NaN";
    if (v == T.infinity) return "Infinity";
    if (v == -T.infinity) return "-Infinity";
    if (v == 0) return (1 / v < 0) ? "-0.0" : "0.0";
    string sign = v < 0 ? "-" : "";
    int e;
    string d = cb_digits!T(v < 0 ? -v : v, e);
    if (e >= -3 && e < 7)
    {
        if (e >= 0)
        {
            while (d.length < e + 1) d ~= '0';
            string frac = d[e + 1 .. $];
            return sign ~ d[0 .. e + 1] ~ "." ~ (frac.length ? frac : "0");
        }
        string z; foreach (i; 0 .. -e - 1) z ~= '0';
        return sign ~ "0." ~ z ~ d;
    }
    return sign ~ d[0 .. 1] ~ "." ~ (d.length > 1 ? d[1 .. $] : "0") ~ "E" ~ to!string(e);
}
string cb_cfloat(T)(T v)
{
    if (v != v) return "NaN";
    if (v == T.infinity) return "Infinity";
    if (v == -T.infinity) return "-Infinity";
    if (v == 0) return (1 / v < 0) ? "-0" : "0";
    string sign = v < 0 ? "-" : "";
    int e;
    string d = cb_digits!T(v < 0 ? -v : v, e);
    if (e >= -4 && e < 15)
    {
        if (e >= 0)
        {
            while (d.length < e + 1) d ~= '0';
            string frac = d[e + 1 .. $];
            return sign ~ d[0 .. e + 1] ~ (frac.length ? "." ~ frac : "");
        }
        string z; foreach (i; 0 .. -e - 1) z ~= '0';
        return sign ~ "0." ~ z ~ d;
    }
    string ex = to!string(e < 0 ? -e : e);
    while (ex.length < 2) ex = "0" ~ ex;
    return sign ~ d[0 .. 1] ~ (d.length > 1 ? "." ~ d[1 .. $] : "") ~ "E" ~ (e < 0 ? "-" : "+") ~ ex;
}

)CBD";
    }
    bool exceptions_ = false;
    static std::string exception_text() {
        std::string out = "// the library's exceptions: one class each, so that a catch tells them apart\n";
        for (const auto& [name, parent] : library_exceptions()) {
            if (name == "java.lang.Throwable" || name == "System.Exception") out += "class " + exception_class(name) + " : Exception {\n    this(string m = \"\") { super(m); }\n}\n";
            else out += "class " + exception_class(name) + " : " + exception_class(parent) + " {\n    this(string m = \"\") { super(m); }\n}\n";
        }
        return out + "\n";
    }
    static std::string helper_text() {
        return "// division as the source defines it: the smallest value over -1 is itself, and its remainder 0 (the processor traps)\n"
               "int cb_strhash(string s) { int h = 0; foreach (char c; s) h = 31 * h + c; return h; }\n"
               "T cb_div(T)(T a, T b) { return b == -1 ? cast(T)(-a) : a / b; }\n"
               "T cb_rem(T)(T a, T b) { return b == -1 ? 0 : a % b; }\n\n";
    }
    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }
    static std::string ident(const std::string& n) {
        static const std::set<std::string> words = {"abstract", "alias", "align", "asm", "assert", "auto", "body", "bool", "break", "byte", "case", "cast", "catch", "char", "class", "const", "continue",
                                                    "default", "delegate", "delete", "do", "double", "else", "enum", "export", "extern", "false", "final", "finally", "float", "for", "foreach",
                                                    "function", "goto", "if", "immutable", "import", "in", "inout", "int", "interface", "invariant", "is", "lazy", "long", "module", "new",
                                                    "nothrow", "null", "out", "override", "package", "pragma", "private", "protected", "public", "pure", "real", "ref", "return", "scope",
                                                    "shared", "short", "static", "struct", "super", "switch", "synchronized", "template", "this", "throw", "true", "try", "typeid", "typeof",
                                                    "ubyte", "uint", "ulong", "union", "unittest", "ushort", "version", "void", "while", "with", "string", "main", "writeln", "write", "to", "init", "length"};
        return words.contains(n) ? n + "_" : n;
    }
    static std::string field_name(const std::string& n) { return "f_" + n; }

    void gather(const ir::ClassDecl& c, const std::string& lang) {
        Cls k;
        k.decl = &c;
        k.qname = c.qname.value_or(c.name.value_or("X"));
        k.dname = sanitized(k.qname);
        k.lang = lang;
        k.kind = c.kind.value_or("class");
        if (k.kind == "record" && lang == "java") k.kind = "class";   // (a Java record's own members are all in the L2: components, accessors, toString, hashCode, equals)
        if (k.kind != "class" && k.kind != "struct" && k.kind != "interface" && !(k.kind == "enum" && (lang == "java" || lang == "csharp"))) decline("the " + k.kind + " " + k.qname + " has no D form here (enumerations, records and delegates are not written yet)");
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
            if (e != nullptr && classes_.contains(e->name)) {
                if (k.kind == "interface") k.ifaces.push_back(e->name);
                else k.base_q = e->name;
            } else if (e != nullptr && is_exception_name(e->name)) {
                k.exception = true;
                k.exc_base = exception_class(e->name);
                exceptions_ = true;
            } else if (k.kind == "enum") {   // (an enum is a final class of the program that starts with its constants made)
            } else if (e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object" && e->name != "System.ValueType" && e->name != "java.lang.Record") {
                decline("the class " + q + " extends the library class " + e->name);
            }
            for (const ir::TypeP& i : k.decl->implements) {
                const auto* ic = class_type_of(i);
                if (ic != nullptr && classes_.contains(ic->name)) k.ifaces.push_back(ic->name);
                else decline("the class " + q + " implements the library interface " + (ic ? ic->name : std::string("?")));
            }
        }
        for (auto& [q, k] : classes_)
            for (std::string b = k.base_q; !b.empty() && !k.exception; b = classes_.at(b).base_q)
                if (classes_.at(b).exception) k.exception = true;
    }
    const Cls* enum_of(const ir::TypeP& t) const {
        const auto* c = class_type_of(t);
        const Cls* k = c != nullptr ? find_class(c->name) : nullptr;
        return k != nullptr && k->kind == "enum" ? k : nullptr;
    }
    const Cls* find_class(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() ? nullptr : &it->second;
    }

    // a type argument of a functional interface: a boxed number is the number
    std::string boxed_ty(const ir::TypeP& t) {
        if (const auto* c = class_type_of(t)) {
            static const std::map<std::string, std::string> boxes = {{"java.lang.Integer", "int"}, {"java.lang.Long", "long"}, {"java.lang.Boolean", "bool"}, {"java.lang.Double", "double"},
                                                                     {"java.lang.Short", "short"}, {"java.lang.Byte", "byte"}, {"java.lang.Float", "float"}};
            if (const auto it = boxes.find(c->name); it != boxes.end()) return it->second;
        }
        return ty(t);
    }
    // the library's functional interfaces and delegates are D delegates
    std::optional<std::string> function_type(const ir::ClassType& c) {
        const std::string& n = c.name;
        std::vector<std::string> args;
        for (const ir::TypeP& a : c.args) args.push_back(boxed_ty(a));
        const auto join = [&](std::size_t from, std::size_t to) {
            std::string out;
            for (std::size_t i = from; i < to; ++i) out += (i > from ? ", " : "") + args[i];
            return out;
        };
        if (n == "java.lang.Runnable" || (n == "System.Action" && args.empty())) return std::string("void delegate()");
        if (n == "java.util.function.Function" && args.size() == 2) return args[1] + " delegate(" + args[0] + ")";
        if (n == "java.util.function.BiFunction" && args.size() == 3) return args[2] + " delegate(" + args[0] + ", " + args[1] + ")";
        if (n == "java.util.function.Supplier" && args.size() == 1) return args[0] + " delegate()";
        if (n == "java.util.function.Consumer" && args.size() == 1) return "void delegate(" + args[0] + ")";
        if (n == "java.util.function.Predicate" && args.size() == 1) return "bool delegate(" + args[0] + ")";
        if (n == "System.Func" && !args.empty()) return args.back() + " delegate(" + join(0, args.size() - 1) + ")";
        if (n == "System.Action" && !args.empty()) return "void delegate(" + join(0, args.size()) + ")";
        return std::nullopt;
    }
    std::string ty(const ir::TypeP& t) {
        if (!t) decline("a value of no type");
        if (const auto* p = prim_of(t)) {
            if (p->prim == ir::Prim::U16 && (p->encoding || lang_ == "java")) return "wchar";
            switch (p->prim) {
                case ir::Prim::Bool: return "bool";
                case ir::Prim::I8: return "byte";
                case ir::Prim::I16: return "short";
                case ir::Prim::I32: return "int";
                case ir::Prim::I64: return "long";
                case ir::Prim::U8: return "ubyte";
                case ir::Prim::U16: return "ushort";
                case ir::Prim::U32: return "uint";
                case ir::Prim::U64: return "ulong";
                case ir::Prim::F32: return "float";
                case ir::Prim::F64: return "double";
                default: decline("the type " + ir::to_text(*t) + " has no D form");
            }
        }
        if (std::holds_alternative<ir::VoidType>(t->body)) return "void";
        if (is_string(t)) return "string";
        if (const auto* c = class_type_of(t)) {
            if (const auto fn = function_type(*c)) return *fn;
            if (!c->args.empty()) decline("the generic type " + c->name);
            if (is_exception_name(c->name)) {
                exceptions_ = true;
                return exception_class(c->name);
            }
            if (c->name == "java.lang.Object" || c->name == "System.Object") return "Object";
            if (const Cls* k = find_class(c->name)) return k->dname;
            decline("the library type " + c->name + " has no D form here (" + where_ + ")");
        }
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body)) {
            if (arr->rank != 1 || arr->count) decline("a multi-dimensional or fixed-size array (" + where_ + ")");
            return ty(arr->elem) + "[]";
        }
        decline("the type " + ir::to_text(*t) + " has no D form");
    }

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
                    else out += std::format("\\x{:02x}", c);
            }
        }
        return out + "\"";
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no D form yet (" + where_ + ")"); }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (std::holds_alternative<std::monostate>(l.value)) return {"null", kAtom};
        if (const auto* b = std::get_if<bool>(&l.value)) return {*b ? "true" : "false", kAtom};
        const auto* p = prim_of(n->type);
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            std::string suffix;
            if (p != nullptr) {
                if (p->prim == ir::Prim::I64) suffix = "L";
                if (p->prim == ir::Prim::U32) suffix = "u";
                if (p->prim == ir::Prim::U64) suffix = "UL";
                if (p->prim == ir::Prim::F32) suffix = ".0f";
                if (p->prim == ir::Prim::F64) suffix = ".0";
                if (p->prim == ir::Prim::U16 && (p->encoding || lang_ == "java")) {
                    if (*i >= 0x20 && *i < 0x7f && *i != 39 && *i != 92) return {std::string("'") + static_cast<char>(*i) + "'", kAtom};
                    return {"cast(wchar) " + std::to_string(*i), kUnary};
                }
            }
            if (*i == std::numeric_limits<std::int64_t>::min()) return {"long.min", kAtom};
            if (*i == -2147483647 - 1 && (p == nullptr || p->prim == ir::Prim::I32)) return {"int.min", kAtom};
            return {std::to_string(*i) + suffix, *i < 0 ? kUnary : kAtom};
        }
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return {std::to_string(*u) + "UL", kAtom};
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (std::isnan(*d) || std::isinf(*d)) decline("a floating-point NaN or infinity (" + where_ + ")");
            std::string s = std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            return {s + (p != nullptr && p->prim == ir::Prim::F32 ? "f" : ""), *d < 0 ? kUnary : kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) {
            if (p != nullptr && p->prim == ir::Prim::U16) {   // (a character written as text: one ASCII character)
                if (s->size() == 1 && static_cast<unsigned char>((*s)[0]) < 0x80) {
                    const int ch = static_cast<unsigned char>((*s)[0]);
                    if (ch >= 0x20 && ch < 0x7f && ch != 39 && ch != 92) return {std::string("'") + static_cast<char>(ch) + "'", kAtom};
                    return {"cast(wchar) " + std::to_string(ch), kUnary};
                }
                decline("a character literal (" + where_ + ")");
            }
            return {string_literal(*s), kAtom};
        }
        decline("a literal of a kind with no D form");
    }
    Ex expr_of(ir::Node*, const ir::Paren& p) { return {"(" + expr(p.x).code + ")", kAtom}; }
    Ex expr_of(ir::Node*, const ir::This&) { return {"this", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Super&) { return {"super", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) return {ident(n.sym->name), kAtom};
        if (n.sym->kind == ir::SymKind::Field) return {"this." + field_name(n.sym->name), kPost};
        if (n.sym->kind == ir::SymKind::EnumConst) {
            const Cls* k = find_class(n.sym->owner.value_or(""));
            if (k != nullptr) return {k->dname + "." + field_name(n.sym->name), kPost};
        }
        decline("the name " + n.sym->name + " has no D form (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Select& s) {
        const std::string owner = s.sym->owner.value_or("");
        if (owner == "System.String" && s.sym->name == "Length") return {"cast(int) " + expr(s.obj).at(kPost) + ".length", kUnary};
        if ((owner == "System.Exception" || owner == "java.lang.Throwable") && s.sym->name == "Message") return {expr(s.obj).at(kPost) + ".msg", kPost};
        static const std::map<std::pair<std::string, std::string>, std::string> constants = {
            {{"java.lang.Integer", "MAX_VALUE"}, "int.max"}, {{"java.lang.Integer", "MIN_VALUE"}, "int.min"}, {{"java.lang.Long", "MAX_VALUE"}, "long.max"},
            {{"java.lang.Long", "MIN_VALUE"}, "long.min"}, {{"java.lang.Short", "MAX_VALUE"}, "short.max"}, {{"java.lang.Short", "MIN_VALUE"}, "short.min"},
            {{"java.lang.Byte", "MAX_VALUE"}, "byte.max"}, {{"java.lang.Byte", "MIN_VALUE"}, "byte.min"}, {{"System.Int32", "MaxValue"}, "int.max"},
            {{"System.Int32", "MinValue"}, "int.min"}, {{"System.Int64", "MaxValue"}, "long.max"}, {{"System.Int64", "MinValue"}, "long.min"},
            {{"System.UInt32", "MaxValue"}, "uint.max"}, {{"System.UInt64", "MaxValue"}, "ulong.max"}, {{"System.Byte", "MaxValue"}, "ubyte.max"}};
        if (const auto it = constants.find({owner, s.sym->name}); it != constants.end()) return {it->second, kPost};
        if (s.sym->is_static || ir::is<ir::TypeName>(s.obj)) {
            const Cls* k = find_class(owner);
            if (k == nullptr) decline("the library member " + owner + "." + s.sym->name + " has no D form here (" + where_ + ")");
            return {k->dname + "." + field_name(s.sym->name), kPost};
        }
        return {expr(s.obj).at(kPost) + "." + field_name(s.sym->name), kPost};
    }
    Ex expr_of(ir::Node*, const ir::Length& l) { return {"cast(int) " + expr(l.arr).at(kPost) + ".length", kUnary}; }
    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* one = std::get_if<ir::Node*>(&i.index);
        if (one == nullptr || i.sym) decline("an index of a kind D has no form for (" + where_ + ")");
        if (is_string(i.arr->type)) decline("a character of a string (" + where_ + ")");
        return {expr(i.arr).at(kPost) + "[" + expr(*one).code + "]", kPost};
    }
    Ex expr_of(ir::Node*, const ir::NewArray& na) {
        if (na.dims.size() > 1) decline("an array of several dimensions (" + where_ + ")");
        if (!na.init.empty() || na.dims.empty()) {
            std::string items;
            for (std::size_t k = 0; k < na.init.size(); ++k) items += (k ? ", " : "") + expr(na.init[k]).at(kAssign);
            if (na.init.empty()) return {"new " + ty(na.elem) + "[0]", kAtom};
            return {"[" + items + "]", kAtom};
        }
        return {"new " + ty(na.elem) + "[](" + expr(na.dims[0]).code + ")", kAtom};
    }
    Ex expr_of(ir::Node* n, const ir::Concat&) { return text_of(n); }
    Ex expr_of(ir::Node* n, const ir::Lambda& l) {
        if (const auto* lc = class_type_of(n->type); lc == nullptr || !function_type(*lc)) decline("a lambda for a type that is not a delegate (" + where_ + ")");
        std::string params;
        for (std::size_t i = 0; i < l.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(l.params[i]);
            if (p == nullptr) decline("a lambda parameter of a kind with no form here (" + where_ + ")");
            params += (i ? ", " : "") + boxed_ty(p->type ? p->type : p->sym->type) + " " + ident(p->sym->name);
        }
        const auto* fc = class_type_of(n->type);
        const bool void_result = fc != nullptr && (fc->name == "java.lang.Runnable" || fc->name == "java.util.function.Consumer" || fc->name == "System.Action");
        std::string body;
        if (const auto* b = ir::get<ir::Block>(l.body)) {
            const std::size_t at = out_.size();
            const int saved = depth_;
            depth_ = 0;
            for (ir::Node* x : b->stmts) stmt(x);
            depth_ = saved;
            body = out_.substr(at);
            out_.erase(at);
            std::replace(body.begin(), body.end(), '\n', ' ');
        } else if (void_result || is_void(l.body->type)) {
            body = expr(l.body).code + ";";
        } else {
            body = "return " + expr(l.body).code + ";";
        }
        return {"(" + params + ") { " + body + " }", kAtom};
    }
    Ex expr_of(ir::Node*, const ir::MethodRef& m) {
        if (!m.sym || m.mode.value_or("invoke") != "invoke") decline("a method reference of that kind (" + where_ + ")");
        const Cls* k = find_class(m.sym->owner.value_or(""));
        if (k == nullptr) decline("a method reference to a library method (" + where_ + ")");
        if (m.sym->is_static) {
            std::string params, args;
            for (std::size_t i = 0; i < m.sym->params.size(); ++i) {
                params += (i ? ", " : "") + boxed_ty(m.sym->params[i]) + " a" + std::to_string(i);
                args += (i ? ", " : "") + std::string("a") + std::to_string(i);
            }
            return {"(" + params + ") { return " + k->dname + "." + ident(m.sym->name) + "(" + args + "); }", kAtom};
        }
        if (m.target == nullptr) decline("a method reference with no receiver (" + where_ + ")");
        return {"&" + expr(m.target).at(kPost) + "." + ident(m.sym->name), kUnary};
    }
    Ex expr_of(ir::Node*, const ir::Unary& u) {
        const Ex x = expr(u.x);
        if (u.op == "++" || u.op == "--") return u.postfix ? Ex{x.at(kPost) + u.op, kPost} : Ex{u.op + x.at(kUnary), kUnary};
        if (u.op == "!" || u.op == "~" || u.op == "-" || u.op == "+") return {u.op + x.at(kUnary), kUnary};
        decline("the unary operator " + u.op + " (" + where_ + ")");
    }
    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + where_ + ")");
        if (is_string(n->type) && b.op == "+") return {text_of(b.left).at(kAdd) + " ~ " + text_of(b.right).at(kAdd + 1), kAdd};
        static const std::map<std::string, int> level = {{"*", kMul}, {"/", kMul}, {"%", kMul}, {"+", kAdd}, {"-", kAdd}, {"<<", kShift}, {">>", kShift}, {">>>", kShift}, {"<", kRel}, {"<=", kRel},
                                                         {">", kRel}, {">=", kRel}, {"==", kEq}, {"!=", kEq}, {"&", kBitAnd}, {"^", kXor}, {"|", kBitOr}, {"&&", kAnd}, {"||", kOr}};
        const auto it = level.find(b.op);
        if (it == level.end()) decline("the operator " + b.op + " (" + where_ + ")");
        const bool refs = (b.op == "==" || b.op == "!=") && !is_string(b.left->type) && prim_of(b.left->type) == nullptr && prim_of(b.right->type) == nullptr;
        const std::string op = refs ? (b.op == "==" ? "is" : "!is") : b.op;
        if ((b.op == "/" || b.op == "%") && prim_of(n->type) != nullptr && !is_unsigned_prim(prim_of(n->type)->prim) && prim_of(n->type)->prim != ir::Prim::F32 && prim_of(n->type)->prim != ir::Prim::F64) {
            const auto* d = ir::get<ir::Lit>(b.right);
            const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
            if (v == nullptr || *v == -1 || *v == 0) {   // (the x86 trap on MIN / -1: Java and C# define it)
                helpers_ = true;
                return {std::string(b.op == "/" ? "cb_div(" : "cb_rem(") + expr(b.left).code + ", " + expr(b.right).code + ")", kAtom};
            }
        }
        if (it->second == kShift) {   // (Java and C# take the count modulo the width; D rejects a constant count that is too big)
            const auto* lp = prim_of(b.left->type);
            const int mask = lp != nullptr && (lp->prim == ir::Prim::I64 || lp->prim == ir::Prim::U64) ? 63 : 31;
            std::string count;
            if (const auto* l = ir::get<ir::Lit>(b.right); l != nullptr && std::holds_alternative<std::int64_t>(l->value)) count = std::to_string(std::get<std::int64_t>(l->value) & mask);
            else count = "(" + expr(b.right).at(kBitAnd) + " & " + std::to_string(mask) + ")";
            return {expr(b.left).at(kShift) + " " + op + " " + count, kShift};
        }
        return {expr(b.left).at(it->second) + " " + op + " " + expr(b.right).at(it->second + 1), it->second};
    }
    // The name a method is written under: a C# method that hides its base's (`new`) is renamed, D would call that overriding a final function.
    std::string mname(const std::string& owner, const std::string& name) const {
        const Cls* k = find_class(owner);
        if (k != nullptr && k->lang == "csharp")
            for (const ir::Node* m : k->decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md != nullptr && md->kind != "ctor" && md->name.value_or("") == name && has_mod(md->mods, "new") && overrides(*k, name, md->params.size())) return ident(name) + "_" + k->dname;
            }
        return ident(name);
    }
    Ex expr_of(ir::Node*, const ir::Cond& c) { return {expr(c.cond).at(kOr) + " ? " + expr(c.then).at(kCond) + " : " + expr(c.orelse).at(kCond), kCond}; }
    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        if (c.implicit || (n->type && c.x->type && *n->type == *c.x->type)) return expr(c.x);
        if (enum_of(c.x->type) != nullptr && prim_of(n->type) != nullptr) return {"cast(" + ty(n->type) + ")" + expr(c.x).at(kPost) + ".cb_ordinal", kUnary};   // (C#: the number of the constant)
        if (prim_of(n->type) == nullptr && class_type_of(n->type) == nullptr) decline("a conversion D has no form for (" + where_ + ")");
        return {"cast(" + ty(n->type) + ")" + expr(c.x).at(kUnary), kUnary};
    }
    Ex expr_of(ir::Node*, const ir::InstanceOf& i) {
        if (i.binding != nullptr) decline("a type test with a pattern variable (" + where_ + ")");
        const auto* c = class_type_of(i.test);
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("a type test against a library type (" + where_ + ")");
        return {"(cast(" + k->dname + ") " + expr(i.x).at(kUnary) + ") !is null", kRel};
    }
    Ex expr_of(ir::Node*, const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        const std::string op = a.op ? *a.op : "";
        if (is_string(a.target->type) && op == "+") return {expr(a.target).at(kUnary) + " ~= " + text_of(a.value).at(kAssign), kAssign};
        return {expr(a.target).at(kUnary) + " " + op + "= " + expr(a.value).at(kAssign), kAssign};
    }
    Ex expr_of(ir::Node* n, const ir::New& nw) {
        if (nw.body != nullptr) decline("an anonymous class (" + where_ + ")");
        const auto* c = class_type_of(n->type);
        if (c != nullptr && is_exception_name(c->name)) return {"new " + exception_class(c->name) + "(" + (nw.args.empty() ? std::string("\"\"") : text_of(nw.args[0]).code) + ")", kAtom};
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("new of a library class (" + where_ + ")");
        if (k->kind == "struct") {
            if (!nw.args.empty()) return {k->dname + args_text(nw.args), kPost};
            return {k->dname + ".init", kPost};
        }
        return {"new " + k->dname + args_text(nw.args), kAtom};
    }
    std::string args_text(const std::vector<ir::Node*>& args) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + expr(args[i]).at(kAssign);
        return "(" + out + ")";
    }

    // a value as a D string
    Ex text_of(ir::Node* n) {
        if (const auto* p = ir::get<ir::Paren>(n)) return text_of(p->x);
        if (const auto* c = ir::get<ir::Concat>(n)) {
            std::string out;
            for (std::size_t i = 0; i < c->parts.size(); ++i) out += (i ? " ~ " : "") + text_of(c->parts[i]).at(kAdd + 1);
            return {out.empty() ? "\"\"" : out, kAdd};
        }
        if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && b->op == "+" && is_string(n->type)) return {text_of(b->left).at(kAdd) + " ~ " + text_of(b->right).at(kAdd + 1), kAdd};
        const Ex e = expr(n);
        if (is_string(n->type)) return e;
        if (const Cls* en = enum_of(n->type)) {
            if (declares(*en, "toString")) decline("an enumeration with its own toString (" + where_ + ")");
            return {e.at(kPost) + ".cb_name", kPost};
        }
        const auto* p = prim_of(n->type);
        if (p == nullptr)
            if (const auto* bc = class_type_of(n->type); bc != nullptr && (bc->name == "java.lang.Integer" || bc->name == "java.lang.Long" || bc->name == "java.lang.Short" || bc->name == "java.lang.Byte")) return {"to!string(" + e.code + ")", kAtom};   // (a boxed number is the number)
        if (p == nullptr) {   // an object of the program: its toString (the class's own, or one it inherits)
            const auto* oc = class_type_of(n->type);
            const Cls* ok = oc != nullptr ? find_class(oc->name) : nullptr;
            if (ok != nullptr && ok->kind == "class" && has_to_string(*ok)) return {e.at(kPost) + ".toString()", kPost};
            decline("a value of that type in text (" + where_ + ")");
        }
        if (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64) {   // (Java's Double.toString and C#'s differ from D's: the helper writes the source's own)
            floats_ = true;
            return {std::string(lang_ == "csharp" ? "cb_cfloat(" : "cb_jfloat(") + e.code + ")", kAtom};
        }
        if (p->prim == ir::Prim::U16 && (p->encoding || lang_ == "java")) return {"to!string(" + e.code + ")", kAtom};
        if (p->prim == ir::Prim::Bool) return {"(" + e.at(kOr) + (lang_ == "csharp" ? " ? \"True\" : \"False\")" : " ? \"true\" : \"false\")"), kAtom};
        return {"to!string(" + e.code + ")", kAtom};
    }

    Ex expr_of(ir::Node*, const ir::Call& c) {
        if (!c.sym) decline("a call with no symbol");
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if ((owner == "java.io.PrintStream" && (name == "println" || name == "print")) || (owner == "System.Console" && (name == "WriteLine" || name == "Write"))) {
            if (c.args.size() > 1) decline("a formatted write (" + where_ + ")");
            const bool nl = name == "println" || name == "WriteLine";
            return {std::string(nl ? "writeln(" : "write(") + (c.args.empty() ? std::string() : text_of(c.args[0]).code) + ")", kAtom};
        }
        if ((owner == "java.lang.String" || owner == "System.String") && c.target != nullptr) {
            const std::string o = expr(c.target).at(kPost);
            if (name == "length") return {"cast(int) " + o + ".length", kUnary};
            if (name == "charAt" || name == "get_Chars") return {"cast(wchar) " + o + "[" + expr(c.args.at(0)).code + "]", kUnary};
            if (name == "isEmpty") return {"(" + o + ".length == 0)", kAtom};
            if (name == "trim" || name == "Trim") return {"strip(" + o + ")", kAtom};
            if (name == "toUpperCase" || name == "ToUpper") return {"toUpper(" + o + ")", kAtom};
            if (name == "toLowerCase" || name == "ToLower") return {"toLower(" + o + ")", kAtom};
            if (name == "equals" || name == "Equals") return {"(" + o + " == " + expr(c.args.at(0)).at(kRel + 1) + ")", kAtom};
            if ((name == "substring" || name == "Substring") && c.args.size() == 1) return {o + "[" + expr(c.args[0]).code + " .. $]", kPost};
            if (name == "substring" && c.args.size() == 2) return {o + "[" + expr(c.args[0]).code + " .. " + expr(c.args[1]).code + "]", kPost};
            if (name == "Substring" && c.args.size() == 2) return {o + "[" + expr(c.args[0]).code + " .. " + expr(c.args[0]).at(kAdd) + " + " + expr(c.args[1]).at(kAdd + 1) + "]", kPost};
        }
        if (owner == "java.lang.Integer" && name == "hashCode" && c.args.size() == 1) return {expr(c.args[0]).code, kAtom};
        if ((owner == "java.lang.Long" && name == "hashCode") && c.args.size() == 1) return {"cast(int) (" + expr(c.args[0]).at(kXor) + " ^ (" + expr(c.args[0]).at(kShift) + " >>> 32))", kAtom};
        if (owner == "java.lang.Boolean" && name == "hashCode" && c.args.size() == 1) return {"(" + expr(c.args[0]).at(kOr) + " ? 1231 : 1237)", kAtom};
        if (owner == "java.util.Objects" && c.args.size() == 1 && name == "hashCode") {
            const ir::TypeP t = c.args[0]->type;
            if (is_string(t)) {
                helpers_ = true;
                return {"cb_strhash(" + expr(c.args[0]).code + ")", kAtom};
            }
            const auto* oc = class_type_of(t);
            const Cls* ok = oc != nullptr ? find_class(oc->name) : nullptr;
            if (ok != nullptr) return {"(" + expr(c.args[0]).at(kPost) + " is null ? 0 : " + expr(c.args[0]).at(kPost) + ".hashCode())", kAtom};
            if (prim_of(t) != nullptr && prim_of(t)->prim == ir::Prim::I32) return {expr(c.args[0]).code, kAtom};
        }
        if (owner == "java.util.Objects" && c.args.size() == 2 && name == "equals") {
            const ir::TypeP t = c.args[0]->type;
            const auto* oc = class_type_of(t);
            const Cls* ok = oc != nullptr ? find_class(oc->name) : nullptr;
            if (is_string(t) || prim_of(t) != nullptr) return {"(" + expr(c.args[0]).at(kEq) + " == " + expr(c.args[1]).at(kEq + 1) + ")", kAtom};
            if (ok != nullptr && declares(*ok, "equals", 1)) return {"(" + expr(c.args[0]).at(kPost) + " is null ? " + expr(c.args[1]).at(kRel + 1) + " is null : " + expr(c.args[0]).at(kPost) + ".equals(" + expr(c.args[1]).code + "))", kAtom};
        }
        if (c.target != nullptr && !ir::is<ir::TypeName>(c.target) && ((owner.starts_with("java.util.function.") && (name == "apply" || name == "get" || name == "accept" || name == "test")) ||
                                                                      (owner == "java.lang.Runnable" && name == "run") || ((owner == "System.Func" || owner == "System.Action") && name == "Invoke")))
            return {expr(c.target).at(kPost) + args_text(c.args), kPost};   // (a call of a delegate)
        if ((owner == "java.lang.Throwable" && name == "getMessage") || (owner == "System.Exception" && name == "get_Message")) return {expr(c.target).at(kPost) + ".msg", kPost};
        if ((owner == "java.lang.Math" || owner == "System.Math") && (name == "abs" || name == "Abs") && prim_of(c.args.at(0)->type) != nullptr && prim_of(c.args[0]->type)->prim != ir::Prim::F32 &&
            prim_of(c.args[0]->type)->prim != ir::Prim::F64)
            return {"(" + expr(c.args[0]).at(kPost) + " < 0 ? -" + expr(c.args[0]).at(kUnary) + " : " + expr(c.args[0]).at(kCond) + ")", kAtom};
        if (const Cls* en = c.target != nullptr && !ir::is<ir::TypeName>(c.target) ? enum_of(c.target->type) : nullptr; en != nullptr && c.args.empty() && (name == "ordinal" || name == "name" || name == "toString") && !declares(*en, name))
            return {expr(c.target).at(kPost) + (name == "ordinal" ? ".cb_ordinal" : ".cb_name"), kPost};
        const Cls* ok = find_class(owner);
        if (ok != nullptr && ok->kind == "enum" && c.sym->is_static && c.args.empty() && name == "values") return {ok->dname + ".cb_values", kPost};
        if (owner == "System.Enum" && name == "GetValues" && c.args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(c.args[0]); cl != nullptr && class_type_of(cl->of) != nullptr && find_class(class_type_of(cl->of)->name) != nullptr && find_class(class_type_of(cl->of)->name)->kind == "enum")
                return {find_class(class_type_of(cl->of)->name)->dname + ".cb_values", kPost};
        if (ok == nullptr) decline("the library member " + owner + "." + name + " has no D form here (" + where_ + ")");
        if (c.sym->varargs) decline("a method with a variable number of arguments (" + where_ + ")");
        const std::string args = args_text(c.args);
        if (ir::is<ir::Super>(c.target)) return {"super." + mname(owner, name) + args, kPost};
        if (c.target == nullptr) return {(c.sym->is_static ? ok->dname + "." : std::string("this.")) + mname(owner, name) + args, kPost};
        if (ir::is<ir::TypeName>(c.target)) return {ok->dname + "." + mname(owner, name) + args, kPost};
        return {expr(c.target).at(kPost) + "." + mname(owner, name) + args, kPost};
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
    bool has_to_string(const Cls& k) const {
        for (const Cls* c = &k;; c = &classes_.at(c->base_q)) {
            if (declares(*c, "toString")) return true;
            if (c->base_q.empty()) return false;
        }
    }
    bool declares(const Cls& k, const std::string& name) const {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.empty()) return true;
        }
        return false;
    }

    // ---- statements
    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no D form yet (" + where_ + ")"); }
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
    void stmt_of(ir::Node*, const ir::Comment& c) {
        if (c.text && c.text->find('\n') == std::string::npos) line("// " + *c.text);
    }
    void stmt_of(ir::Node*, const ir::Local& l) {
        line(ty(l.type ? l.type : l.sym->type) + " " + ident(l.sym->name) + (l.init != nullptr ? " = " + expr(l.init).at(kAssign) : "") + ";");
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) { line(expr(e.expr).code + ";"); }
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
    std::string loop_label_;   // the label of the loop about to be written (a labelled break or continue names it)
    void stmt_of(ir::Node*, const ir::For& f) {
        if (!loop_label_.empty()) {   // (a labelled loop: D's own `label: for (...)`, the one declaration inside it)
            const std::string lab = loop_label_;
            loop_label_.clear();
            if (f.init.size() > 1) decline("a labelled loop with several initialisers (" + where_ + ")");
            std::string init;
            if (f.init.size() == 1) {
                const auto* l = ir::get<ir::Local>(f.init[0]);
                init = l != nullptr ? ty(l->type ? l->type : l->sym->type) + " " + ident(l->sym->name) + (l->init != nullptr ? " = " + expr(l->init).at(kAssign) : "") : expr(f.init[0]).code;
            }
            std::string update;
            for (std::size_t k = 0; k < f.update.size(); ++k) update += (k ? ", " : "") + expr(f.update[k]).code;
            line(lab + ": for (" + init + "; " + (f.cond ? expr(f.cond).code : std::string()) + "; " + update + ") {");
            braced(f.body);
            line("}");
            return;
        }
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
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* v = ir::get<ir::Local>(f.var);
        if (v == nullptr) decline("a for-each over something that is not a variable (" + where_ + ")");
        line("foreach (" + ty(v->type ? v->type : v->sym->type) + " " + ident(v->sym->name) + "; " + expr(f.iterable).code + ") {");
        ++depth_;
        stmt(f.body);
        --depth_;
        line("}");
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.value != nullptr) decline("a break with a value (" + where_ + ")");
        line(b.label ? "break " + ident(*b.label) + ";" : "break;");
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        line(c.label ? "continue " + ident(*c.label) + ";" : "continue;");
    }
    void stmt_of(ir::Node*, const ir::Return& r) { line(r.expr ? "return " + expr(r.expr).code + ";" : "return;"); }
    void stmt_of(ir::Node*, const ir::Throw& t) { line(t.expr ? "throw " + expr(t.expr).code + ";" : "throw;"); }
    void stmt_of(ir::Node*, const ir::Goto& g) { line("goto " + ident(g.label.value_or("L")) + ";"); }
    void stmt_of(ir::Node*, const ir::Labeled& l) {
        const std::string lab = ident(l.label.value_or("L"));
        const ir::Node* one = std::holds_alternative<ir::Node*>(l.body) ? std::get<ir::Node*>(l.body) : nullptr;
        if (one != nullptr && (ir::is<ir::For>(one) || ir::is<ir::While>(one) || ir::is<ir::DoWhile>(one))) {
            if (ir::is<ir::For>(one)) loop_label_ = lab;
            else line(lab + ":");
            suite(l.body);
            loop_label_.clear();
            return;
        }
        const std::size_t at = out_.size();
        line(lab + ":");
        suite(l.body);
        const std::size_t end = out_.size();
        if (out_.find("break " + lab + ";", at) != std::string::npos) {   // (a labelled block that is left with a break: a loop that runs once)
            const std::string body = out_.substr(at, end - at);
            out_.erase(at);
            line(lab + ": do {");
            out_ += body.substr(body.find('\n') + 1);
            line("} while (false);");
        }
    }
    void stmt_of(ir::Node*, const ir::Try& t) {
        if (!t.resources.empty() || t.fault_body != nullptr) decline("a try with resources or a fault block (" + where_ + ")");
        line("try {");
        ++depth_;
        stmt(t.body);
        --depth_;
        for (const ir::Node* cn : t.catches) {
            const auto* ca = ir::get<ir::Catch>(cn);
            if (ca->filter != nullptr) decline("a catch with a filter (" + where_ + ")");
            for (const ir::TypeP& type : ca->types) {
                line("} catch (" + ty(type) + " " + (ca->sym ? ident(ca->sym->name) : "ex_") + ") {");
                ++depth_;
                stmt(ca->body);
                --depth_;
            }
        }
        if (t.finally_body != nullptr) {
            line("} finally {");
            ++depth_;
            stmt(t.finally_body);
            --depth_;
        }
        line("}");
    }
    static bool ends(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s) || ir::is<ir::Throw>(s) || ir::is<ir::Break>(s) || ir::is<ir::Goto>(s) || ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return !b->stmts.empty() && ends(b->stmts.back());
        return false;
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        if (sw.lifted) decline("a switch over a nullable (" + where_ + ")");
        const Cls* en = enum_of(sw.expr->type);
        line("switch (" + (en != nullptr ? expr(sw.expr).at(kPost) + ".cb_ordinal" : expr(sw.expr).code) + ") {");
        std::vector<std::string> labels;
        bool pending_default = false, has_default = false;
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            for (ir::Node* l : c->labels) labels.push_back(en != nullptr ? std::to_string(enum_ordinal(*en, l)) : expr(l).code);
            for (const auto& [lo, hi] : c->ranges) labels.push_back(std::to_string(lo) + ": .. case " + std::to_string(hi));
            if (c->is_default) pending_default = true;
            if (c->body.empty()) continue;
            if (pending_default) {
                if (!labels.empty()) decline("a default shared with other cases (" + where_ + ")");
                line("default:");
                has_default = true;
            } else {
                line("case " + text::join(labels, ", ") + ":");
            }
            ++depth_;
            for (ir::Node* x : c->body) stmt(x);
            if (!ends(c->body.back())) {   // (a case that falls through: D says so, and `goto case;` skips a default that comes next)
                bool next_default = false;
                for (std::size_t cj = ci + 1; cj < sw.cases.size(); ++cj) {
                    const auto* nc = ir::get<ir::Case>(sw.cases[cj]);
                    next_default = next_default || nc->is_default;
                    if (!nc->body.empty()) break;
                }
                line(ci + 1 != sw.cases.size() ? (next_default ? "goto default;" : "goto case;") : "break;");
            }
            --depth_;
            labels.clear();
            pending_default = false;
        }
        if (!has_default) line("default: break;");
        line("}");
    }

    // ---- declarations
    bool overrides(const Cls& k, const std::string& name, std::size_t arity) const {
        for (std::string b = k.base_q; !b.empty();) {
            const Cls& base = classes_.at(b);
            for (const ir::Node* m : base.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md != nullptr && md->kind != "ctor" && md->name.value_or("") == name && md->params.size() == arity) return true;
            }
            std::set<std::string> ifs;
            all_ifaces(b, ifs);
            for (const std::string& iq : ifs)
                for (const ir::Node* m : classes_.at(iq).decl->members) {
                    const auto* md = ir::get<ir::MethodDecl>(m);
                    if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.size() == arity && !body_stmts(*md).empty() && !(md->sym && md->sym->is_static)) return true;
                }
            b = base.base_q;
        }
        return false;
    }
    std::string params_text(const ir::MethodDecl& md) {
        std::string out;
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            out += (i ? ", " : "") + std::string(by_ref ? "ref " : "") + ty(p->type ? p->type : p->sym->type) + " " + ident(p->sym->name);
        }
        return "(" + out + ")";
    }
    std::vector<ir::Node*> body_stmts(const ir::MethodDecl& md) const {
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one == nullptr) return {};
            if (const auto* b = ir::get<ir::Block>(*one)) return b->stmts;
            return {*one};
        }
        return std::get<std::vector<ir::Node*>>(md.body);
    }

    void class_decl(const Cls& k) {
        const ir::ClassDecl& c = *k.decl;
        std::string head;
        if (k.kind == "struct") head = "struct " + k.dname;
        else if (k.kind == "interface") {
            head = "interface " + k.dname;
            if (!k.ifaces.empty()) {
                head += " : ";
                for (std::size_t i = 0; i < k.ifaces.size(); ++i) head += (i ? ", " : "") + classes_.at(k.ifaces[i]).dname;
            }
        } else {
            head = std::string(has_mod(c.mods, "abstract") ? "abstract " : k.kind == "enum" ? "final " : "") + "class " + k.dname;
            std::vector<std::string> supers;
            if (!k.base_q.empty()) supers.push_back(classes_.at(k.base_q).dname);
            else if (k.exception) supers.push_back(k.exc_base.empty() ? "Cb_Exception" : k.exc_base);
            for (const std::string& i : k.ifaces) supers.push_back(classes_.at(i).dname);
            if (!supers.empty()) head += " : " + text::join(supers, ", ");
        }
        line(head + " {");
        ++depth_;
        for (const ir::Node* m : c.members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                where_ = k.qname + "." + f->sym->name;
                const ir::TypeP type = f->type ? f->type : f->sym->type;
                // (a static whose initialiser is not a constant is set when the class starts: D would read it at compile time)
                const bool late = f->sym->is_static && f->init != nullptr && !ir::is<ir::Lit>(f->init);
                line(std::string(f->sym->is_static ? "static " : "") + ty(type) + " " + field_name(f->sym->name) + (f->init != nullptr && !late ? " = " + expr(f->init).at(kAssign) : f->init == nullptr ? default_value(type) : "") + ";");
                if (late) line("static this() { " + field_name(f->sym->name) + " = " + expr(f->init).at(kAssign) + "; }");
            } else if (const auto* ec = ir::get<ir::EnumConst>(m); ec != nullptr && k.kind == "enum") {
                if (ec->body != nullptr) decline("an enumeration constant with a body of its own (" + k.qname + ")");
            } else if (ir::is<ir::Property>(m) || ir::is<ir::EnumConst>(m)) {
                decline("a property or enumeration constant (" + k.qname + ")");
            }
        }
        if (k.kind == "enum") {   // the constants, their names and ordinals, and `values()`, made when the program starts
            std::vector<std::string> made;
            std::string all;
            std::size_t n = 0;
            for (const ir::Node* m : c.members)
                if (const auto* ec = ir::get<ir::EnumConst>(m)) {
                    const std::string f = field_name(ec->sym->name);
                    line("static " + k.dname + " " + f + ";");
                    made.push_back("    " + f + " = new " + k.dname + args_text(ec->args) + "; " + f + ".cb_name = \"" + ec->sym->name + "\"; " + f + ".cb_ordinal = " + std::to_string(ec->value.value_or(static_cast<std::int64_t>(n))) + ";");
                    all += (n ? ", " : "") + f;
                    ++n;
                }
            line("string cb_name;");
            line("int cb_ordinal;");
            line("static " + k.dname + "[] cb_values;");
            line("static this() {");
            for (const std::string& m : made) line(m);
            line("    cb_values = [" + all + "];");
            line("}");
        }
        for (const ir::Node* m : c.members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr) continue;
            const std::string kind = md->kind.value_or("method");
            const std::string name = md->name.value_or("");
            where_ = k.qname + "." + name;
            if (kind == "init" || kind == "get" || kind == "set") continue;
            if (!md->tparams.empty() || !md->typeparams.empty() || (md->sym && md->sym->varargs)) decline("a generic or variable-argument method (" + where_ + ")");
            if (has_mod(md->mods, "operator") || has_mod(md->mods, "iterator") || has_mod(md->mods, "async")) decline("an operator, iterator or async method (" + where_ + ")");
            std::vector<ir::Node*> stmts = body_stmts(*md);
            if (kind == "static_init") {
                line("static this() {");
                braced_stmts(stmts);
                line("}");
                continue;
            }
            if (kind == "ctor") {
                if (k.kind == "struct" && md->params.empty()) continue;
                if (k.kind == "interface") continue;
                std::size_t from = 0;
                std::string first;
                if (!stmts.empty())
                    if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                        from = 1;
                        const bool chained = cc->kind.value_or("").starts_with("this");
                        const bool root = k.base_q.empty() && !k.exception;
                        if (chained) first = "this" + args_text(cc->args) + ";";
                        else if (!root) first = "super" + args_text(cc->args) + ";";
                    }
                line("this" + params_text(*md) + " {");
                ++depth_;
                if (!first.empty()) line(first);
                for (std::size_t i = from; i < stmts.size(); ++i) stmt(stmts[i]);
                --depth_;
                line("}");
                continue;
            }
            const bool is_static = md->sym && md->sym->is_static;
            std::string mods = is_static ? "static " : "";
            if (!is_static && k.kind == "class") {
                const bool object_member = md->params.empty() && name == "toString" && is_string(md->ret);   // (Object's own)
                const bool ov = object_member || (k.lang == "csharp" ? has_mod(md->mods, "override") : overrides(k, name, md->params.size()));
                if (ov) mods += "override ";
                else if (k.lang == "csharp" && !has_mod(md->mods, "virtual") && !has_mod(md->mods, "abstract")) mods += "final ";
                if (has_mod(md->mods, "abstract")) mods += "abstract ";
            }
            const std::string sig = mods + (is_void(md->ret) ? "void" : ty(md->ret)) + " " + mname(k.qname, name) + params_text(*md);
            if (k.kind == "interface") {
                if (is_static && !stmts.empty()) {   // (a static method with its body: D allows one in an interface)
                    line(sig + " {");
                    braced_stmts(stmts);
                    line("}");
                } else {
                    if (is_static) decline("the interface " + k.qname + " has a static method with no body (" + name + ")");
                    line(sig + ";");   // (a default method is declared here and written in each class that does not supply its own: D's interfaces cannot hold an overridable body)
                }
                continue;
            }
            if (has_mod(md->mods, "abstract") && stmts.empty()) {
                line(sig + ";");
                continue;
            }
            line(sig + " {");
            braced_stmts(stmts);
            line("}");
        }
        if (k.kind == "class") default_copies(k);
        --depth_;
        line("}");
    }
    // the interfaces a class implements, those they extend included
    void all_ifaces(const std::string& q, std::set<std::string>& out) const {
        for (const std::string& i : classes_.at(q).ifaces)
            if (out.insert(i).second) all_ifaces(i, out);
    }
    static bool declares(const Cls& k, const std::string& name, std::size_t arity) {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.size() == arity && !(md->sym && md->sym->is_static)) return true;
        }
        return false;
    }
    // a default method of an interface the class implements, written in the class where neither it nor a base class supplies the method
    void default_copies(const Cls& k) {
        std::set<std::string> mine, inherited;
        all_ifaces(k.qname, mine);
        for (std::string b = k.base_q; !b.empty(); b = classes_.at(b).base_q) all_ifaces(b, inherited);
        for (const std::string& iq : mine) {
            if (inherited.contains(iq)) continue;
            const Cls& ik = classes_.at(iq);
            for (const ir::Node* m : ik.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md == nullptr || md->kind.value_or("method") != "method" || (md->sym && md->sym->is_static)) continue;
                const std::vector<ir::Node*> stmts = body_stmts(*md);
                if (stmts.empty()) continue;
                const std::string name = md->name.value_or("");
                bool provided = false;
                for (const Cls* c = &k;; c = &classes_.at(c->base_q)) {
                    if (declares(*c, name, md->params.size())) {
                        provided = true;
                        break;
                    }
                    if (c->base_q.empty()) break;
                }
                if (provided) continue;
                where_ = ik.qname + "." + name;
                line((is_void(md->ret) ? "void" : ty(md->ret)) + " " + mname(ik.qname, name) + params_text(*md) + " {");
                braced_stmts(stmts);
                line("}");
            }
        }
    }
    void braced_stmts(const std::vector<ir::Node*>& stmts) {
        ++depth_;
        for (ir::Node* s : stmts) stmt(s);
        --depth_;
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Emitter emitter(units);
    return emitter.run();
}

std::string float_helpers() { return Emitter::floats(); }

std::optional<std::filesystem::path> find_ldc() {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto env = fs::get_env("CB_LDC2"); env && is_file(fs::from_text(*env))) return fs::from_text(*env);
    if (const auto own = toolfind::in_toolchains("ldc/bin/ldc2.exe")) return *own;
    if (const auto path = fs::get_env("PATH"))
        for (const std::string_view dir : text::split(*path, ';'))
            if (!dir.empty() && is_file(fs::from_text(dir) / "ldc2.exe")) return fs::from_text(dir) / "ldc2.exe";
    return std::nullopt;
}

}  // namespace cb::translate::backends::d_l2
