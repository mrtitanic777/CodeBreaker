// cb-unity: alone
// translate/backends/vbnet_l2.cpp -- see vbnet_l2.hpp.
#include "translate/backends/vbnet_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>

#include "core/text.hpp"

namespace cb::translate::backends::vbnet_l2 {

namespace {

// VB operator precedence (higher binds tighter).
constexpr int kOr = 0, kAnd = 1, kNot = 2, kCmp = 3, kShift = 4, kConcat = 5, kAdd = 6, kMod = 7, kIntDiv = 8, kMul = 9, kNeg = 10, kPow = 11, kAtom = 12;

struct Ex {
    std::string code;
    int prec = kAtom;
    std::string at(int min) const { return prec >= min ? code : "(" + code + ")"; }
};

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }

bool is_keyword(const std::string& n) {
    static const std::set<std::string> words = {
        "addhandler", "addressof", "alias", "and", "andalso", "as", "boolean", "byref", "byte", "byval", "call", "case", "catch", "cbool", "cbyte", "cchar", "cdate",
        "cdbl", "cdec", "char", "cint", "class", "clng", "cobj", "const", "continue", "csbyte", "cshort", "csng", "cstr", "ctype", "cuint", "culng", "cushort", "date",
        "decimal", "declare", "default", "delegate", "dim", "directcast", "do", "double", "each", "else", "elseif", "end", "endif", "enum", "erase", "error", "event",
        "exit", "false", "finally", "for", "friend", "function", "get", "gettype", "getxmlnamespace", "global", "gosub", "goto", "handles", "if", "implements",
        "imports", "in", "inherits", "integer", "interface", "is", "isnot", "let", "lib", "like", "long", "loop", "me", "mod", "module", "mustinherit",
        "mustoverride", "mybase", "myclass", "namespace", "narrowing", "new", "next", "not", "nothing", "notinheritable", "notoverridable", "object", "of", "on",
        "operator", "option", "optional", "or", "orelse", "overloads", "overridable", "overrides", "paramarray", "partial", "private", "property", "protected",
        "public", "raiseevent", "readonly", "redim", "rem", "removehandler", "resume", "return", "sbyte", "select", "set", "shadows", "shared", "short", "single",
        "static", "step", "stop", "string", "structure", "sub", "synclock", "then", "throw", "to", "true", "try", "trycast", "typeof", "uinteger", "ulong", "ushort",
        "using", "variant", "wend", "when", "while", "widening", "with", "withevents", "writeonly", "xor"};
    return words.contains(text::lower(n));
}
std::string ident(const std::string& n) { return is_keyword(n) ? "[" + n + "]" : n; }

const ir::ClassType* class_type_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_string_name(const std::string& n) { return n == "java.lang.String" || n == "System.String"; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_type_of(t);
    return c != nullptr && is_string_name(c->name);
}
bool integral(ir::Prim p) { return p != ir::Prim::Bool && p != ir::Prim::F32 && p != ir::Prim::F64 && p != ir::Prim::F80; }
bool has_mod(const std::vector<std::string>& mods, const char* m) { return std::find(mods.begin(), mods.end(), m) != mods.end(); }

// Java's library exceptions as .NET's.
std::string java_exception(const std::string& n) {
    static const std::map<std::string, std::string> t = {{"java.lang.Exception", "System.Exception"},
                                                         {"java.lang.RuntimeException", "System.Exception"},
                                                         {"java.lang.Throwable", "System.Exception"},
                                                         {"java.lang.IllegalStateException", "System.InvalidOperationException"},
                                                         {"java.lang.IllegalArgumentException", "System.ArgumentException"},
                                                         {"java.lang.UnsupportedOperationException", "System.NotSupportedException"},
                                                         {"java.lang.ArithmeticException", "System.DivideByZeroException"},
                                                         {"java.lang.ArrayIndexOutOfBoundsException", "System.IndexOutOfRangeException"},
                                                         {"java.lang.NullPointerException", "System.NullReferenceException"},
                                                         {"java.lang.ClassCastException", "System.InvalidCastException"}};
    const auto it = t.find(n);
    return it == t.end() ? std::string() : it->second;
}

struct Cls {
    const ir::ClassDecl* decl = nullptr;
    std::string qname, lang, kind;
    std::string base_q;
    std::vector<std::string> ifaces;
};

class Emitter {
public:
    explicit Emitter(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> run() {
        collect();
        std::string out = "Option Explicit On\nOption Strict On\nOption Infer On\nOption Compare Binary\n\n";
        for (ir::Node* node : units_) {
            const auto* u = ir::get<ir::Unit>(node);
            if (u == nullptr) continue;
            lang_ = u->lang.value_or("java");
            const bool ns = u->package && !u->package->empty();
            if (ns) out += "Namespace " + *u->package + "\n";
            body_.clear();
            depth_ = 0;
            for (ir::Node* t : u->types) {
                class_decl(t, nullptr);
                body_ += "\n";
            }
            out += body_;
            if (ns) out += "End Namespace\n";
        }
        return {{"Program.vb", out}};
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, Cls> classes_;
    std::set<std::string> member_names_;
    std::string lang_ = "java";
    std::string body_;
    int depth_ = 0;

    // ---- the current routine
    std::set<std::string> used_;
    std::vector<std::string> pre_;
    int temps_ = 0;
    std::string where_;
    std::vector<std::string> loops_;      // "While", "For" or "Do": what Exit and Continue name
    bool in_cond_ = false;
    const Cls* owner_ = nullptr;
    // The routine's variables: a Java scope (the routine, a block, a for, a for-each, a catch, a lambda) maps each of its names to
    // the name written; the VB blocks open at each depth hold the names declared in them (and in the blocks closed inside them).
    // Java scopes a for loop's variable to the loop, VB's While needs it declared before, in the enclosing block: a name already
    // there (VB compares names without case) is written with _2, _3 ... (a second `for (int i ...)` in one method)
    std::vector<std::map<std::string, std::string>> scopes_;
    std::vector<std::set<std::string>> vb_blocks_;

    void line(const std::string& s) {
        body_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        body_ += s;
        body_ += '\n';
    }
    void flush_pre() {
        std::vector<std::string> pre = std::move(pre_);
        pre_.clear();
        for (const std::string& p : pre) line(p);
    }

    // ---- the program's classes
    void gather(const ir::ClassDecl& c, const std::string& lang) {
        Cls k;
        k.decl = &c;
        k.qname = c.qname.value_or(c.name.value_or("X"));
        k.lang = lang;
        k.kind = c.kind.value_or("class");
        classes_[k.qname] = k;
        for (const ir::Node* m : c.members) {
            if (const auto* inner = ir::get<ir::ClassDecl>(m)) gather(*inner, lang);
            if (const auto* md = ir::get<ir::MethodDecl>(m)) member_names_.insert(text::lower(md->name.value_or(md->sym ? md->sym->name : "")));
            if (const auto* p = ir::get<ir::Property>(m)) member_names_.insert(text::lower(p->sym->name));
        }
        member_names_.insert(text::lower(c.name.value_or(simple(k.qname))));
    }
    static std::string simple(const std::string& q) {
        const std::size_t d = q.rfind('.');
        return d == std::string::npos ? q : q.substr(d + 1);
    }
    void collect() {
        for (ir::Node* node : units_)
            if (const auto* u = ir::get<ir::Unit>(node))
                for (ir::Node* t : u->types)
                    if (const auto* c = ir::get<ir::ClassDecl>(t)) gather(*c, u->lang.value_or("java"));
        for (auto& [q, k] : classes_) {
            const ir::ClassDecl& c = *k.decl;
            if (const auto* e = class_type_of(c.extends); e != nullptr && classes_.contains(e->name)) {
                if (k.kind == "interface") k.ifaces.push_back(e->name);
                else k.base_q = e->name;
            }
            for (const ir::TypeP& i : c.implements)
                if (const auto* ic = class_type_of(i); ic != nullptr && classes_.contains(ic->name)) k.ifaces.push_back(ic->name);
        }
    }
    const Cls* find_class(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() ? nullptr : &it->second;
    }

    // ---- types
    std::string type_args(const std::vector<ir::TypeP>& args) {
        if (args.empty()) return {};
        std::string out = "(Of ";
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + ty(args[i]);
        return out + ")";
    }

    bool is_char(const ir::TypeP& t) const {
        const auto* p = prim_of(t);
        return p != nullptr && p->prim == ir::Prim::U16 && (p->encoding.has_value() || lang_ == "java");
    }

    std::string ty(const ir::TypeP& t) {
        if (!t) return "Object";
        const auto& body = t->body;
        if (const auto* p = std::get_if<ir::PrimType>(&body)) {
            if (is_char(t)) return "Char";
            switch (p->prim) {
                case ir::Prim::Bool: return "Boolean";
                case ir::Prim::I8: return "SByte";
                case ir::Prim::I16: return "Short";
                case ir::Prim::I32: return "Integer";
                case ir::Prim::I64: return "Long";
                case ir::Prim::U8: return "Byte";
                case ir::Prim::U16: return "UShort";
                case ir::Prim::U32: return "UInteger";
                case ir::Prim::U64: return "ULong";
                case ir::Prim::F32: return "Single";
                case ir::Prim::F64: return "Double";
                default: decline("the type " + ir::to_text(*t) + " has no VB.NET form");
            }
        }
        if (std::holds_alternative<ir::VoidType>(body)) return "";
        if (std::holds_alternative<ir::NullType>(body)) return "Object";
        if (const auto* v = std::get_if<ir::TypeVarType>(&body)) return v->name;
        if (const auto* a = std::get_if<ir::ArrayType>(&body)) {
            std::string commas(a->rank > 1 ? a->rank - 1 : 0, ',');
            return ty(a->elem) + "(" + commas + ")";
        }
        if (const auto* c = std::get_if<ir::ClassType>(&body)) {
            if (is_string_name(c->name)) return "String";
            if (c->name == "java.lang.Object" || c->name == "System.Object") return "Object";
            if (lang_ == "java") {
                if (const std::string e = java_exception(c->name); !e.empty()) return e;
                if (c->name.starts_with("java.") && !classes_.contains(c->name)) decline("the Java library type " + c->name + " has no VB.NET form yet");
            }
            return qualified(c->name) + type_args(c->args);
        }
        decline("the type " + ir::to_text(*t) + " has no VB.NET form");
    }
    std::string qualified(const std::string& name) {
        std::string out;
        for (const std::string_view part : text::split(name, '.')) out += (out.empty() ? "" : ".") + ident(std::string(part));
        return out;
    }

    // ---- names
    std::string local_name(const std::string& n) {
        std::string base = member_names_.contains(text::lower(n)) || classes_.contains(n) ? n + "_" : n;
        return ident(base);
    }
    static std::string field_name(const std::string& n) { return "f_" + n; }

    std::string temp(const ir::TypeP& type, const std::string& init) {
        std::string n;
        do n = "tmp_" + std::to_string(++temps_);
        while (used_.contains(n));
        used_.insert(n);
        pre_.push_back("Dim " + n + " As " + ty(type) + " = " + init);
        return n;
    }

    // ---- literals
    std::string string_literal(const std::string& s) {
        std::string out;
        std::string run;
        const auto flush = [&] {
            if (!run.empty()) out += (out.empty() ? "" : " & ") + std::string("\"") + run + "\"";
            run.clear();
        };
        for (std::size_t i = 0; i < s.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == '"') run += "\"\"";
            else if (c >= 0x20 && c != 0x7f) run += static_cast<char>(c);
            else {
                flush();
                out += (out.empty() ? "" : " & ") + std::string("ChrW(") + std::to_string(c) + ")";
            }
        }
        flush();
        return out.empty() ? "\"\"" : (out.find(" & ") != std::string::npos ? "(" + out + ")" : out);
    }

    // ---- expressions
    static bool pure(ir::Node* n) {
        if (n == nullptr) return true;
        if (ir::is<ir::Lit>(n) || ir::is<ir::Name>(n) || ir::is<ir::This>(n) || ir::is<ir::TypeName>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return pure(s->obj);
        if (const auto* i = ir::get<ir::Index>(n)) {
            const auto* one = std::get_if<ir::Node*>(&i->index);
            return pure(i->arr) && one != nullptr && pure(*one);
        }
        if (const auto* b = ir::get<ir::Binary>(n)) return pure(b->left) && pure(b->right);
        if (const auto* p = ir::get<ir::Paren>(n)) return pure(p->x);
        if (const auto* c = ir::get<ir::Cast>(n)) return pure(c->x);
        return false;
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no VB.NET form yet (" + where_ + ")"); }

    // `x` as a value of the type `to`, widening a narrower integer the way C# does before it does arithmetic.
    Ex widened(ir::Node* x, const ir::TypeP& to) {
        const Ex e = expr(x);
        const auto* tp = prim_of(to);
        const auto* xp = prim_of(x->type);
        if (tp == nullptr || xp == nullptr || tp->prim == xp->prim || !integral(tp->prim) || !integral(xp->prim) || is_char(x->type) || is_char(to)) return e;
        return {"CType(" + e.code + ", " + ty(to) + ")", kAtom};
    }

    Ex int_literal(std::int64_t value, const ir::TypeP& type) {
        const auto* p = prim_of(type);
        if (is_char(type)) return {"ChrW(" + std::to_string(value) + ")", kAtom};
        if (p != nullptr) {
            std::int64_t w = value;
            switch (p->prim) {
                case ir::Prim::I8: w = static_cast<std::int8_t>(w); break;
                case ir::Prim::U8: w = static_cast<std::uint8_t>(w); break;
                case ir::Prim::I16: w = static_cast<std::int16_t>(w); break;
                case ir::Prim::U16: w = static_cast<std::uint16_t>(w); break;
                case ir::Prim::I32: w = static_cast<std::int32_t>(w); break;
                case ir::Prim::U32: w = static_cast<std::uint32_t>(w); break;
                default: break;
            }
            const std::string v = std::to_string(w);
            switch (p->prim) {
                case ir::Prim::I64: return {w == std::numeric_limits<std::int64_t>::min() ? "Long.MinValue" : v + "L", w < 0 ? kNeg : kAtom};
                case ir::Prim::I32: return {w == -2147483647 - 1 ? "Integer.MinValue" : v, w < 0 ? kNeg : kAtom};
                case ir::Prim::U32: return {v + "UI", kAtom};
                case ir::Prim::U64: return {std::to_string(static_cast<std::uint64_t>(value)) + "UL", kAtom};
                case ir::Prim::I16: return {"CShort(" + v + ")", kAtom};
                case ir::Prim::U16: return {"CUShort(" + v + ")", kAtom};
                case ir::Prim::I8: return {"CSByte(" + v + ")", kAtom};
                case ir::Prim::U8: return {"CByte(" + v + ")", kAtom};
                case ir::Prim::F32: return {v + ".0F", w < 0 ? kNeg : kAtom};
                case ir::Prim::F64: return {v + ".0", w < 0 ? kNeg : kAtom};
                default: break;
            }
        }
        return {std::to_string(value), value < 0 ? kNeg : kAtom};
    }

    // the value of an integer constant (a literal, or a negated one), where the node is one
    static std::optional<std::int64_t> constant_int(const ir::Node* n) {
        if (const auto* l = ir::get<ir::Lit>(n))
            if (const auto* i = std::get_if<std::int64_t>(&l->value)) return *i;
        if (const auto* p = ir::get<ir::Paren>(n)) return constant_int(p->x);
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "-")
            if (const auto v = constant_int(u->x)) return -*v;
        return std::nullopt;
    }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (std::holds_alternative<std::monostate>(l.value)) return {"Nothing", kAtom};
        if (const auto* b = std::get_if<bool>(&l.value)) return {*b ? "True" : "False", kAtom};
        const auto* p = prim_of(n->type);
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) return int_literal(*i, n->type);
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return {std::to_string(*u) + (p != nullptr && p->prim == ir::Prim::U32 ? "UI" : "UL"), kAtom};
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (std::isnan(*d) || std::isinf(*d)) decline("a floating-point NaN or infinity (" + where_ + ")");
            std::string s = std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            if (p != nullptr && p->prim == ir::Prim::F32) s += "F";
            return {s, *d < 0 ? kNeg : kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) {
            if (is_char(n->type)) {
                if (s->empty()) decline("an empty character literal");
                return {"ChrW(" + std::to_string(static_cast<unsigned char>((*s)[0])) + ")", kAtom};
            }
            return {string_literal(*s), kAtom};
        }
        decline("a literal of a kind with no VB.NET form");
    }

    Ex expr_of(ir::Node*, const ir::Paren& p) { return {"(" + expr(p.x).code + ")", kAtom}; }
    Ex expr_of(ir::Node*, const ir::This&) { return {"Me", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Super&) { return {"MyBase", kAtom}; }
    Ex expr_of(ir::Node* n, const ir::TypeName&) { return {ty(n->type), kAtom}; }

    Ex expr_of(ir::Node*, const ir::Name& n) {
        switch (n.sym->kind) {
            case ir::SymKind::Local:
            case ir::SymKind::Param: return {var(n.sym->name), kAtom};
            case ir::SymKind::Field: return {field_name(n.sym->name), kAtom};
            default: decline("the name " + n.sym->name + " (" + std::string(ir::to_text(n.sym->kind)) + ") has no VB.NET form (" + where_ + ")");
        }
    }

    std::string member(const ir::SymP& s) {
        const bool own = classes_.contains(s->owner.value_or(""));
        if (s->kind == ir::SymKind::Field && own && !has_mod(s->flags, "const")) return field_name(s->name);
        return ident(s->name);
    }

    Ex expr_of(ir::Node*, const ir::Select& s) {
        const std::string owner = s.sym->owner.value_or("");
        if (lang_ == "java") {
            if (owner == "java.lang.Integer" && (s.sym->name == "MAX_VALUE" || s.sym->name == "MIN_VALUE")) return {s.sym->name == "MAX_VALUE" ? "Integer.MaxValue" : "Integer.MinValue", kAtom};
            if (owner == "java.lang.Long" && (s.sym->name == "MAX_VALUE" || s.sym->name == "MIN_VALUE")) return {s.sym->name == "MAX_VALUE" ? "Long.MaxValue" : "Long.MinValue", kAtom};
            if (owner.starts_with("java.") && !classes_.contains(owner)) decline("the Java library member " + owner + "." + s.sym->name + " has no VB.NET form yet (" + where_ + ")");
        }
        if (ir::is<ir::TypeName>(s.obj)) {
            const std::string q = ty(s.obj->type);
            return {q + "." + member(s.sym), kAtom};
        }
        return {expr(s.obj).at(kAtom) + "." + member(s.sym), kAtom};
    }

    Ex expr_of(ir::Node*, const ir::Length& l) { return {expr(l.arr).at(kAtom) + ".Length", kAtom}; }

    Ex expr_of(ir::Node*, const ir::Index& i) {
        if (i.sym) decline("an indexer the program defines (" + where_ + ")");
        std::string idx;
        if (const auto* one = std::get_if<ir::Node*>(&i.index)) idx = expr(*one).code;
        else
            for (ir::Node* x : std::get<std::vector<ir::Node*>>(i.index)) idx += (idx.empty() ? "" : ", ") + expr(x).code;
        return {expr(i.arr).at(kAtom) + "(" + idx + ")", kAtom};
    }

    std::string conv_name(const ir::TypeP& to) {
        const auto* p = prim_of(to);
        if (p == nullptr) return {};
        switch (p->prim) {
            case ir::Prim::I8: return "CSByte";
            case ir::Prim::I16: return "CShort";
            case ir::Prim::I32: return "CInt";
            case ir::Prim::I64: return "CLng";
            case ir::Prim::U8: return "CByte";
            case ir::Prim::U16: return "CUShort";
            case ir::Prim::U32: return "CUInt";
            case ir::Prim::U64: return "CULng";
            case ir::Prim::F32: return "CSng";
            case ir::Prim::F64: return "CDbl";
            case ir::Prim::Bool: return "CBool";
            default: return {};
        }
    }

    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        const ir::TypeP& to = n->type;
        const ir::TypeP& from = c.x->type;
        if (c.implicit || (to && from && *to == *from)) return expr(c.x);
        if (c.overflow && *c.overflow == ir::Overflow::Trap) decline("a checked conversion (" + where_ + ")");
        if (const auto v = constant_int(c.x); v && prim_of(to) != nullptr && integral(prim_of(to)->prim) && !is_char(to) && !is_char(from)) return int_literal(*v, to);
        const Ex x = expr(c.x);
        if (c.conv && *c.conv == ir::ConvKind::TryCast) return {"TryCast(" + x.code + ", " + ty(to) + ")", kAtom};
        if (c.conv && (*c.conv == ir::ConvKind::Box)) return {"CObj(" + x.code + ")", kAtom};
        const auto* tp = prim_of(to);
        const auto* fp = prim_of(from);
        if (tp != nullptr) {
            if (is_char(to) && fp != nullptr && integral(fp->prim)) return {"ChrW(" + x.code + ")", kAtom};
            if (fp != nullptr && is_char(from) && integral(tp->prim)) return {conv_name(to) + "(AscW(" + x.code + "))", kAtom};
            if (is_char(to) || is_char(from)) decline("a conversion between a character and " + (fp ? std::string(ir::to_text(fp->prim)) : std::string("another type")) + " (" + where_ + ")");
            const std::string conv = conv_name(to);
            if (conv.empty()) decline("a conversion to " + ir::to_text(*to) + " (" + where_ + ")");
            if (integral(tp->prim) && fp != nullptr && !integral(fp->prim)) return {conv + "(Math.Truncate(" + x.code + "))", kAtom};   // (CInt rounds; a cast truncates)
            return {conv + "(" + x.code + ")", kAtom};
        }
        if (const auto* tc = class_type_of(to); tc != nullptr || std::holds_alternative<ir::ArrayType>(to->body)) {
            if (fp != nullptr) return {"CObj(" + x.code + ")", kAtom};   // (boxing)
            return {"CType(" + x.code + ", " + ty(to) + ")", kAtom};
        }
        decline("a conversion to " + (to ? ir::to_text(*to) : std::string("?")) + " (" + where_ + ")");
    }

    Ex expr_of(ir::Node*, const ir::InstanceOf& i) {
        if (i.binding != nullptr) decline("a type test with a pattern variable (" + where_ + ")");
        return {"TypeOf " + expr(i.x).at(kAtom) + " Is " + ty(i.test), kCmp};
    }

    bool reference_type(const ir::TypeP& t) const {
        if (!t) return false;
        if (std::holds_alternative<ir::NullType>(t->body) || std::holds_alternative<ir::ArrayType>(t->body)) return true;
        const auto* c = class_type_of(t);
        return c != nullptr && !is_string_name(c->name) && !(classes_.contains(c->name) && (classes_.at(c->name).kind == "struct" || classes_.at(c->name).kind == "enum"));
    }

    Ex binary(const std::string& op, ir::Node* l, ir::Node* r, const ir::TypeP& result) {
        if (op == "&&" || op == "||") {
            const Ex a = expr(l);
            const std::size_t mid = pre_.size();
            const Ex b = expr(r);
            if (pre_.size() != mid) decline("a temporary needed on the right of " + op + " (" + where_ + ")");
            const int level = op == "&&" ? kAnd : kOr;
            return {a.at(level) + (op == "&&" ? " AndAlso " : " OrElse ") + b.at(level + 1), level};
        }
        if (op == "==" || op == "!=") {
            const bool refs = reference_type(l->type) || reference_type(r->type);
            const bool eq = op == "==";
            const Ex a = expr(l), b = expr(r);
            if (refs) return {a.at(kShift) + (eq ? " Is " : " IsNot ") + b.at(kShift), kCmp};
            return {a.at(kShift) + (eq ? " = " : " <> ") + b.at(kShift), kCmp};
        }
        if (op == "<" || op == "<=" || op == ">" || op == ">=") {
            const Ex a = expr(l), b = expr(r);
            return {a.at(kShift) + " " + op + " " + b.at(kShift), kCmp};
        }
        if (is_string(result) && op == "+") return {strof(l).at(kConcat) + " & " + strof(r).at(kConcat + 1), kConcat};
        if (op == "<<" || op == ">>") {
            const Ex a = widened(l, result), b = expr(r);
            return {a.at(kShift) + " " + op + " " + b.at(kShift + 1), kShift};
        }
        if (op == ">>>") decline("an unsigned shift to the right of a signed value (" + where_ + ")");
        const bool boolean = prim_of(result) != nullptr && prim_of(result)->prim == ir::Prim::Bool;
        if (boolean && (op == "&" || op == "|" || op == "^")) {
            const Ex a = expr(l), b = expr(r);
            const char* o = op == "&" ? " And " : op == "|" ? " Or " : " Xor ";
            const int level = op == "&" ? kAnd : kOr;
            return {a.at(level) + o + b.at(level + 1), level};
        }
        if (is_char(l->type) || is_char(r->type)) decline("arithmetic on characters (" + where_ + ")");
        const Ex a = widened(l, result), b = widened(r, result);
        const bool fl = prim_of(result) != nullptr && !integral(prim_of(result)->prim);
        if (op == "+") return {a.at(kAdd) + " + " + b.at(kAdd + 1), kAdd};
        if (op == "-") return {a.at(kAdd) + " - " + b.at(kAdd + 1), kAdd};
        if (op == "*") return {a.at(kMul) + " * " + b.at(kMul + 1), kMul};
        if (op == "/") return fl ? Ex{a.at(kMul) + " / " + b.at(kMul + 1), kMul} : Ex{a.at(kIntDiv) + " \\ " + b.at(kIntDiv + 1), kIntDiv};
        if (op == "%") return {a.at(kMod) + " Mod " + b.at(kMod + 1), kMod};
        if (op == "&") return {a.at(kAnd) + " And " + b.at(kAnd + 1), kAnd};
        if (op == "|") return {a.at(kOr) + " Or " + b.at(kOr + 1), kOr};
        if (op == "^") return {a.at(kOr) + " Xor " + b.at(kOr + 1), kOr};
        decline("the operator " + op + " has no VB.NET form (" + where_ + ")");
    }

    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + where_ + ")");
        if ((b.op == "+" || b.op == "-" || b.op == "*") && prim_of(n->type) != nullptr && integral(prim_of(n->type)->prim) && !is_char(n->type)) {
            const auto x = constant_int(b.left), y = constant_int(b.right);
            if (x && y) {
                const auto ux = static_cast<std::uint64_t>(*x), uy = static_cast<std::uint64_t>(*y);
                return int_literal(static_cast<std::int64_t>(b.op == "+" ? ux + uy : b.op == "-" ? ux - uy : ux * uy), n->type);
            }
        }
        return binary(b.op, b.left, b.right, n->type);
    }

    Ex expr_of(ir::Node* n, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") {
            if (!pure(u.x)) decline("an increment of something with effects (" + where_ + ")");
            const Ex x = expr(u.x);
            if (u.postfix) {
                const std::string t = temp(n->type, x.code);
                pre_.push_back(step_text(u.x, u.op == "++"));
                return {t, kAtom};
            }
            pre_.push_back(step_text(u.x, u.op == "++"));
            return x;
        }
        const Ex x = expr(u.x);
        if (u.op == "!" || u.op == "~") return {"Not " + x.at(kNot), kNot};
        if (u.op == "-") return {"-" + x.at(kNeg), kNeg};
        if (u.op == "+") return x;
        decline("the unary operator " + u.op + " has no VB.NET form (" + where_ + ")");
    }

    // a value as text, in the source language's way
    Ex strof(ir::Node* n) {
        if (const auto* p = ir::get<ir::Paren>(n)) return strof(p->x);
        const ir::TypeP& t = n->type;
        if (const auto* c = ir::get<ir::Concat>(n)) return concat(c->parts);
        if (lang_ == "java") {
            if (const auto* p = prim_of(t); p != nullptr) {
                if (p->prim == ir::Prim::Bool) return {"If(" + expr(n).code + ", \"true\", \"false\")", kAtom};
                if (!integral(p->prim)) decline("a floating-point number in text (" + where_ + "): Java and .NET write it differently");
            }
        }
        const Ex e = expr(n);
        if (is_string(t) || is_char(t)) return e;
        if (const auto* p = prim_of(t); p != nullptr && p->prim == ir::Prim::Bool) return {"CStr(" + e.code + ")", kAtom};
        return {"CStr(" + e.code + ")", kAtom};
    }
    Ex concat(const std::vector<ir::Node*>& parts) {
        std::string out;
        for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? " & " : "") + strof(parts[i]).at(kConcat + 1);
        return {out.empty() ? "\"\"" : out, kConcat};
    }
    Ex expr_of(ir::Node*, const ir::Concat& c) { return concat(c.parts); }

    Ex expr_of(ir::Node*, const ir::Cond& c) {
        const Ex cond = expr(c.cond), a = expr(c.then), b = expr(c.orelse);
        return {"If(" + cond.code + ", " + a.code + ", " + b.code + ")", kAtom};
    }

    Ex expr_of(ir::Node*, const ir::Default&) { return {"Nothing", kAtom}; }

    Ex expr_of(ir::Node* n, const ir::NewArray& a) {
        const auto* at = n->type ? std::get_if<ir::ArrayType>(&n->type->body) : nullptr;
        std::string elem = ty(a.elem);
        if (a.dims.empty() && !a.init.empty()) {
            std::string items;
            for (std::size_t i = 0; i < a.init.size(); ++i) items += (i ? ", " : "") + expr(a.init[i]).code;
            return {"New " + elem + "() {" + items + "}", kAtom};
        }
        if (a.dims.empty()) decline("an array with neither a size nor elements (" + where_ + ")");
        std::string dims;
        for (std::size_t i = 0; i < a.dims.size(); ++i) dims += (i ? ", " : "") + expr(a.dims[i]).at(kAdd) + " - 1";
        // an array of arrays: New T(n - 1)() {}
        const ir::TypeP elem_type = at != nullptr ? at->elem : a.elem;
        if (const auto* ea = elem_type ? std::get_if<ir::ArrayType>(&elem_type->body) : nullptr; ea != nullptr) return {"New " + ty(ea->elem) + "(" + dims + ")() {}", kAtom};
        return {"New " + elem + "(" + dims + ") {}", kAtom};
    }

    std::string args_text(const std::vector<ir::Node*>& args) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + expr(args[i]).code;
        return "(" + out + ")";
    }

    Ex expr_of(ir::Node* n, const ir::New& nw) {
        if (nw.body != nullptr) decline("an anonymous class (" + where_ + ")");
        if (nw.outer != nullptr) decline("an inner class instance with an enclosing object (" + where_ + ")");
        return {"New " + ty(n->type) + args_text(nw.args), kAtom};
    }

    Ex expr_of(ir::Node*, const ir::Assign& a) {
        if (!pure(a.target)) decline("an assignment of which the value is used, to something with effects (" + where_ + ")");
        pre_.push_back(assign_text(a));
        return expr(a.target);
    }

    Ex expr_of(ir::Node*, const ir::Lambda& l) {
        const Scope scope(scopes_);
        std::string params;
        for (std::size_t i = 0; i < l.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(l.params[i]);
            params += (i ? ", " : "") + declare(p->sym->name) + " As " + ty(p->type ? p->type : p->sym->type);
        }
        const bool value = l.ret && !std::holds_alternative<ir::VoidType>(l.ret->body);
        if (const auto* blk = ir::get<ir::Block>(l.body)) {
            if (!l.ret) decline("a lambda with a block and no stated result type (" + where_ + ")");
            std::string out = std::string(value ? "Function(" : "Sub(") + params + ")" + (value ? " As " + ty(l.ret) : "") + "\n";
            const std::string saved = std::move(body_);
            body_.clear();
            const int d = depth_;
            depth_ = d + 1;
            for (ir::Node* s : blk->stmts) stmt(s);
            out += body_;
            depth_ = d;
            body_ = saved;
            out += std::string(static_cast<std::size_t>(depth_) * 4, ' ') + (value ? "End Function" : "End Sub");
            return {out, kAtom};
        }
        const Ex e = expr(l.body);
        return {std::string(value || !l.ret ? "Function(" : "Sub(") + params + ") " + e.code, kAtom};
    }

    Ex expr_of(ir::Node* n, const ir::Call& c) {
        if (c.form == ir::CallForm::Indirect) decline("a call through a function pointer (" + where_ + ")");
        if (!c.sym) decline("a call with no symbol");
        if (const auto lib = java_call(n, c)) return *lib;
        if (c.sym->varargs && !classes_.contains(c.sym->owner.value_or(""))) {
            // a library method that takes params: its arguments are written as they are
        }
        const std::string name = ident(c.sym->name);
        std::string targs;
        if (!c.typeargs.empty()) {
            targs = "(Of ";
            for (std::size_t i = 0; i < c.typeargs.size(); ++i) {
                const auto* t = std::get_if<ir::TypeP>(&c.typeargs[i]);
                if (t == nullptr) decline("a type argument that is not a type (" + where_ + ")");
                targs += (i ? ", " : "") + ty(*t);
            }
            targs += ")";
        }
        const std::string args = args_text(c.args);
        if (ir::is<ir::Super>(c.target)) return {"MyBase." + name + targs + args, kAtom};
        if (c.target == nullptr) return {name + targs + args, kAtom};
        if (ir::is<ir::TypeName>(c.target)) return {ty(c.target->type) + "." + name + targs + args, kAtom};
        return {expr(c.target).at(kAtom) + "." + name + targs + args, kAtom};
    }

    // Java's library, where a unit is Java's
    std::optional<Ex> java_call(ir::Node* n, const ir::Call& c) {
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if (lang_ != "java") return std::nullopt;
        const auto recv = [&] { return expr(c.target).at(kAtom); };
        const auto arg = [&](std::size_t i) { return expr(c.args.at(i)); };
        if (owner == "java.io.PrintStream" && (name == "println" || name == "print")) {
            if (c.args.size() > 1) decline("a formatted write (" + where_ + ")");
            const std::string call = name == "println" ? "System.Console.WriteLine" : "System.Console.Write";
            if (c.args.empty()) return Ex{call + "()", kAtom};
            return Ex{call + "(" + strof(c.args[0]).code + ")", kAtom};
        }
        if (owner == "java.lang.String") {
            if (name == "length") return Ex{recv() + ".Length", kAtom};
            if (name == "isEmpty") return Ex{"(" + recv() + ".Length = 0)", kAtom};
            if (name == "equals") return Ex{"(" + recv() + " = " + arg(0).at(kShift) + ")", kAtom};
            if (name == "charAt") return Ex{recv() + "(" + arg(0).code + ")", kAtom};
            if (name == "substring") return Ex{recv() + ".Substring(" + text::join(([&] { std::vector<std::string> v; for (std::size_t i = 0; i < c.args.size(); ++i) v.push_back(arg(i).code); if (v.size() == 2) v[1] = c.args.size() == 2 ? arg(1).at(kAdd) + " - " + arg(0).at(kMul) : v[1]; return v; })(), ", ") + ")", kAtom};
            if (name == "toUpperCase") return Ex{recv() + ".ToUpperInvariant()", kAtom};
            if (name == "toLowerCase") return Ex{recv() + ".ToLowerInvariant()", kAtom};
            if (name == "trim") return Ex{recv() + ".Trim()", kAtom};
            if (name == "indexOf" && c.args.size() == 1) return Ex{recv() + ".IndexOf(" + arg(0).code + ", System.StringComparison.Ordinal)", kAtom};
        }
        if (owner == "java.lang.Math" && c.args.size() >= 1 && (name == "abs" || name == "max" || name == "min") && prim_of(n->type) != nullptr && integral(prim_of(n->type)->prim)) {
            std::string a;
            for (std::size_t i = 0; i < c.args.size(); ++i) a += (i ? ", " : "") + arg(i).code;
            return Ex{std::string("System.Math.") + (name == "abs" ? "Abs" : name == "max" ? "Max" : "Min") + "(" + a + ")", kAtom};
        }
        if (owner == "java.lang.Throwable" && name == "getMessage") return Ex{recv() + ".Message", kAtom};
        if (owner == "java.lang.Enum" && name == "ordinal") return Ex{"CInt(" + recv() + ")", kAtom};
        if (owner == "java.lang.Enum" && name == "name") return Ex{recv() + ".ToString()", kAtom};
        if (owner.starts_with("java.") && !classes_.contains(owner)) decline("the Java library member " + owner + "." + name + " has no VB.NET form yet (" + where_ + ")");
        return std::nullopt;
    }

    // ---- statements
    // x++ / x-- as a statement
    std::string step_text(ir::Node* target_node, bool up) {
        const Ex t = expr(target_node);
        const auto* p = prim_of(target_node->type);
        const std::string conv = conv_name(target_node->type);
        if (p == nullptr || conv.empty() || is_char(target_node->type) || p->prim == ir::Prim::I32 || p->prim == ir::Prim::I64 || p->prim == ir::Prim::F64)
            return t.code + (up ? " += 1" : " -= 1");
        return t.code + " = " + conv + "(" + t.at(kAdd) + (up ? " + " : " - ") + int_literal(1, target_node->type).at(kAdd + 1) + ")";
    }

    std::string assign_text(const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        const Ex target = expr(a.target);
        if (!a.op) return target.code + " = " + expr(a.value).code;
        const std::string op = *a.op;
        const ir::TypeP& tt = a.target->type;
        if (is_string(tt) && op == "+") return target.code + " = " + target.at(kConcat) + " & " + strof(a.value).at(kConcat + 1);
        // the compound operator written out and converted back to the target's type
        const Ex value = binary(op, a.target, a.value, tt);
        const std::string conv = conv_name(tt);
        const auto* tp = prim_of(tt);
        if (tp != nullptr && !conv.empty() && !is_char(tt) && tp->prim != ir::Prim::I32 && tp->prim != ir::Prim::I64 && tp->prim != ir::Prim::F64 && tp->prim != ir::Prim::Bool)
            return target.code + " = " + conv + "(" + value.code + ")";
        return target.code + " = " + value.code;
    }

    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no VB.NET form yet (" + where_ + ")"); }

    void suite(const ir::Suite& su) {
        if (const auto* one = std::get_if<ir::Node*>(&su)) {
            if (*one != nullptr) stmt(*one);
        } else {
            for (ir::Node* x : std::get<std::vector<ir::Node*>>(su)) stmt(x);
        }
    }
    void indented(const ir::Suite& su) {
        ++depth_;
        suite(su);
        --depth_;
    }
    bool empty_suite(const ir::Suite& su) const {
        if (const auto* one = std::get_if<ir::Node*>(&su)) return *one == nullptr;
        return std::get<std::vector<ir::Node*>>(su).empty();
    }

    void stmt_of(ir::Node*, const ir::Block& b) {
        const Scope scope(scopes_);
        for (ir::Node* x : b.stmts) stmt(x);
    }
    void stmt_of(ir::Node*, const ir::Empty&) {}
    void stmt_of(ir::Node*, const ir::Comment& c) {
        if (c.text && c.text->find('\n') == std::string::npos) line("' " + *c.text);
    }
    void stmt_of(ir::Node*, const ir::Local& l) {
        const std::string type = ty(l.type ? l.type : l.sym->type);
        if (l.init != nullptr) {
            const Ex v = expr(l.init);   // (before the name is declared: `int x = x0;` reads the outer one)
            flush_pre();
            const std::string n = declare(l.sym->name);
            line("Dim " + n + " As " + type + " = " + v.code);
        } else {
            line("Dim " + declare(l.sym->name) + " As " + type);
        }
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) {
        ir::Node* x = e.expr;
        if (const auto* a = ir::get<ir::Assign>(x)) {
            const std::string text = assign_text(*a);
            flush_pre();
            line(text);
            return;
        }
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) {
            const std::string text = step_text(u->x, u->op == "++");
            flush_pre();
            line(text);
            return;
        }
        if (ir::is<ir::Call>(x) || ir::is<ir::New>(x)) {
            const Ex v = expr(x);
            flush_pre();
            line((ir::is<ir::New>(x) ? "Dim unused_" + std::to_string(++temps_) + " = " : "Call ") + v.code);
            return;
        }
        decline(std::string(ir::kind_name(*x)) + " as a statement has no VB.NET form (" + where_ + ")");
    }
    std::string cond_text(ir::Node* c) {
        const std::size_t before = pre_.size();
        in_cond_ = true;
        const Ex e = expr(c);
        in_cond_ = false;
        if (pre_.size() != before) decline("a condition that needs a temporary (" + where_ + ")");
        return e.code;
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        const std::size_t before = pre_.size();
        const Ex c = expr(i.cond);
        (void)before;
        flush_pre();
        line("If " + c.code + " Then");
        indented(i.then);
        if (!empty_suite(i.orelse)) {
            line("Else");
            indented(i.orelse);
        }
        line("End If");
    }
    void stmt_of(ir::Node*, const ir::While& w) {
        const std::string c = cond_text(w.cond);
        line("While " + c);
        loops_.push_back("While");
        indented(w.body);
        loops_.pop_back();
        line("End While");
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line("Do");
        loops_.push_back("Do");
        indented(w.body);
        loops_.pop_back();
        line("Loop While " + cond_text(w.cond));
    }
    static bool has_continue(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return std::any_of(b->stmts.begin(), b->stmts.end(), [](const ir::Node* x) { return has_continue(x); });
        const auto suite_has = [](const ir::Suite& su) {
            if (const auto* one = std::get_if<ir::Node*>(&su)) return has_continue(*one);
            const auto& v = std::get<std::vector<ir::Node*>>(su);
            return std::any_of(v.begin(), v.end(), [](const ir::Node* x) { return has_continue(x); });
        };
        if (const auto* i = ir::get<ir::If>(s)) return suite_has(i->then) || suite_has(i->orelse);
        if (const auto* t = ir::get<ir::Try>(s)) {
            if (has_continue(t->body) || has_continue(t->finally_body)) return true;
            for (const ir::Node* c : t->catches)
                if (has_continue(ir::get<ir::Catch>(c)->body)) return true;
        }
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
        if (cont) decline("a for loop whose body continues (" + where_ + "): the update would be skipped in the While loop VB needs");
        const Scope scope(scopes_);
        for (ir::Node* i : f.init) stmt(ir::is<ir::Local>(i) ? i : wrap_expr(i));
        const std::string c = f.cond != nullptr ? cond_text(f.cond) : "True";
        line("While " + c);
        loops_.push_back("While");
        ++depth_;
        suite(f.body);
        for (ir::Node* u : f.update) stmt(wrap_expr(u));
        --depth_;
        loops_.pop_back();
        line("End While");
    }
    std::vector<std::unique_ptr<ir::Node>> keep_;
    ir::Node* wrap_expr(ir::Node* e) {
        auto n = std::make_unique<ir::Node>();
        n->kind = ir::ExprStmt{e};
        keep_.push_back(std::move(n));
        return keep_.back().get();
    }
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* local = ir::get<ir::Local>(f.var);
        if (local == nullptr) decline("a for-each variable of an unknown form");
        const Ex it = expr(f.iterable);
        flush_pre();
        const Scope scope(scopes_);
        ++depth_;   // (the variable is the loop's own: VB scopes it to the For Each)
        const std::string v = declare(local->sym->name);
        --depth_;
        line("For Each " + v + " As " + ty(local->type ? local->type : local->sym->type) + " In " + it.code);
        loops_.push_back("For");
        ++depth_;
        stmt(f.body);
        --depth_;
        loops_.pop_back();
        line("Next");
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || b.value != nullptr) decline("a labelled break (" + where_ + ")");
        if (loops_.empty()) decline("a break outside a loop (" + where_ + ")");
        line("Exit " + loops_.back());
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        if (c.label) decline("a labelled continue (" + where_ + ")");
        if (loops_.empty()) decline("a continue outside a loop (" + where_ + ")");
        line("Continue " + loops_.back());
    }
    void stmt_of(ir::Node*, const ir::Return& r) {
        if (r.expr == nullptr) {
            line("Return");
            return;
        }
        const Ex v = expr(r.expr);
        flush_pre();
        line("Return " + v.code);
    }
    void stmt_of(ir::Node*, const ir::Throw& t) {
        if (t.expr == nullptr) {
            line("Throw");
            return;
        }
        const Ex v = expr(t.expr);
        flush_pre();
        line("Throw " + v.code);
    }
    void stmt_of(ir::Node*, const ir::Goto& g) { line("GoTo " + ident(g.label.value_or("L"))); }
    void stmt_of(ir::Node*, const ir::Labeled& l) {
        line(ident(l.label.value_or("L")) + ":");
        suite(l.body);
    }
    void stmt_of(ir::Node*, const ir::Try& t) {
        if (!t.resources.empty() || t.fault_body != nullptr) decline("a try with resources or a fault block (" + where_ + ")");
        line("Try");
        ++depth_;
        stmt(t.body);
        --depth_;
        for (const ir::Node* c : t.catches) {
            const auto* ca = ir::get<ir::Catch>(c);
            for (const ir::TypeP& type : ca->types) {
                const Scope scope(scopes_);
                ++depth_;   // (the variable is the catch's own)
                const std::string v = ca->sym ? declare(ca->sym->name) : "ex_" + std::to_string(++temps_);
                --depth_;
                std::string head = "Catch " + v + " As " + ty(type);
                if (ca->filter != nullptr) head += " When " + expr(ca->filter).code;
                line(head);
                ++depth_;
                stmt(ca->body);
                --depth_;
            }
        }
        if (t.finally_body != nullptr) {
            line("Finally");
            ++depth_;
            stmt(t.finally_body);
            --depth_;
        }
        line("End Try");
    }
    static bool terminates(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s) || ir::is<ir::Throw>(s) || ir::is<ir::Continue>(s) || ir::is<ir::Goto>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return !b->stmts.empty() && terminates(b->stmts.back());
        return false;
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        if (sw.lifted) decline("a switch over a nullable (" + where_ + ")");
        const std::string sel = expr(sw.expr).code;
        flush_pre();
        line("Select Case " + sel);
        std::vector<std::string> labels;
        bool pending_default = false;
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            if (c->null_label) decline("a case null label");
            for (const ir::Node* l : c->labels) labels.push_back(expr(const_cast<ir::Node*>(l)).code);
            for (const auto& [lo, hi] : c->ranges) labels.push_back(std::to_string(lo) + " To " + std::to_string(hi));
            if (c->is_default) pending_default = true;
            std::vector<ir::Node*> body = c->body;
            if (body.empty()) continue;   // grouped with the next case
            bool dropped = false;
            if (const auto* b = ir::get<ir::Break>(body.back()); b != nullptr && !b->label) {
                body.pop_back();
                dropped = true;
            }
            if (!dropped && !terminates(body.back()) && ci + 1 != sw.cases.size()) decline("a switch whose case falls through (" + where_ + ")");
            for (const ir::Node* x : body)
                if (ir::is<ir::Break>(x)) decline("a break inside a case other than its last statement (" + where_ + ")");
            if (pending_default) {
                if (!labels.empty()) decline("a default shared with other cases (" + where_ + ")");
                line("Case Else");
            } else {
                line("Case " + text::join(labels, ", "));
            }
            ++depth_;
            for (ir::Node* x : body) stmt(x);
            --depth_;
            labels.clear();
            pending_default = false;
        }
        line("End Select");
    }

    // ---- declarations
    static std::string access(const std::vector<std::string>& mods, bool java) {
        if (has_mod(mods, "public")) return "Public ";
        if (has_mod(mods, "private")) return "Private ";
        if (has_mod(mods, "protected")) return has_mod(mods, "internal") ? "Protected Friend " : "Protected ";
        if (has_mod(mods, "internal")) return "Friend ";
        return java ? "Friend " : "Private ";
    }

    std::string tparams_text(const ir::ClassDecl* c, const ir::MethodDecl* m) {
        const std::vector<ir::Node*>& nodes = c ? c->tparams : m->tparams;
        const std::vector<std::string>& names = c ? c->typeparams : m->typeparams;
        if (nodes.empty() && names.empty()) return {};
        std::string out = "(Of ";
        if (!nodes.empty()) {
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                const auto* tp = ir::get<ir::TypeParam>(nodes[i]);
                std::vector<std::string> cons;
                if (has_mod(tp->flags, "class")) cons.push_back("Class");
                if (has_mod(tp->flags, "struct")) cons.push_back("Structure");
                for (const ir::TypeP& b : tp->bounds) cons.push_back(ty(b));
                if (has_mod(tp->flags, "new")) cons.push_back("New");
                out += (i ? ", " : "") + tp->name.value_or("T");
                if (cons.size() == 1) out += " As " + cons[0];
                else if (cons.size() > 1) out += " As {" + text::join(cons, ", ") + "}";
            }
        } else {
            out += text::join(names, ", ");
        }
        return out + ")";
    }

    void begin_routine(const Cls* k, const std::string& where) {
        owner_ = k;
        where_ = where;
        used_.clear();
        pre_.clear();
        temps_ = 0;
        loops_.clear();
        in_cond_ = false;
        scopes_.assign(1, {});
        vb_blocks_.clear();
    }

    // A variable declared here: its written name, unique among those its VB block and the blocks around it can see.
    std::string declare(const std::string& n) {
        const std::size_t at = static_cast<std::size_t>(std::max(depth_, 0));
        while (vb_blocks_.size() > at + 1) {   // (blocks deeper than here have closed: their names stay in the block around them)
            vb_blocks_[vb_blocks_.size() - 2].merge(vb_blocks_.back());
            vb_blocks_.pop_back();
        }
        vb_blocks_.resize(at + 1);
        const auto taken = [&](const std::string& v) {
            const std::string low = text::lower(v);
            return used_.contains(v) || std::any_of(vb_blocks_.begin(), vb_blocks_.end(), [&](const std::set<std::string>& b) { return b.contains(low); });
        };
        const std::string base = local_name(n);
        std::string v = base;
        for (int k = 2; taken(v); ++k) v = base + "_" + std::to_string(k);
        vb_blocks_.back().insert(text::lower(v));
        used_.insert(v);
        if (scopes_.empty()) scopes_.emplace_back();
        scopes_.back()[n] = v;
        return v;
    }
    // A variable's written name where it is used.
    std::string var(const std::string& n) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (const auto f = it->find(n); f != it->end()) return f->second;
        }
        return local_name(n);
    }
    struct Scope {
        std::vector<std::map<std::string, std::string>>& scopes;
        explicit Scope(std::vector<std::map<std::string, std::string>>& s) : scopes(s) { scopes.emplace_back(); }
        ~Scope() { scopes.pop_back(); }
    };

    bool overrides_ancestor(const Cls& k, const std::string& name, std::size_t arity) const {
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

    // `Implements I.m` for a member of a class that implements interfaces: the interface members of the same name and arity it declares
    std::string implements_clause(const Cls& k, const std::string& name, std::size_t arity) const {
        std::vector<std::string> out;
        const std::function<void(const std::string&)> visit = [&](const std::string& iq) {
            const Cls& i = classes_.at(iq);
            for (const ir::Node* m : i.decl->members) {
                const auto* md = ir::get<ir::MethodDecl>(m);
                if (md != nullptr && md->name.value_or("") == name && md->params.size() == arity) out.push_back(ident_q(iq) + "." + ident(name));
            }
            for (const std::string& p : i.ifaces) visit(p);
        };
        for (const std::string& iq : k.ifaces) visit(iq);
        return out.empty() ? std::string() : " Implements " + text::join(out, ", ");
    }
    std::string ident_q(const std::string& q) const {
        std::string out;
        for (const std::string_view part : text::split(q, '.')) out += (out.empty() ? "" : ".") + ident(std::string(part));
        return out;
    }

    std::string params_text(const std::vector<ir::Node*>& params, const ir::SymP& msym) {
        std::string out;
        for (std::size_t i = 0; i < params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(params[i]);
            std::string mode = "ByVal ";
            if (msym && i < msym->refs.size() && msym->refs[i] != ir::PassMode::ByValue) mode = "ByRef ";
            if (has_mod(p->mods, "ref") || has_mod(p->mods, "out")) mode = "ByRef ";
            if (has_mod(p->mods, "params")) mode = "ParamArray ";
            out += (i ? ", " : "") + mode + declare(p->sym->name) + " As " + ty(p->type ? p->type : p->sym->type);
        }
        return "(" + out + ")";
    }

    void class_decl(ir::Node* node, const Cls* outer) {
        const auto* c = ir::get<ir::ClassDecl>(node);
        if (c == nullptr) decline("a member of a kind the VB.NET back end does not know");
        const Cls& k = classes_.at(c->qname.value_or(c->name.value_or("X")));
        const std::string kind = k.kind;
        const std::string name = ident(c->name.value_or(simple(k.qname)));
        const bool java = lang_ == "java";
        const std::string acc = access(c->mods, java);
        (void)outer;
        if (kind == "record" || kind == "record struct" || has_mod(c->mods, "primary")) decline("the record " + k.qname + " (its equality and text are implicit)");
        if (kind == "annotation") decline("an annotation type (" + k.qname + ")");
        if (kind == "delegate") {
            const ir::MethodDecl* inv = nullptr;
            for (const ir::Node* m : c->members)
                if (const auto* md = ir::get<ir::MethodDecl>(m); md != nullptr && md->name == "Invoke") inv = md;
            if (inv == nullptr) decline("a delegate without an Invoke (" + k.qname + ")");
            begin_routine(&k, k.qname);
            const bool fn = inv->ret && !std::holds_alternative<ir::VoidType>(inv->ret->body);
            line(acc + "Delegate " + (fn ? "Function " : "Sub ") + name + tparams_text(c, nullptr) + params_text(inv->params, inv->sym) + (fn ? " As " + ty(inv->ret) : ""));
            return;
        }
        if (kind == "enum") {
            line(acc + "Enum " + name);
            ++depth_;
            for (const ir::Node* m : c->members) {
                if (const auto* e = ir::get<ir::EnumConst>(m)) {
                    if (!e->args.empty() || e->body != nullptr) decline("the enumeration " + k.qname + " has constants with data or bodies (" + e->sym->name + ")");
                    line(ident(e->sym->name) + (e->value ? " = " + std::to_string(*e->value) : ""));
                } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                    const std::string n = md->name.value_or("");
                    if (!(n.starts_with("<") || n == "values" || n == "valueOf")) decline("the enumeration " + k.qname + " has a method (" + n + ")");
                } else if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                    if (!f->sym->name.starts_with("$") && f->sym->name != "value__") decline("the enumeration " + k.qname + " has a field (" + f->sym->name + ")");
                }
            }
            --depth_;
            line("End Enum");
            return;
        }
        std::string head = acc;
        if (kind == "interface") head += "Interface ";
        else if (kind == "struct") head += "Structure ";
        else {
            if (has_mod(c->mods, "abstract")) head += "MustInherit ";
            if (has_mod(c->mods, "sealed") || has_mod(c->mods, "final")) head += "NotInheritable ";
            head += "Class ";
        }
        head += name + tparams_text(c, nullptr);
        line(head);
        ++depth_;
        if (kind == "class") {
            if (const auto* e = class_type_of(c->extends); e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object" && e->name != "System.ValueType" && e->name != "java.lang.Record")
                line("Inherits " + ty(c->extends));
        }
        {
            std::vector<std::string> impl;
            const std::vector<ir::TypeP>& list = c->implements;
            for (const ir::TypeP& i : list) impl.push_back(ty(i));
            if (kind == "interface" && c->extends) impl.insert(impl.begin(), ty(c->extends));
            if (!impl.empty()) line((kind == "interface" ? "Inherits " : "Implements ") + text::join(impl, ", "));
        }
        for (const ir::Node* m : c->members) member(k, *c, const_cast<ir::Node*>(m));
        --depth_;
        line(std::string("End ") + (kind == "interface" ? "Interface" : kind == "struct" ? "Structure" : "Class"));
    }

    void member(const Cls& k, const ir::ClassDecl& c, ir::Node* m) {
        const bool java = lang_ == "java";
        if (ir::is<ir::ClassDecl>(m)) {
            class_decl(m, &k);
            return;
        }
        if (const auto* f = ir::get<ir::FieldDecl>(m)) {
            begin_routine(&k, k.qname + "." + f->sym->name);
            const bool stat = f->sym->is_static || has_mod(f->mods, "static");
            const bool cst = has_mod(f->mods, "const");
            std::string text = access(f->mods, java);
            if (cst) text += "Const ";
            else {
                if (stat) text += "Shared ";
                if (has_mod(f->mods, "readonly")) text += "ReadOnly ";
            }
            text += (cst ? ident(f->sym->name) : field_name(f->sym->name)) + " As " + ty(f->type ? f->type : f->sym->type);
            if (f->init != nullptr) {
                const Ex v = expr(f->init);
                if (!pre_.empty()) decline("a field initialiser that needs a temporary (" + k.qname + "." + f->sym->name + ")");
                text += " = " + v.code;
            }
            line(text);
            return;
        }
        if (const auto* p = ir::get<ir::Property>(m)) {
            property_decl(k, *p);
            return;
        }
        const auto* md = ir::get<ir::MethodDecl>(m);
        if (md == nullptr) decline(std::string(ir::kind_name(*m)) + " as a member has no VB.NET form yet (" + k.qname + ")");
        method_decl(k, c, *md);
    }

    std::vector<ir::Node*> body_stmts(const ir::MethodDecl& md) {
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one == nullptr) return {};
            if (const auto* b = ir::get<ir::Block>(*one)) return b->stmts;
            return {*one};
        }
        return std::get<std::vector<ir::Node*>>(md.body);
    }
    static bool has_body(const ir::MethodDecl& md) {
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) return *one != nullptr;
        return !std::get<std::vector<ir::Node*>>(md.body).empty();
    }

    void method_decl(const Cls& k, const ir::ClassDecl& c, const ir::MethodDecl& md) {
        const bool java = lang_ == "java";
        const std::string kind = md.kind.value_or("method");
        const std::string raw = md.name.value_or(md.sym ? md.sym->name : "");
        begin_routine(&k, k.qname + "." + raw);
        if (kind == "init" || kind == "get" || kind == "set") return;
        if (has_mod(md.mods, "operator") || (md.sym && has_mod(md.sym->flags, "operator"))) decline("an operator the program defines (" + k.qname + ")");
        if (has_mod(md.mods, "iterator") || has_mod(md.mods, "async")) decline("an iterator or async method (" + k.qname + "." + raw + ")");
        if (md.sym && has_mod(md.sym->flags, "indexer")) decline("an indexer the program defines (" + k.qname + ")");
        const bool stat = md.sym && md.sym->is_static;
        const std::string acc = access(md.mods, java);
        if (kind == "static_init") {
            line("Shared Sub New()");
            ++depth_;
            for (ir::Node* s : body_stmts(md)) stmt(s);
            --depth_;
            line("End Sub");
            return;
        }
        if (kind == "ctor") {
            if (k.kind == "interface") return;
            if (k.kind == "struct" && md.params.empty()) return;
            line(acc + "Sub New" + params_text(md.params, md.sym));
            ++depth_;
            std::vector<ir::Node*> stmts = body_stmts(md);
            std::size_t first = 0;
            bool chained = false;
            if (!stmts.empty()) {
                if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                    first = 1;
                    const std::string ck = cc->kind.value_or("");
                    if (ck.starts_with("this")) {
                        line("Me.New" + args_text(cc->args));
                        chained = true;
                    } else if (k.kind != "struct" && !ck.ends_with("implicit")) {
                        line("MyBase.New" + args_text(cc->args));
                    } else if (k.kind != "struct" && c.extends && class_type_of(c.extends) && class_type_of(c.extends)->name != "java.lang.Object" && class_type_of(c.extends)->name != "System.Object") {
                        line("MyBase.New" + args_text(cc->args));
                    }
                }
            }
            (void)chained;
            flush_pre();
            for (std::size_t i = first; i < stmts.size(); ++i) stmt(stmts[i]);
            --depth_;
            line("End Sub");
            return;
        }
        const bool fn = md.ret && !std::holds_alternative<ir::VoidType>(md.ret->body);
        const std::string name = ident(raw == "toString" && java ? "ToString" : raw == "main" ? "Main" : raw);
        std::string head = acc;
        if (k.kind == "interface") {
            if (has_body(md)) decline("the interface " + k.qname + " has a default method " + raw + " (VB.NET cannot declare one)");
            if (stat) decline("the interface " + k.qname + " has a static method " + raw);
            line(std::string(fn ? "Function " : "Sub ") + name + tparams_text(nullptr, &md) + params_text(md.params, md.sym) + (fn ? " As " + ty(md.ret) : ""));
            return;
        }
        if (stat) head += "Shared ";
        else if (k.kind == "class") {
            const bool ov = java ? (overrides_ancestor(k, raw, md.params.size()) || (raw == "toString" && md.params.empty())) : has_mod(md.mods, "override");
            if (has_mod(md.mods, "abstract")) head += "MustOverride ";
            else if (ov) head += has_mod(md.mods, "sealed") ? "Overrides NotOverridable " : "Overrides ";
            else if (has_mod(md.mods, "new")) head += "Shadows ";
            else if (java ? !has_mod(md.mods, "private") && !has_mod(md.mods, "final") : has_mod(md.mods, "virtual")) head += "Overridable ";
        }
        head += std::string(fn ? "Function " : "Sub ") + name + tparams_text(nullptr, &md) + params_text(md.params, md.sym) + (fn ? " As " + ty(md.ret) : "");
        if (k.kind == "class" || k.kind == "struct") head += implements_clause(k, raw, md.params.size());
        line(head);
        if (has_mod(md.mods, "abstract")) return;
        if (!has_body(md)) decline("the method " + k.qname + "." + raw + " has no body");
        ++depth_;
        for (ir::Node* s : body_stmts(md)) stmt(s);
        flush_pre();
        --depth_;
        line(fn ? "End Function" : "End Sub");
    }

    void property_decl(const Cls& k, const ir::Property& p) {
        begin_routine(&k, k.qname + "." + p.sym->name);
        if (!p.params.empty()) decline("an indexer the program defines (" + k.qname + ")");
        const ir::MethodDecl* get = nullptr;
        const ir::MethodDecl* set = nullptr;
        for (const ir::Node* a : p.accessors) {
            const auto* ad = ir::get<ir::MethodDecl>(a);
            if (ad == nullptr) continue;
            const std::string kind = ad->kind.value_or("");
            if (kind == "get") get = ad;
            else if (kind == "set") set = ad;
            else if (kind == "init") decline("an init accessor (" + k.qname + "." + p.sym->name + ")");
        }
        const std::string type = ty(p.type ? p.type : p.sym->type);
        const bool stat = p.sym->is_static || has_mod(p.mods, "static");
        const bool autop = (get == nullptr || !has_body(*get)) && (set == nullptr || !has_body(*set));
        std::string head = access(p.mods, lang_ == "java");
        if (stat) head += "Shared ";
        if (has_mod(p.mods, "abstract")) head += "MustOverride ";
        else if (has_mod(p.mods, "override")) head += "Overrides ";
        else if (has_mod(p.mods, "virtual")) head += "Overridable ";
        if (get != nullptr && set == nullptr) head += "ReadOnly ";
        if (get == nullptr && set != nullptr) head += "WriteOnly ";
        head += "Property " + ident(p.sym->name) + " As " + type;
        if (autop || has_mod(p.mods, "abstract")) {
            if (p.init != nullptr) head += " = " + expr(p.init).code;
            line(head);
            return;
        }
        line(head);
        ++depth_;
        if (get != nullptr) {
            line("Get");
            ++depth_;
            for (ir::Node* s : body_stmts(*get)) stmt(s);
            --depth_;
            line("End Get");
        }
        if (set != nullptr) {
            line("Set(value As " + type + ")");
            ++depth_;
            for (ir::Node* s : body_stmts(*set)) stmt(s);
            --depth_;
            line("End Set");
        }
        --depth_;
        line("End Property");
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Emitter emitter(units);
    return emitter.run();
}

std::vector<std::string> compile_arguments() { return {"-removeintchecks+", "-optionexplicit+", "-optionstrict+", "-optioninfer+", "-imports:Microsoft.VisualBasic"}; }

}  // namespace cb::translate::backends::vbnet_l2
