// cb-unity: alone
// translate/backends/swift_l2.cpp -- see swift_l2.hpp.
#include "translate/backends/swift_l2.hpp"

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

namespace cb::translate::backends::swift_l2 {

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
bool integral(ir::Prim p) { return p != ir::Prim::Bool && p != ir::Prim::F32 && p != ir::Prim::F64 && p != ir::Prim::F80; }
int rank(ir::Prim p) {
    switch (p) {
        case ir::Prim::I8: case ir::Prim::U8: return 1;
        case ir::Prim::I16: case ir::Prim::U16: return 2;
        case ir::Prim::I32: case ir::Prim::U32: return 3;
        case ir::Prim::I64: case ir::Prim::U64: return 4;
        case ir::Prim::F32: return 5;
        default: return 6;
    }
}
std::string sanitized(const std::string& q) {
    std::string out;
    for (const char c : q) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return out;
}
bool is_literal(const ir::Node* n) {
    if (ir::is<ir::Lit>(n)) return true;
    if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "-") return is_literal(u->x);
    if (const auto* p = ir::get<ir::Paren>(n)) return is_literal(p->x);
    return false;
}

struct Cls {
    const ir::ClassDecl* decl = nullptr;
    std::string qname, sname, lang, kind, base_q;
    std::vector<std::string> ifaces;   // the interfaces of the program it implements (an interface: those it extends)
};

class Emitter {
public:
    explicit Emitter(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> run() {
        collect();
        std::string out = "// written by CodeBreaker's Swift back end\nimport Foundation\n\n";
        std::set<std::string> done;
        std::vector<std::string> order;
        const std::function<void(const std::string&)> visit = [&](const std::string& q) {
            if (done.contains(q)) return;
            done.insert(q);
            if (!classes_.at(q).base_q.empty()) visit(classes_.at(q).base_q);
            order.push_back(q);
        };
        for (const std::string& q : class_order_) visit(q);
        out_.clear();
        for (const std::string& q : order) {
            const Cls& k = classes_.at(q);
            lang_ = k.lang;
            owner_ = &k;
            class_decl(k);
            out_ += "\n";
        }
        if (arrays_) out += "final class CBArray<T> {\n    var a: [T]\n    init(_ a: [T]) { self.a = a }\n}\n\n";
        if (jfloat_) out += jfloat_text();
        if (d2_) out += d2_text();
        if (divide_) out += "func cb_div<T: FixedWidthInteger>(_ a: T, _ b: T) -> T {\n    return b == -1 ? 0 &- a : a / b\n}\nfunc cb_rem<T: FixedWidthInteger>(_ a: T, _ b: T) -> T {\n    return b == -1 ? 0 : a % b\n}\n\n";
        if (strhash_) out += "func cb_strhash(_ s: String) -> Int32 {\n    var h: Int32 = 0\n    for u in s.utf16 { h = 31 &* h &+ Int32(u) }\n    return h\n}\n\n";
        out += out_;
        for (const std::string& q : order) {
            const Cls& k = classes_.at(q);
            if (k.kind != "class") continue;
            for (const ir::Node* m : k.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md == nullptr || !md->sym || !md->sym->is_static || md->params.size() > 1) continue;
                const std::string n = md->name.value_or("");
                if (n != "main" && n != "Main") continue;
                const bool code = md->ret && prim_of(md->ret) != nullptr && prim_of(md->ret)->prim == ir::Prim::I32;
                const std::string call = k.sname + "." + n + (md->params.empty() ? "()" : "([])");
                out += code ? "exit(" + call + ")\n" : call + "\n";
                return {{"main.swift", out}};
            }
        }
        return {{"main.swift", out}};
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
    bool hoist_ok_ = false;   // an increment inside the assignment being written may be done before it
    int temps_ = 0;
    bool arrays_ = false, jfloat_ = false, d2_ = false, strhash_ = false, divide_ = false;
    static bool is_unsigned_prim(ir::Prim p) { return p == ir::Prim::U8 || p == ir::Prim::U16 || p == ir::Prim::U32 || p == ir::Prim::U64; }
    static inline const std::string BS = std::string(1, char(92));
    static std::string static_home(const Cls& k) { return k.kind == "interface" ? k.sname + "_cb_static" : k.sname; }   // (a protocol holds no static method with a body: they are in a class beside it)
    bool has_to_string(const Cls& k) const {
        for (const Cls* c = &k;; c = &classes_.at(c->base_q)) {
            if (declares(*c, "toString", 0)) return true;
            if (c->base_q.empty()) return false;
        }
    }
    static std::string jfloat_text() {
        return R"CBS(// Double.toString and Float.toString of Java: the shortest digits that read back (Swift's description), in Java's layout
func cb_jfloat<T: BinaryFloatingPoint & CustomStringConvertible>(_ v: T) -> String {
    if v.isNaN { return "NaN" }
    if v.isInfinite { return v < 0 ? "-Infinity" : "Infinity" }
    if v == 0 { return v.sign == .minus ? "-0.0" : "0.0" }
    var d = "\(v.magnitude)"
    var e10 = 0
    if let ei = d.firstIndex(where: { $0 == "e" || $0 == "E" }) {
        e10 = Int(d[d.index(after: ei)...])!
        d = String(d[..<ei])
    }
    var intPart = d
    var frac = ""
    if let dot = d.firstIndex(of: ".") {
        intPart = String(d[..<dot])
        frac = String(d[d.index(after: dot)...])
    }
    var digits = intPart + frac
    var exp = e10 + intPart.count - 1
    while digits.hasPrefix("0") && digits.count > 1 { digits.removeFirst(); exp -= 1 }
    while digits.hasSuffix("0") && digits.count > 1 { digits.removeLast() }
    var out = v < 0 ? "-" : ""
    let n = digits.count
    if exp >= -3 && exp < 7 {
        if exp >= 0 {
            let ip = exp + 1
            for k in 0..<ip { out += k < n ? String(digits[digits.index(digits.startIndex, offsetBy: k)]) : "0" }
            out += "."
            out += n > ip ? String(digits[digits.index(digits.startIndex, offsetBy: ip)...]) : "0"
        } else {
            out += "0." + String(repeating: "0", count: -exp - 1) + digits
        }
    } else {
        out += String(digits.first!) + "."
        out += n > 1 ? String(digits.dropFirst()) : "0"
        out += "E" + String(exp)
    }
    return out
}

)CBS";
    }
    static std::string d2_text() {
        return "func cb_d2i<T: BinaryFloatingPoint>(_ v: T) -> Int32 {\n    let x = Double(v)\n    if x.isNaN { return 0 }\n    if x >= 2147483647.0 { return Int32.max }\n    if x <= -2147483648.0 { return Int32.min }\n    return Int32(x)\n}\n"
               "func cb_d2l<T: BinaryFloatingPoint>(_ v: T) -> Int64 {\n    let x = Double(v)\n    if x.isNaN { return 0 }\n    if x >= 9223372036854775807.0 { return Int64.max }\n    if x <= -9223372036854775808.0 { return Int64.min }\n    return Int64(x)\n}\n\n";
    }

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }
    static std::string ident(const std::string& n) {
        static const std::set<std::string> words = {"associatedtype", "class", "deinit", "enum", "extension", "fileprivate", "func", "import", "init", "inout", "internal", "let", "open", "operator", "private",
                                                    "protocol", "public", "rethrows", "static", "struct", "subscript", "typealias", "var", "break", "case", "continue", "default", "defer", "do", "else",
                                                    "fallthrough", "for", "guard", "if", "in", "repeat", "return", "switch", "where", "while", "as", "catch", "false", "is", "nil", "super", "self",
                                                    "Self", "throw", "throws", "true", "try", "Any", "print", "exit", "abs"};
        return words.contains(n) ? "`" + n + "`" : n;
    }
    static std::string field_name(const std::string& n) { return "f_" + n; }

    void gather(const ir::ClassDecl& c, const std::string& lang) {
        Cls k;
        k.decl = &c;
        k.qname = c.qname.value_or(c.name.value_or("X"));
        k.sname = sanitized(k.qname);
        k.lang = lang;
        k.kind = c.kind.value_or("class");
        if (k.kind == "record" && lang == "java") k.kind = "class";   // (a Java record's own members are all in the L2: components, accessors, toString, hashCode, equals)
        if (k.kind != "class" && k.kind != "struct" && k.kind != "interface" && !(k.kind == "enum" && (lang == "java" || lang == "csharp"))) decline("the " + k.kind + " " + k.qname + " has no Swift form here (protocols and enumerations are not written yet)");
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
            if (k.kind == "enum") {   // (an enum is a class of the program that starts with its constants made)
            } else if (e != nullptr && classes_.contains(e->name) && k.kind == "interface") k.ifaces.push_back(e->name);
            else if (e != nullptr && classes_.contains(e->name)) k.base_q = e->name;
            else if (e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object" && e->name != "System.ValueType" && e->name != "java.lang.Record")
                decline("the class " + q + " extends the library class " + e->name + " (exceptions are not written)");
            for (const ir::TypeP& i : k.decl->implements) {
                const auto* ic = class_type_of(i);
                if (ic != nullptr && classes_.contains(ic->name) && classes_.at(ic->name).kind == "interface") k.ifaces.push_back(ic->name);
                else decline("the class " + q + " implements the library interface " + (ic ? ic->name : std::string("?")));
            }
        }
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
    bool declares(const Cls& k, const std::string& name, std::size_t arity) const {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.size() == arity && !(md->sym && md->sym->is_static)) return true;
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
    const Cls* find_class(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() ? nullptr : &it->second;
    }

    // ---- types
    // a type argument of a functional interface: a boxed number is the number
    std::string boxed_ty(const ir::TypeP& t) {
        if (const auto* c = class_type_of(t)) {
            static const std::map<std::string, std::string> boxes = {{"java.lang.Integer", "Int32"}, {"java.lang.Long", "Int64"}, {"java.lang.Boolean", "Bool"}, {"java.lang.Double", "Double"},
                                                                     {"java.lang.Short", "Int16"}, {"java.lang.Byte", "Int8"}, {"java.lang.Float", "Float"}};
            if (const auto it = boxes.find(c->name); it != boxes.end()) return it->second;
        }
        return ty(t);
    }
    // the library's functional interfaces and delegates are Swift closures
    std::optional<std::string> function_type(const ir::ClassType& c) {
        const std::string& n = c.name;
        std::vector<std::string> args;
        for (const ir::TypeP& a : c.args) args.push_back(boxed_ty(a));
        const auto join = [&](std::size_t from, std::size_t to) {
            std::string out;
            for (std::size_t i = from; i < to; ++i) out += (i > from ? ", " : "") + args[i];
            return out;
        };
        if (n == "java.lang.Runnable" || (n == "System.Action" && args.empty())) return std::string("() -> Void");
        if (n == "java.util.function.Function" && args.size() == 2) return "(" + args[0] + ") -> " + args[1];
        if (n == "java.util.function.BiFunction" && args.size() == 3) return "(" + args[0] + ", " + args[1] + ") -> " + args[2];
        if (n == "java.util.function.Supplier" && args.size() == 1) return "() -> " + args[0];
        if (n == "java.util.function.Consumer" && args.size() == 1) return "(" + args[0] + ") -> Void";
        if (n == "java.util.function.Predicate" && args.size() == 1) return "(" + args[0] + ") -> Bool";
        if (n == "System.Func" && !args.empty()) return "(" + join(0, args.size() - 1) + ") -> " + args.back();
        if (n == "System.Action" && !args.empty()) return "(" + join(0, args.size()) + ") -> Void";
        return std::nullopt;
    }
    std::string ty(const ir::TypeP& t) {
        if (!t) decline("a value of no type");
        if (const auto* p = prim_of(t)) {
            switch (p->prim) {
                case ir::Prim::Bool: return "Bool";
                case ir::Prim::I8: return "Int8";
                case ir::Prim::I16: return "Int16";
                case ir::Prim::I32: return "Int32";
                case ir::Prim::I64: return "Int64";
                case ir::Prim::U8: return "UInt8";
                case ir::Prim::U16: return "UInt16";
                case ir::Prim::U32: return "UInt32";
                case ir::Prim::U64: return "UInt64";
                case ir::Prim::F32: return "Float";
                case ir::Prim::F64: return "Double";
                default: decline("the type " + ir::to_text(*t) + " has no Swift form");
            }
        }
        if (std::holds_alternative<ir::VoidType>(t->body)) return "Void";
        if (is_string(t)) return "String";
        if (const auto* c = class_type_of(t)) {
            if (const auto fn = function_type(*c)) return *fn;
            if (!c->args.empty()) decline("the generic type " + c->name);
            if (c->name == "java.lang.Object" || c->name == "System.Object") return "AnyObject!";
            if (const Cls* k = find_class(c->name)) return k->kind == "struct" ? k->sname : k->sname + "!";   // (an interface is a protocol: `Shape!`)
            decline("the library type " + c->name + " has no Swift form here (" + where_ + ")");
        }
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body); arr != nullptr && arr->rank == 1 && is_string(arr->elem)) return "[String]";   // (main's arguments: never indexed here)
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body)) {
            if (arr->rank != 1 || arr->count) decline("a multi-dimensional or fixed-size array (" + where_ + ")");
            if (prim_of(arr->elem) == nullptr && !is_struct_type(arr->elem) && !is_class_type(arr->elem)) decline("an array of strings or arrays (" + where_ + ")");
            arrays_ = true;
            return "CBArray<" + elem_ty(arr->elem) + ">!";   // (a reference, as the sources' arrays are: a class holding the Swift array)
        }
        decline("the type " + ir::to_text(*t) + " has no Swift form");
    }
    bool is_class_type(const ir::TypeP& t) const {
        const auto* c = class_type_of(t);
        const Cls* k = c ? find_class(c->name) : nullptr;
        return k != nullptr && (k->kind == "class" || k->kind == "enum" || k->kind == "interface");
    }
    std::string elem_ty(const ir::TypeP& t) {   // (an element of a class type is an optional: the box's array starts with no objects)
        if (is_class_type(t)) return find_class(class_type_of(t)->name)->sname + "?";
        return ty(t);
    }
    bool is_struct_type(const ir::TypeP& t) const {
        const auto* c = class_type_of(t);
        const Cls* k = c ? find_class(c->name) : nullptr;
        return k != nullptr && k->kind == "struct";
    }
    std::string default_value(const ir::TypeP& t) {
        if (const auto* p = prim_of(t)) return p->prim == ir::Prim::Bool ? "false" : (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64) ? "0.0" : "0";
        if (is_string(t)) return "\"\"";
        if (const auto* c = class_type_of(t)) {
            const Cls* k = find_class(c->name);
            if (k != nullptr && k->kind == "struct") return k->sname + "()";
        }
        return "nil";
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
                    else out += std::format("\\u{{{:x}}}", c);
            }
        }
        return out + "\"";
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no Swift form yet (" + where_ + ")"); }

    // the value of `n` as a `to`, where the source converted by itself (Swift never does between numeric types)
    Ex coerce(ir::Node* n, const ir::TypeP& to) {
        const Ex e = expr(n);
        const auto* tp = prim_of(to);
        const auto* fp = prim_of(n->type);
        if (tp == nullptr || fp == nullptr || tp->prim == fp->prim || is_literal(n) || tp->prim == ir::Prim::Bool || fp->prim == ir::Prim::Bool) return e;
        return {ty(to) + "(" + e.code + ")", kAtom};
    }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (std::holds_alternative<std::monostate>(l.value)) return {"nil", kAtom};
        if (const auto* b = std::get_if<bool>(&l.value)) return {*b ? "true" : "false", kAtom};
        const auto* p = prim_of(n->type);
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            if (p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64)) return {std::to_string(*i) + ".0", *i < 0 ? kUnary : kAtom};
            if (p != nullptr && *i == std::numeric_limits<std::int64_t>::min()) return {"Int64.min", kAtom};
            return {std::to_string(*i), *i < 0 ? kUnary : kAtom};
        }
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return {std::to_string(*u), kAtom};
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (std::isnan(*d) || std::isinf(*d)) decline("a floating-point NaN or infinity (" + where_ + ")");
            std::string s = std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            return {s, *d < 0 ? kUnary : kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) {
            if (p != nullptr && p->prim == ir::Prim::U16) {   // (a character written as text: its code, held in a UInt16)
                if (s->size() != 1 || static_cast<unsigned char>((*s)[0]) >= 0x80) decline("a character that is not ASCII (" + where_ + ")");
                return {std::to_string(static_cast<unsigned char>((*s)[0])), kAtom};
            }
            return {string_literal(*s), kAtom};
        }
        decline("a literal of a kind with no Swift form");
    }
    Ex expr_of(ir::Node*, const ir::Paren& p) { return {"(" + expr(p.x).code + ")", kAtom}; }
    Ex expr_of(ir::Node*, const ir::This&) { return {"self", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Super&) { return {"super", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) return {ident(n.sym->name), kAtom};
        if (n.sym->kind == ir::SymKind::Field) return {"self." + field_name(n.sym->name), kPost};
        if (n.sym->kind == ir::SymKind::EnumConst) {
            const Cls* k = find_class(n.sym->owner.value_or(""));
            if (k != nullptr) return {k->sname + "." + field_name(n.sym->name), kPost};
        }
        decline("the name " + n.sym->name + " has no Swift form (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Select& s) {
        const std::string owner = s.sym->owner.value_or("");
        if (owner == "System.String" && s.sym->name == "Length") return {"Int32(" + expr(s.obj).at(kPost) + ".count)", kAtom};
        {
            static const std::map<std::pair<std::string, std::string>, std::string> constants = {
                {{"java.lang.Integer", "MAX_VALUE"}, "Int32.max"}, {{"java.lang.Integer", "MIN_VALUE"}, "Int32.min"}, {{"java.lang.Long", "MAX_VALUE"}, "Int64.max"},
                {{"java.lang.Long", "MIN_VALUE"}, "Int64.min"}, {{"java.lang.Short", "MAX_VALUE"}, "Int16.max"}, {{"java.lang.Short", "MIN_VALUE"}, "Int16.min"},
                {{"java.lang.Byte", "MAX_VALUE"}, "Int8.max"}, {{"java.lang.Byte", "MIN_VALUE"}, "Int8.min"}, {{"System.Int32", "MaxValue"}, "Int32.max"},
                {{"System.Int32", "MinValue"}, "Int32.min"}, {{"System.Int64", "MaxValue"}, "Int64.max"}, {{"System.Int64", "MinValue"}, "Int64.min"},
                {{"System.UInt32", "MaxValue"}, "UInt32.max"}, {{"System.UInt64", "MaxValue"}, "UInt64.max"}, {{"System.Byte", "MaxValue"}, "UInt8.max"}};
            if (const auto it = constants.find({owner, s.sym->name}); it != constants.end()) return {it->second, kPost};
        }
        if (s.sym->is_static || ir::is<ir::TypeName>(s.obj)) {
            const Cls* k = find_class(owner);
            if (k == nullptr) decline("the library member " + owner + "." + s.sym->name + " has no Swift form here (" + where_ + ")");
            return {k->sname + "." + field_name(s.sym->name), kPost};
        }
        return {expr(s.obj).at(kPost) + "." + field_name(s.sym->name), kPost};
    }
    Ex expr_of(ir::Node*, const ir::Length& l) { return {"Int32(" + expr(l.arr).at(kPost) + ".a.count)", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* one = std::get_if<ir::Node*>(&i.index);
        if (one == nullptr || i.sym || !std::holds_alternative<ir::ArrayType>(i.arr->type->body)) decline("an index of a kind with no Swift form (" + where_ + ")");
        const ir::TypeP& at = i.arr->type;
        const bool obj = is_class_type(std::get<ir::ArrayType>(at->body).elem);
        return {expr(i.arr).at(kPost) + ".a[" + (is_literal(*one) ? expr(*one).code : "Int(" + expr(*one).code + ")") + "]" + (obj ? "!" : ""), kPost};
    }
    Ex expr_of(ir::Node* n, const ir::NewArray& na) {
        if (na.dims.size() > 1 || (prim_of(na.elem) == nullptr && !is_struct_type(na.elem) && !is_class_type(na.elem))) decline("an array of several dimensions or of strings (" + where_ + ")");
        arrays_ = true;
        const std::string e = elem_ty(na.elem);
        (void)n;
        if (na.init.empty()) return {"CBArray<" + e + ">([" + e + "](repeating: " + default_value(na.elem) + ", count: Int(" + expr(na.dims.at(0)).code + ")))", kAtom};
        std::string items;
        for (std::size_t k = 0; k < na.init.size(); ++k) items += (k ? ", " : "") + coerce(na.init[k], na.elem).code;
        return {"CBArray<" + e + ">([" + items + "] as [" + e + "])", kAtom};
    }
    Ex expr_of(ir::Node* n, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") {   // an increment used as a value inside an assignment statement (`log[top++] = v`): done before the statement
            const auto* tp = prim_of(u.x->type);
            if (!hoist_ok_ || tp == nullptr || !integral(tp->prim) || !(ir::is<ir::Name>(u.x) || ir::is<ir::Select>(u.x))) decline("an increment whose value is used (" + where_ + ")");
            const Ex t = expr(u.x);
            std::string tmp = t.code;
            if (u.postfix) {
                tmp = "cb_t" + std::to_string(temps_++);
                line("let " + tmp + " = " + t.code);
            }
            line(t.code + (u.op == "++" ? " &+= 1" : " &-= 1"));
            return {tmp, kAtom};
        }
        const Ex x = expr(u.x);
        if (u.op == "!") return {"!" + x.at(kUnary), kUnary};
        if (u.op == "~") {
            // a literal has no type of its own in Swift: ~0 would be an Int (-1) where the source's is an unsigned 32-bit value
            if (is_literal(u.x) && prim_of(n->type) != nullptr && prim_of(n->type)->prim != ir::Prim::I32) return {"~" + ty(n->type) + "(" + x.code + ")", kUnary};
            return {"~" + x.at(kUnary), kUnary};
        }
        if (u.op == "+") return x;
        if (u.op == "-") {
            const auto* p = prim_of(n->type);
            if (p != nullptr && integral(p->prim) && !is_literal(u.x)) return {"0 &- " + x.at(kAdd + 1), kAdd};
            return {"-" + x.at(kUnary), kUnary};
        }
        decline("the unary operator " + u.op + " (" + where_ + ")");
    }

    static std::string unsigned_of(ir::Prim p) {
        switch (p) {
            case ir::Prim::I8: case ir::Prim::U8: return "UInt8";
            case ir::Prim::I16: case ir::Prim::U16: return "UInt16";
            case ir::Prim::I64: case ir::Prim::U64: return "UInt64";
            default: return "UInt32";
        }
    }
    Ex binary(const std::string& op, ir::Node* l, ir::Node* r, const ir::TypeP& result) {
        if (op == ">>>") {   // (an unsigned shift: the bits of the left side as an unsigned number, the count taken modulo the width)
            const auto* lp = prim_of(result);
            if (lp == nullptr || !integral(lp->prim)) decline("an unsigned shift to the right (" + where_ + ")");
            const std::string u = unsigned_of(lp->prim);
            return {ty(result) + "(truncatingIfNeeded: " + u + "(truncatingIfNeeded: " + coerce(l, result).code + ") &>> " + u + "(truncatingIfNeeded: " + expr(r).code + "))", kAtom};
        }
        if ((op == "/" || op == "%") && prim_of(result) != nullptr && integral(prim_of(result)->prim) && !is_unsigned_prim(prim_of(result)->prim)) {
            const auto* d = ir::get<ir::Lit>(r);
            const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
            if (v == nullptr || *v == -1 || *v == 0) {   // (the processor traps on the smallest value over -1: the sources define it)
                divide_ = true;
                return {std::string(op == "/" ? "cb_div(" : "cb_rem(") + coerce(l, result).code + ", " + coerce(r, result).code + ")", kAtom};
            }
        }
        if (op == "&&" || op == "||") return {expr(l).at(op == "&&" ? kAnd : kOr) + " " + op + " " + expr(r).at(op == "&&" ? kAnd + 1 : kOr + 1), op == "&&" ? kAnd : kOr};
        const auto* rp = prim_of(result);
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
            if (is_string(l->type) && is_string(r->type) && (op == "==" || op == "!=")) return {expr(l).at(kRel + 1) + " " + op + " " + expr(r).at(kRel + 1), kEq};
            if ((op == "==" || op == "!=") && is_class_type(l->type) && is_class_type(r->type)) return {expr(l).at(kRel + 1) + (op == "==" ? " === " : " !== ") + expr(r).at(kRel + 1), kEq};
            // both sides as the wider of the two
            const auto* lp = prim_of(l->type);
            const auto* rr = prim_of(r->type);
            ir::TypeP common = l->type;
            if (lp != nullptr && rr != nullptr && rank(rr->prim) > rank(lp->prim)) common = r->type;
            const int level = op == "==" || op == "!=" ? kEq : kRel;
            return {coerce(l, common).at(level + 1) + " " + op + " " + coerce(r, common).at(level + 1), level};
        }
        if (is_string(result) && op == "+") return {expr(l).at(kAdd) + " + " + expr(r).at(kAdd + 1), kAdd};
        if (op == "<<" || op == ">>") return {coerce(l, result).at(kShift) + " &" + op + " " + expr(r).at(kShift + 1), kShift};   // (the masking shifts: the count is taken modulo the width, as in the sources)
        const bool bit = op == "&" || op == "|" || op == "^";
        const Ex a = coerce(l, result), b = coerce(r, result);
        const bool wrap = rp != nullptr && integral(rp->prim) && !bit;
        if (op == "+") return {a.at(kAdd) + (wrap ? " &+ " : " + ") + b.at(kAdd + 1), kAdd};
        if (op == "-") return {a.at(kAdd) + (wrap ? " &- " : " - ") + b.at(kAdd + 1), kAdd};
        if (op == "*") return {a.at(kMul) + (wrap ? " &* " : " * ") + b.at(kMul + 1), kMul};
        if (op == "/" || op == "%") return {a.at(kMul) + " " + op + " " + b.at(kMul + 1), kMul};
        if (op == "&") return {a.at(kBitAnd) + " & " + b.at(kBitAnd + 1), kBitAnd};
        if (op == "|") return {a.at(kBitOr) + " | " + b.at(kBitOr + 1), kBitOr};
        if (op == "^") return {a.at(kXor) + " ^ " + b.at(kXor + 1), kXor};
        decline("the operator " + op + " (" + where_ + ")");
    }
    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + where_ + ")");
        return binary(b.op, b.left, b.right, n->type);
    }
    Ex expr_of(ir::Node* n, const ir::Cond& c) { return {expr(c.cond).at(kOr) + " ? " + coerce(c.then, n->type).at(kCond) + " : " + coerce(c.orelse, n->type).at(kCond), kCond}; }
    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        if (c.implicit || (n->type && c.x->type && *n->type == *c.x->type)) return expr(c.x);
        const auto* tp = prim_of(n->type);
        const auto* fp = prim_of(c.x->type);
        const Ex x = expr(c.x);
        if (tp != nullptr && enum_of(c.x->type) != nullptr) return {ty(n->type) + "(truncatingIfNeeded: " + x.at(kPost) + ".cb_ordinal)", kAtom};   // (C#: the number of the constant)
        if (tp != nullptr && fp != nullptr) {
            if (c.overflow && *c.overflow == ir::Overflow::Trap) decline("a checked conversion (" + where_ + ")");
            if (integral(tp->prim) && integral(fp->prim)) return {ty(n->type) + "(truncatingIfNeeded: " + x.code + ")", kAtom};
            if (integral(tp->prim) && (fp->prim == ir::Prim::F32 || fp->prim == ir::Prim::F64)) {   // (Java saturates and turns NaN into 0; Swift would stop)
                if (tp->prim != ir::Prim::I32 && tp->prim != ir::Prim::I64) decline("a conversion of a floating-point number to that type (" + where_ + ")");
                d2_ = true;
                return {std::string(tp->prim == ir::Prim::I32 ? "cb_d2i(" : "cb_d2l(") + x.code + ")", kAtom};
            }
            return {ty(n->type) + "(" + x.code + ")", kAtom};
        }
        if (const auto* tc = class_type_of(n->type); tc != nullptr && find_class(tc->name) != nullptr) {
            if (c.conv && *c.conv == ir::ConvKind::TryCast) return {x.at(kPost) + " as? " + find_class(tc->name)->sname, kRel};
            return {"(" + x.at(kPost) + " as! " + find_class(tc->name)->sname + ")", kAtom};
        }
        decline("a conversion Swift has no form for (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::InstanceOf& i) {
        if (i.binding != nullptr) decline("a type test with a pattern variable (" + where_ + ")");
        const auto* c = class_type_of(i.test);
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("a type test against a library type (" + where_ + ")");
        return {expr(i.x).at(kPost) + " is " + k->sname, kRel};
    }
    Ex expr_of(ir::Node* n, const ir::New& nw) {
        if (nw.body != nullptr) decline("an anonymous class (" + where_ + ")");
        const auto* c = class_type_of(n->type);
        const Cls* k = c ? find_class(c->name) : nullptr;
        if (k == nullptr) decline("new of a library class (" + where_ + ")");
        if (k->kind == "struct") {
            return {k->sname + args_text(nw.args, nw.sym), kAtom};
        }
        return {k->sname + args_text(nw.args, nullptr), kAtom};
    }
    Ex expr_of(ir::Node* n, const ir::Concat&) { return {text_of(n), kAtom}; }
    Ex expr_of(ir::Node* n, const ir::Lambda& l) {
        const auto* fc = class_type_of(n->type);
        const auto fn = fc != nullptr ? function_type(*fc) : std::nullopt;
        if (!fn) decline("a lambda of a type with no closure form (" + where_ + ")");
        std::string params;
        for (std::size_t i = 0; i < l.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(l.params[i]);
            if (p == nullptr) decline("a lambda parameter of a kind with no form here (" + where_ + ")");
            params += (i ? ", " : "") + ident(p->sym->name) + ": " + boxed_ty(p->type ? p->type : p->sym->type);
        }
        const std::string ret = fn->substr(fn->rfind("-> ") + 3);
        std::string body;
        if (const auto* b = ir::get<ir::Block>(l.body)) {
            const std::size_t at = out_.size();
            const int saved = depth_;
            const ir::TypeP saved_ret = cur_ret_;
            depth_ = 0;
            cur_ret_ = fc->args.empty() || ret == "Void" ? ir::TypeP() : fc->args.back();
            for (ir::Node* x : b->stmts) stmt(x);
            cur_ret_ = saved_ret;
            depth_ = saved;
            body = out_.substr(at);
            out_.erase(at);
            std::replace(body.begin(), body.end(), '\n', ';');
        } else {
            body = (ret == "Void" ? "" : "return ") + expr(l.body).code;
        }
        return {"{ (" + params + ") -> " + ret + " in " + body + " }", kAtom};
    }
    Ex expr_of(ir::Node*, const ir::MethodRef& m) {
        if (!m.sym || m.mode.value_or("invoke") != "invoke") decline("a method reference of that kind (" + where_ + ")");
        const Cls* k = find_class(m.sym->owner.value_or(""));
        if (k == nullptr) decline("a method reference to a library method (" + where_ + ")");
        std::string params, args;
        for (std::size_t i = 0; i < m.sym->params.size(); ++i) {
            params += (i ? ", " : "") + std::string("a") + std::to_string(i) + ": " + boxed_ty(m.sym->params[i]);
            args += (i ? ", " : "") + std::string("a") + std::to_string(i);
        }
        const std::string ret = is_void(m.sym->ret) ? "Void" : boxed_ty(m.sym->ret);
        const std::string recv = m.sym->is_static ? static_home(*k) : m.target != nullptr ? expr(m.target).at(kPost) : "";
        if (recv.empty()) decline("a method reference with no receiver (" + where_ + ")");
        return {"{ (" + params + ") -> " + ret + " in " + (ret == "Void" ? "" : "return ") + recv + "." + ident(m.sym->name) + "(" + args + ") }", kAtom};
    }
    Ex expr_of(ir::Node*, const ir::Assign&) { decline("an assignment whose value is used (" + where_ + ")"); }

    std::string args_text(const std::vector<ir::Node*>& args, const ir::SymP& msym) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const bool by_ref = msym && i < msym->refs.size() && msym->refs[i] != ir::PassMode::ByValue;
            const ir::TypeP pt = msym && i < msym->params.size() ? msym->params[i] : ir::TypeP();
            out += (i ? ", " : "") + std::string(by_ref ? "&" : "") + (pt && !by_ref ? coerce(args[i], pt).code : expr(args[i]).code);
        }
        return "(" + out + ")";
    }

    // text: a print's argument as a Swift string interpolation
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
    std::string text_of(ir::Node* arg) {
        std::vector<ir::Node*> parts;
        flatten(arg, parts);
        std::string body;
        for (ir::Node* p : parts) {
            const auto* lit = ir::get<ir::Lit>(p);
            if (lit != nullptr && is_string(p->type) && std::holds_alternative<std::string>(lit->value)) {
                const std::string q = string_literal(std::get<std::string>(lit->value));
                body += q.substr(1, q.size() - 2);
                continue;
            }
            const auto* pp = prim_of(p->type);
            if (pp != nullptr && (pp->prim == ir::Prim::F32 || pp->prim == ir::Prim::F64)) {
                if (lang_ != "java") decline("a floating-point number in text (" + where_ + "): C#'s layout is not written");
                jfloat_ = true;
                body += "\\(cb_jfloat(" + expr(p).code + "))";
                continue;
            }
            if (pp != nullptr && pp->prim == ir::Prim::U16 && (pp->encoding || lang_ == "java")) {   // (a character is held as its code and written as the character)
                body += "\\(Character(UnicodeScalar(UInt8(truncatingIfNeeded: " + expr(p).code + "))))";
                continue;
            }
            if (pp != nullptr && pp->prim == ir::Prim::Bool && lang_ == "csharp") {
                body += "\\(" + expr(p).at(kOr) + " ? \"True\" : \"False\")";
                continue;
            }
            if (const Cls* en = enum_of(p->type)) {
                if (declares(*en, "toString")) decline("an enumeration with its own toString (" + where_ + ")");
                body += "\\(" + expr(p).at(kPost) + ".cb_name)";
                continue;
            }
            if (pp == nullptr)
                if (const auto* bc = class_type_of(p->type); bc != nullptr && (bc->name == "java.lang.Integer" || bc->name == "java.lang.Long" || bc->name == "java.lang.Short" || bc->name == "java.lang.Byte")) {
                    body += BS + "(" + expr(p).code + ")";   // (a boxed number is the number)
                    continue;
                }
            if (pp == nullptr && !is_string(p->type)) {   // an object of the program: its toString
                const auto* oc = class_type_of(p->type);
                const Cls* ok = oc != nullptr ? find_class(oc->name) : nullptr;
                if (ok != nullptr && ok->kind == "class" && has_to_string(*ok)) {
                    body += BS + "(" + expr(p).at(kPost) + ".toString())";
                    continue;
                }
                decline("a value of that type in text (" + where_ + ")");
            }
            body += "\\(" + expr(p).code + ")";
        }
        return "\"" + body + "\"";
    }

    Ex expr_of(ir::Node*, const ir::Call& c) {
        if (!c.sym) decline("a call with no symbol");
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if ((owner == "java.io.PrintStream" && (name == "println" || name == "print")) || (owner == "System.Console" && (name == "WriteLine" || name == "Write"))) {
            if (c.args.size() > 1) decline("a formatted write (" + where_ + ")");
            const bool nl = name == "println" || name == "WriteLine";
            const std::string text = c.args.empty() ? "\"\"" : text_of(c.args[0]);
            return {"print(" + text + (nl ? "" : ", terminator: \"\"") + ")", kAtom};
        }
        if (owner == "java.lang.Integer" && name == "hashCode" && c.args.size() == 1) return {expr(c.args[0]).code, kAtom};
        if (owner == "java.lang.Long" && name == "hashCode" && c.args.size() == 1) return {"Int32(truncatingIfNeeded: " + expr(c.args[0]).at(kXor) + " ^ (" + expr(c.args[0]).at(kShift) + " >> 32))", kAtom};
        if (owner == "java.lang.Boolean" && name == "hashCode" && c.args.size() == 1) return {"(" + expr(c.args[0]).at(kOr) + " ? 1231 : 1237)", kAtom};
        if (owner == "java.util.Objects" && c.args.size() == 1 && name == "hashCode") {
            const ir::TypeP t = c.args[0]->type;
            if (is_string(t)) {
                strhash_ = true;
                return {"cb_strhash(" + expr(c.args[0]).code + ")", kAtom};
            }
            const auto* oc = class_type_of(t);
            if (oc != nullptr && find_class(oc->name) != nullptr) return {"(" + expr(c.args[0]).at(kPost) + " == nil ? 0 : " + expr(c.args[0]).at(kPost) + ".hashCode())", kAtom};
            if (prim_of(t) != nullptr && prim_of(t)->prim == ir::Prim::I32) return {expr(c.args[0]).code, kAtom};
        }
        if (owner == "java.util.Objects" && c.args.size() == 2 && name == "equals") {
            const ir::TypeP t = c.args[0]->type;
            const auto* oc = class_type_of(t);
            const Cls* ok = oc != nullptr ? find_class(oc->name) : nullptr;
            if (is_string(t) || prim_of(t) != nullptr) return {expr(c.args[0]).at(kEq) + " == " + expr(c.args[1]).at(kEq + 1), kEq};
            if (ok != nullptr && declares(*ok, "equals", 1)) return {"(" + expr(c.args[0]).at(kPost) + " == nil ? " + expr(c.args[1]).at(kEq + 1) + " == nil : " + expr(c.args[0]).at(kPost) + ".equals(" + expr(c.args[1]).code + "))", kAtom};
        }
        if (c.target != nullptr && !ir::is<ir::TypeName>(c.target) && ((owner.starts_with("java.util.function.") && (name == "apply" || name == "get" || name == "accept" || name == "test")) ||
                                                                      (owner == "java.lang.Runnable" && name == "run") || ((owner == "System.Func" || owner == "System.Action") && name == "Invoke")))
            return {expr(c.target).at(kPost) + args_text(c.args, nullptr), kPost};   // (a call of a closure)
        if ((owner == "java.lang.String" || owner == "System.String") && c.target != nullptr && (name == "trim" || name == "Trim") && c.args.empty())   // (Java's trim removes every character up to the space)
            return {expr(c.target).at(kPost) + ".trimmingCharacters(in: CharacterSet(charactersIn: UnicodeScalar(0)...UnicodeScalar(32)))", kPost};
        if (owner == "java.lang.String" && name == "length") return {"Int32(" + expr(c.target).at(kPost) + ".count)", kAtom};
        if ((owner == "java.lang.String" || owner == "System.String") && c.target != nullptr && (name == "equals" || name == "Equals") && c.args.size() == 1 && is_string(c.args[0]->type))
            return {expr(c.target).at(kRel + 1) + " == " + expr(c.args[0]).at(kRel + 1), kEq};
        if ((owner == "java.lang.Math" || owner == "System.Math") && (name == "abs" || name == "Abs") && prim_of(c.args.at(0)->type) != nullptr && integral(prim_of(c.args[0]->type)->prim))
            return {"abs(" + expr(c.args[0]).code + ")", kAtom};
        if (const Cls* en = c.target != nullptr && !ir::is<ir::TypeName>(c.target) ? enum_of(c.target->type) : nullptr; en != nullptr && c.args.empty() && (name == "ordinal" || name == "name" || name == "toString") && !declares(*en, name))
            return {expr(c.target).at(kPost) + (name == "ordinal" ? ".cb_ordinal" : ".cb_name"), kPost};
        const Cls* ok = find_class(owner);
        if (ok != nullptr && ok->kind == "enum" && c.sym->is_static && c.args.empty() && name == "values") return {ok->sname + ".cb_values", kPost};
        if (owner == "System.Enum" && name == "GetValues" && c.args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(c.args[0]); cl != nullptr && class_type_of(cl->of) != nullptr && find_class(class_type_of(cl->of)->name) != nullptr && find_class(class_type_of(cl->of)->name)->kind == "enum")
                return {find_class(class_type_of(cl->of)->name)->sname + ".cb_values", kPost};
        if (ok == nullptr) decline("the library member " + owner + "." + name + " has no Swift form here (" + where_ + ")");
        if (c.sym->varargs) decline("a method with a variable number of arguments (" + where_ + ")");
        const std::string args = args_text(c.args, c.sym);
        if (ir::is<ir::Super>(c.target)) return {"super." + ident(name) + args, kPost};
        if (c.target == nullptr) return {(c.sym->is_static ? static_home(*ok) + "." : std::string("self.")) + ident(name) + args, kPost};
        if (ir::is<ir::TypeName>(c.target)) return {static_home(*ok) + "." + ident(name) + args, kPost};
        return {expr(c.target).at(kPost) + "." + ident(name) + args, kPost};
    }

    // ---- statements
    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no Swift form yet (" + where_ + ")"); }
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
        const ir::TypeP type = l.type ? l.type : l.sym->type;
        line("var " + ident(l.sym->name) + ": " + ty(type) + " = " + (l.init != nullptr ? coerce(l.init, type).code : default_value(type)));
    }
    std::string assign_text(const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        Ex target = expr(a.target);
        if (ir::is<ir::Index>(a.target) && !target.code.empty() && target.code.back() == '!' && !a.op) target.code.pop_back();   // (an element of a class type is assigned, not unwrapped)
        if (!a.op) return target.code + " = " + coerce(a.value, a.target->type).code;
        const auto* tp = prim_of(a.target->type);
        const std::string op = *a.op;
        if (op == ">>>") decline("an unsigned shift to the right (" + where_ + ")");
        if (is_string(a.target->type) && op == "+") {
            const auto* vp = prim_of(a.value->type);
            if (vp != nullptr && vp->prim == ir::Prim::Bool) return target.code + " += " + expr(a.value).at(kOr) + (lang_ == "csharp" ? " ? \"True\" : \"False\"" : " ? \"true\" : \"false\"");
            if (vp != nullptr && vp->prim == ir::Prim::U16 && (vp->encoding || lang_ == "java")) return target.code + " += String(Character(UnicodeScalar(UInt8(truncatingIfNeeded: " + expr(a.value).code + "))))";
            if (vp != nullptr && (vp->prim == ir::Prim::F32 || vp->prim == ir::Prim::F64)) decline("a floating-point number in text (" + where_ + "): Swift writes it its own way");
            return target.code + " += " + (vp != nullptr ? "String(" + expr(a.value).code + ")" : expr(a.value).code);
        }
        const bool wrap = tp != nullptr && integral(tp->prim) && (op == "+" || op == "-" || op == "*");
        const bool shift = op == "<<" || op == ">>";
        return target.code + " " + (wrap ? "&" : "") + op + "= " + (shift ? expr(a.value).code : coerce(a.value, a.target->type).code);
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) {
        ir::Node* x = e.expr;
        if (const auto* a = ir::get<ir::Assign>(x)) {
            hoist_ok_ = true;
            const std::string text = assign_text(*a);
            hoist_ok_ = false;
            line(text);
            return;
        }
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) {
            const auto* tp = prim_of(u->x->type);
            if (tp == nullptr || !integral(tp->prim)) decline("an increment of a value that is not an integer (" + where_ + ")");
            line(expr(u->x).code + (u->op == "++" ? " &+= 1" : " &-= 1"));
            return;
        }
        const Ex v = expr(x);
        line(ir::is<ir::New>(x) ? "_ = " + v.code : v.code);
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        line("if " + expr(i.cond).code + " {");
        braced(i.then);
        const bool has_else = std::holds_alternative<ir::Node*>(i.orelse) ? std::get<ir::Node*>(i.orelse) != nullptr : !std::get<std::vector<ir::Node*>>(i.orelse).empty();
        if (has_else) {
            line("} else {");
            braced(i.orelse);
        }
        line("}");
    }
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* v = ir::get<ir::Local>(f.var);
        if (const auto* gv = ir::get<ir::Call>(f.iterable); gv != nullptr && gv->sym && gv->sym->owner.value_or("") == "System.Enum" && gv->sym->name == "GetValues" && gv->args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(gv->args[0]); cl != nullptr) f.iterable->type = ir::array_of(cl->of);   // (Enum.GetValues(typeof(T)): the array of the constants)
        if (v == nullptr || !f.iterable->type || !std::holds_alternative<ir::ArrayType>(f.iterable->type->body)) decline("a for-each over something that is not an array (" + where_ + ")");
        const bool obj = is_class_type(std::get<ir::ArrayType>(f.iterable->type->body).elem);
        line("for " + std::string(obj ? "case let " + ident(v->sym->name) + "?" : ident(v->sym->name)) + " in " + expr(f.iterable).at(kPost) + ".a {");
        braced(f.body);
        line("}");
    }
    void stmt_of(ir::Node*, const ir::While& w) {
        line("while " + expr(w.cond).code + " {");
        braced(w.body);
        line("}");
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line("repeat {");
        braced(w.body);
        line("} while " + expr(w.cond).code);
    }
    static bool has_continue(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return std::any_of(b->stmts.begin(), b->stmts.end(), [](const ir::Node* x) { return has_continue(x); });
        const auto has = [](const ir::Suite& su) {
            if (const auto* one = std::get_if<ir::Node*>(&su)) return has_continue(*one);
            const auto& v = std::get<std::vector<ir::Node*>>(su);
            return std::any_of(v.begin(), v.end(), [](const ir::Node* x) { return has_continue(x); });
        };
        if (const auto* i = ir::get<ir::If>(s)) return has(i->then) || has(i->orelse);
        if (const auto* sw = ir::get<ir::Switch>(s))
            for (const ir::Node* c : sw->cases)
                for (const ir::Node* x : ir::get<ir::Case>(c)->body)
                    if (has_continue(x)) return true;
        return false;
    }
    void stmt_of(ir::Node*, const ir::For& f) {
        const bool cont = [&] {
            if (const auto* one = std::get_if<ir::Node*>(&f.body)) return has_continue(*one);
            const auto& v = std::get<std::vector<ir::Node*>>(f.body);
            return std::any_of(v.begin(), v.end(), [](const ir::Node* x) { return has_continue(x); });
        }();
        if (cont) decline("a for loop whose body continues (" + where_ + "): the update would be skipped in the while loop Swift needs");
        line("do {");
        ++depth_;
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) stmt(i);
            else {
                ir::ExprStmt es{i};
                stmt_of(nullptr, es);
            }
        }
        line("while " + (f.cond ? expr(f.cond).code : std::string("true")) + " {");
        ++depth_;
        suite(f.body);
        for (ir::Node* u : f.update) {
            ir::ExprStmt es{u};
            stmt_of(nullptr, es);
        }
        --depth_;
        line("}");
        --depth_;
        line("}");
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || b.value != nullptr) decline("a labelled break (" + where_ + ")");
        line("break");
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        if (c.label) decline("a labelled continue (" + where_ + ")");
        line("continue");
    }
    void stmt_of(ir::Node*, const ir::Return& r) {
        const ir::TypeP ret = cur_ret_;
        line(r.expr ? "return " + (ret && !is_void(ret) ? coerce(r.expr, ret).code : expr(r.expr).code) : "return");
    }
    static bool terminates(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s) || ir::is<ir::Continue>(s) || ir::is<ir::Break>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return !b->stmts.empty() && terminates(b->stmts.back());
        return false;
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        if (sw.lifted) decline("a switch on a nullable (" + where_ + ")");
        const Cls* en = enum_of(sw.expr->type);
        line("switch " + (en != nullptr ? expr(sw.expr).at(kPost) + ".cb_ordinal" : expr(sw.expr).code) + " {");
        bool has_default = false;
        std::vector<std::string> labels;
        bool pending_default = false;
        for (std::size_t ci = 0; ci + 1 < sw.cases.size(); ++ci)
            if (ir::get<ir::Case>(sw.cases[ci])->is_default) decline("a default that is not the last case (" + where_ + ")");   // (Swift's default is last)
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            for (ir::Node* l : c->labels) labels.push_back(en != nullptr ? std::to_string(enum_ordinal(*en, l)) : expr(l).code);
            for (const auto& [lo, hi] : c->ranges) labels.push_back(std::to_string(lo) + "..." + std::to_string(hi));
            if (c->is_default) pending_default = true;
            if (c->body.empty()) continue;
            const bool falls = !terminates(c->body.back()) && ci + 1 != sw.cases.size();   // (Swift's `fallthrough` goes to the next case's body)
            if (pending_default) {
                if (!labels.empty()) decline("a default shared with other cases (" + where_ + ")");
                line("default:");
                has_default = true;
            } else {
                line("case " + text::join(labels, ", ") + ":");
            }
            ++depth_;
            for (ir::Node* x : c->body) stmt(x);
            if (falls) line("fallthrough");
            --depth_;
            labels.clear();
            pending_default = false;
        }
        if (!has_default) {
            line("default:");
            line("    break");
        }
        line("}");
    }

    // ---- declarations
    ir::TypeP cur_ret_;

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
    // A Swift parameter is a constant: one the body assigns is shadowed by a variable of the same name.
    void copy_assigned_params(const ir::MethodDecl& md, const std::vector<ir::Node*>& stmts) {
        std::set<std::string> assigned;
        for (ir::Node* r : stmts)
            if (r != nullptr)
                for (ir::Node* n : ir::walk(r)) {
                    ir::Node* target = nullptr;
                    if (const auto* a = ir::get<ir::Assign>(n)) target = a->target;
                    else if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                    // (a field of a struct parameter is the parameter's own change: the copy is a var)
                    const ir::Node* root = target;
                    while (const auto* sel = root != nullptr ? ir::get<ir::Select>(root) : nullptr) root = sel->obj;
                    if (const auto* nm = root != nullptr ? ir::get<ir::Name>(root) : nullptr)
                        if (nm->sym->kind == ir::SymKind::Param) assigned.insert(nm->sym->name);
                }
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            if (!by_ref && assigned.contains(p->sym->name)) line("var " + ident(p->sym->name) + " = " + ident(p->sym->name));
        }
    }
    // a struct's method that changes its own fields is `mutating`
    static bool assigns_self(const std::vector<ir::Node*>& stmts) {
        for (ir::Node* r : stmts)
            if (r != nullptr)
                for (ir::Node* n : ir::walk(r)) {
                    ir::Node* target = nullptr;
                    if (const auto* a = ir::get<ir::Assign>(n)) target = a->target;
                    else if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                    const ir::Node* root = target;
                    while (const auto* sel = root != nullptr ? ir::get<ir::Select>(root) : nullptr) {
                        if (ir::is<ir::This>(sel->obj)) return true;
                        root = sel->obj;
                    }
                    if (const auto* nm = root != nullptr ? ir::get<ir::Name>(root) : nullptr)
                        if (nm->sym->kind == ir::SymKind::Field && !nm->sym->is_static) return true;
                }
        return false;
    }
    std::string params_text(const ir::MethodDecl& md) {
        std::string out;
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            out += (i ? ", " : "") + std::string("_ ") + ident(p->sym->name) + ": " + (by_ref ? "inout " : "") + ty(p->type ? p->type : p->sym->type);
        }
        return "(" + out + ")";
    }
    std::vector<ir::Node*> body_stmts(const ir::MethodDecl& md) {
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one == nullptr) return {};
            if (const auto* b = ir::get<ir::Block>(*one)) return b->stmts;
            return {*one};
        }
        return std::get<std::vector<ir::Node*>>(md.body);
    }

    // the interfaces a class implements, those they extend included
    void all_ifaces(const std::string& q, std::set<std::string>& out) const {
        for (const std::string& i : classes_.at(q).ifaces)
            if (out.insert(i).second) all_ifaces(i, out);
    }
    // a protocol declares each method; its default methods are written in each class that does not supply its own (as in D: the protocol holds no body)
    void protocol_decl(const Cls& k) {
        std::string head = "protocol " + k.sname + ": AnyObject";
        for (const std::string& i : k.ifaces) head += ", " + classes_.at(i).sname;
        line(head + " {");
        ++depth_;
        bool statics = false;
        for (const ir::Node* m : k.decl->members) {
            if (ir::is<ir::FieldDecl>(m) || ir::is<ir::Property>(m)) decline("a constant or property of the interface " + k.qname);
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr || md->kind.value_or("method") != "method") continue;
            where_ = k.qname + "." + md->name.value_or("");
            if (!md->tparams.empty() || !md->typeparams.empty() || (md->sym && md->sym->varargs)) decline("a generic or variable-argument method (" + where_ + ")");
            if (md->sym && md->sym->is_static) {
                statics = true;
                continue;
            }
            line("func " + ident(md->name.value_or("")) + params_text(*md) + (is_void(md->ret) ? "" : " -> " + ty(md->ret)));
        }
        --depth_;
        line("}");
        if (!statics) return;
        line("final class " + static_home(k) + " {");
        ++depth_;
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr || md->kind.value_or("method") != "method" || !(md->sym && md->sym->is_static)) continue;
            where_ = k.qname + "." + md->name.value_or("");
            cur_ret_ = md->ret;
            const std::vector<ir::Node*> stmts = body_stmts(*md);
            line("static func " + ident(md->name.value_or("")) + params_text(*md) + (is_void(md->ret) ? "" : " -> " + ty(md->ret)) + " {");
            ++depth_;
            copy_assigned_params(*md, stmts);
            for (ir::Node* x : stmts) stmt(x);
            --depth_;
            line("}");
        }
        --depth_;
        line("}");
    }
    static bool declares_method(const Cls& k, const std::string& name, std::size_t arity) {
        for (const ir::Node* m : k.decl->members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md != nullptr && md->kind.value_or("method") == "method" && md->name.value_or("") == name && md->params.size() == arity && !(md->sym && md->sym->is_static)) return true;
        }
        return false;
    }
    // the default methods of the interfaces a class implements, written in the class where neither it nor a base class supplies the method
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
                    if (declares_method(*c, name, md->params.size())) {
                        provided = true;
                        break;
                    }
                    if (c->base_q.empty()) break;
                }
                if (provided) continue;
                where_ = ik.qname + "." + name;
                cur_ret_ = md->ret;
                line("func " + ident(name) + params_text(*md) + (is_void(md->ret) ? "" : " -> " + ty(md->ret)) + " {");
                ++depth_;
                copy_assigned_params(*md, stmts);
                for (ir::Node* x : stmts) stmt(x);
                --depth_;
                line("}");
            }
        }
    }

    void class_decl(const Cls& k) {
        if (k.kind == "interface") return protocol_decl(k);
        const ir::ClassDecl& c = *k.decl;
        const bool is_struct = k.kind == "struct";
        std::string head = is_struct ? "struct " + k.sname : "class " + k.sname + (k.base_q.empty() ? "" : ": " + classes_.at(k.base_q).sname);
        if (!is_struct)
            for (const std::string& i : k.ifaces) head += (head.find(':') == std::string::npos ? ": " : ", ") + classes_.at(i).sname;
        line(head + " {");
        ++depth_;
        for (const ir::Node* m : c.members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                where_ = k.qname + "." + f->sym->name;
                const ir::TypeP type = f->type ? f->type : f->sym->type;
                std::string init = f->init != nullptr ? coerce(f->init, type).code : default_value(type);
                line(std::string(f->sym->is_static ? "static " : "") + "var " + field_name(f->sym->name) + ": " + ty(type) + " = " + init);
            } else if (const auto* ec = ir::get<ir::EnumConst>(m); ec != nullptr && k.kind == "enum") {
                if (ec->body != nullptr) decline("an enumeration constant with a body of its own (" + k.qname + ")");
            } else if (ir::is<ir::Property>(m) || ir::is<ir::EnumConst>(m)) {
                decline("a property or enumeration constant (" + k.qname + ")");
            }
        }
        if (k.kind == "enum") {   // the constants (made on first use, with their names and ordinals) and `values()`
            std::string all;
            std::size_t n = 0;
            line("var cb_name: String = \"\"");
            line("var cb_ordinal: Int32 = 0");
            for (const ir::Node* m : c.members)
                if (const auto* ec = ir::get<ir::EnumConst>(m)) {
                    const std::string f = field_name(ec->sym->name);
                    line("static let " + f + ": " + k.sname + " = { let o = " + k.sname + args_text(ec->args, ec->ctor) + "; o.cb_name = \"" + ec->sym->name + "\"; o.cb_ordinal = " + std::to_string(ec->value.value_or(static_cast<std::int64_t>(n))) + "; return o }()");
                    all += (n ? ", " : "") + k.sname + "." + f;
                    ++n;
                }
            arrays_ = true;
            line("static let cb_values: CBArray<" + k.sname + "?> = CBArray<" + k.sname + "?>([" + all + "] as [" + k.sname + "?])");
        }
        for (const ir::Node* m : c.members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr) continue;
            const std::string kind = md->kind.value_or("method");
            const std::string name = md->name.value_or("");
            where_ = k.qname + "." + name;
            if (kind == "static_init") decline("a static initialiser (" + k.qname + ")");
            if (kind == "init" || kind == "get" || kind == "set") continue;
            if (!md->tparams.empty() || !md->typeparams.empty() || (md->sym && md->sym->varargs)) decline("a generic or variable-argument method (" + where_ + ")");
            if (has_mod(md->mods, "operator") || has_mod(md->mods, "iterator") || has_mod(md->mods, "async")) decline("an operator, iterator or async method (" + where_ + ")");
            std::vector<ir::Node*> stmts = body_stmts(*md);
            cur_ret_ = md->ret;
            if (kind == "ctor") {
                if (is_struct && md->params.empty()) continue;
                if (is_struct) {   // (a struct with an initialiser of its own has no default or memberwise one: the empty one is written too)
                    line("init() {}");
                    line("init" + params_text(*md) + " {");
                    ++depth_;
                    copy_assigned_params(*md, stmts);
                    for (ir::Node* x : stmts) stmt(x);
                    --depth_;
                    line("}");
                    continue;
                }
                bool convenience = false;
                std::string first;
                std::size_t from = 0;
                if (!stmts.empty())
                    if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                        from = 1;
                        convenience = cc->kind.value_or("").starts_with("this");
                        const std::string args = args_text(cc->args, cc->sym);
                        if (convenience) first = "self.init" + args;
                        else if (!k.base_q.empty()) first = "super.init" + args;
                    }
                line(std::string(convenience ? "convenience " : "") + (k.base_q.empty() || convenience ? "" : "") + "init" + params_text(*md) + " {");
                ++depth_;
                if (!first.empty()) line(first);
                copy_assigned_params(*md, stmts);
                for (std::size_t i = from; i < stmts.size(); ++i) stmt(stmts[i]);
                --depth_;
                line("}");
                continue;
            }
            const bool fn = !is_void(md->ret);
            const bool is_static = md->sym && md->sym->is_static;
            std::string mhead = std::string(is_static ? "static " : "");
            if (is_struct && !is_static && assigns_self(stmts)) mhead += "mutating ";
            if (!is_static && !k.base_q.empty()) {
                const bool ov = k.lang == "csharp" ? has_mod(md->mods, "override") : overrides(k, name, md->params.size());
                if (!ov && overrides(k, name, md->params.size())) decline("the method " + k.qname + "." + name + " hides one of its base class (Swift can only override)");
                if (ov) mhead += "override ";
            }
            line(mhead + "func " + ident(name) + params_text(*md) + (fn ? " -> " + ty(md->ret) : "") + " {");
            ++depth_;
            if (has_mod(md->mods, "abstract") && stmts.empty()) line("fatalError(\"abstract\")");
            copy_assigned_params(*md, stmts);
            for (ir::Node* s : stmts) stmt(s);
            --depth_;
            line("}");
        }
        if (!is_struct) default_copies(k);
        --depth_;
        line("}");
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Emitter emitter(units);
    return emitter.run();
}

std::optional<std::filesystem::path> find_swiftc() {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto env = fs::get_env("CB_SWIFTC"); env && is_file(fs::from_text(*env))) return fs::from_text(*env);
    if (const auto root = toolfind::in_toolchains("swift/LocalApp/Programs/Swift/Toolchains")) {
        std::error_code ec;
        for (stdfs::directory_iterator v(*root, ec), end; !ec && v != end; v.increment(ec))
            if (is_file(v->path() / "usr" / "bin" / "swiftc.exe")) return v->path() / "usr" / "bin" / "swiftc.exe";
    }
    if (const auto path = fs::get_env("PATH"))
        for (const std::string_view dir : text::split(*path, ';'))
            if (!dir.empty() && is_file(fs::from_text(dir) / "swiftc.exe")) return fs::from_text(dir) / "swiftc.exe";
    return std::nullopt;
}

std::optional<Environment> find_environment() {
    namespace stdfs = std::filesystem;
    const auto swiftc = find_swiftc();
    if (!swiftc) return std::nullopt;
    Environment e;
    e.swiftc = *swiftc;
    const stdfs::path bin = swiftc->parent_path();                      // <Swift>/Toolchains/<v>/usr/bin
    const stdfs::path swift_root = bin.parent_path().parent_path().parent_path().parent_path();   // <Swift>
    std::error_code ec;
    for (stdfs::directory_iterator v(swift_root / "Platforms", ec), end; !ec && v != end; v.increment(ec)) {
        const stdfs::path sdk = v->path() / "Windows.platform" / "Developer" / "SDKs" / "Windows.sdk";
        if (stdfs::exists(sdk, ec)) e.sdk = sdk;
    }
    // the runtime's DLLs: those the runtime package unpacked beside the toolchain's own (a folder per library under usr/bin)
    e.path = fs::to_text(bin);
    for (stdfs::directory_iterator d(bin, ec), end; !ec && d != end; d.increment(ec))
        if (d->is_directory(ec)) e.path += ";" + fs::to_text(d->path());
    for (stdfs::path up = swift_root; !up.empty() && up != up.parent_path(); up = up.parent_path())
        if (up.filename() == "swift" && stdfs::exists(up / "swiftCore.dll", ec)) {
            e.path += ";" + fs::to_text(up);
            break;
        }
    if (const auto vc = fs::get_env("CB_VCVARS"); vc) e.vcvars = fs::from_text(*vc);
    else e.vcvars = "C:/Program Files/Microsoft Visual Studio/18/Community/VC/Auxiliary/Build/vcvars64.bat";
    return e.sdk.empty() ? std::nullopt : std::optional<Environment>(e);
}

}  // namespace cb::translate::backends::swift_l2
