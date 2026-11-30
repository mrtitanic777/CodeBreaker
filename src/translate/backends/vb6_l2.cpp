// cb-unity: alone
// translate/backends/vb6_l2.cpp -- see vb6_l2.hpp.
#include "translate/backends/vb6_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::translate::backends::vb6_l2 {

namespace {

constexpr int kOr = 0, kAnd = 1, kNot = 2, kCmp = 3, kConcat = 4, kAdd = 5, kMod = 6, kIntDiv = 7, kMul = 8, kNeg = 9, kAtom = 12;

struct Ex {
    std::string code;
    int prec = kAtom;
    std::string at(int min) const { return prec >= min ? code : "(" + code + ")"; }
};

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }
std::string lower(const std::string& s) { return text::lower(s); }
bool has_mod(const std::vector<std::string>& mods, const char* m) { return std::find(mods.begin(), mods.end(), m) != mods.end(); }

bool is_keyword(const std::string& n) {
    static const std::set<std::string> words = {
        "and", "as", "boolean", "byref", "byte", "byval", "call", "case", "const", "currency", "date", "declare", "dim", "do", "double", "each", "else", "elseif", "end",
        "enum", "eqv", "erase", "error", "event", "exit", "false", "for", "function", "get", "global", "gosub", "goto", "if", "imp", "implements", "in", "integer", "is", "let",
        "like", "long", "loop", "lset", "me", "mod", "new", "next", "not", "nothing", "null", "object", "on", "option", "optional", "or", "paramarray", "preserve", "print",
        "private", "property", "public", "redim", "rem", "resume", "return", "rset", "select", "set", "single", "static", "step", "stop", "string", "sub", "then", "to", "true",
        "type", "typeof", "until", "variant", "wend", "while", "with", "xor", "len", "mid", "left", "right", "chr", "asc", "abs", "fix", "int", "sgn", "str", "val", "lbound", "ubound",
        "writeline", "writetext", "main", "result", "input", "output", "open", "close", "seek", "time", "date", "timer", "name", "line"};
    return words.contains(lower(n));
}

const ir::ClassType* class_type_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_type_of(t);
    return c != nullptr && (c->name == "System.String" || c->name == "java.lang.String");
}

class Emitter {
public:
    explicit Emitter(std::span<ir::Node* const> units) : units_(units) {}

    std::vector<File> run() {
        const ir::ClassDecl* holder = nullptr;
        std::string text_types, text_module;
        for (ir::Node* node : units_) {
            const auto* u = ir::get<ir::Unit>(node);
            if (u == nullptr) continue;
            for (ir::Node* t : u->types) {
                const auto* c = ir::get<ir::ClassDecl>(t);
                if (c == nullptr) continue;
                collect(*c, holder);
            }
        }
        if (holder == nullptr) decline("no class holding static members to make a module of");
        for (const auto& [q, c] : structs_) text_types += struct_decl(*c);
        text_module += "Option Explicit\n\n" + text_types;
        text_module += module_body(*holder);
        std::string vbp = "Type=Exe\nModule=Module1; Module1.bas\nModule=CbRt; CbRt.bas\nStartup=\"Sub Main\"\nName=\"Program\"\nExeName32=\"Program.exe\"\nCompilationType=0\n"
                          "OptimizationType=1\nBoundsCheck=0\nOverflowCheck=-1\nFlPointCheck=0\nFDIVCheck=0\nUnroundedFP=0\nNoAliasing=0\n";
        return {{"Program.vbp", vbp}, {"Module1.bas", "Attribute VB_Name = \"Module1\"\n" + text_module}, {"CbRt.bas", runtime()}};
    }

private:
    std::span<ir::Node* const> units_;
    std::map<std::string, const ir::ClassDecl*> structs_;
    std::set<std::string> globals_;        // lower case names of the module's variables and procedures
    std::string where_;
    std::string out_;
    int depth_ = 1;
    // the procedure being written
    std::map<std::string, std::string> names_;
    std::set<std::string> used_;
    std::vector<std::string> dims_;
    std::vector<std::string> loops_;
    std::string fn_name_;
    std::vector<std::pair<std::string, std::string>> struct_params_;   // (the ByRef parameter, the local copy) of a struct passed by value

    void collect(const ir::ClassDecl& c, const ir::ClassDecl*& holder) {
        const std::string kind = c.kind.value_or("class");
        const std::string q = c.qname.value_or(c.name.value_or("X"));
        if (kind == "struct") {
            structs_[q] = &c;
            return;
        }
        if (kind != "class") decline(std::format("the {} {} has no VB6 form (VB6 has no interfaces to speak of, no enumerations with data, no delegates)", kind, q));
        if (c.extends && class_type_of(c.extends) && class_type_of(c.extends)->name != "System.Object" && class_type_of(c.extends)->name != "java.lang.Object") decline("inheritance (" + q + "): VB6 classes cannot inherit");
        if (!c.implements.empty()) decline("the class " + q + " implements an interface");
        if (!c.typeparams.empty() || !c.tparams.empty()) decline("the generic class " + q);
        for (const ir::Node* m : c.members) {
            if (const auto* inner = ir::get<ir::ClassDecl>(m)) {
                collect(*inner, holder);
                continue;
            }
            if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                if (md->sym && !md->sym->is_static && md->kind != "ctor") decline("the instance method " + q + "." + md->name.value_or("?") + ": VB6 classes are not written (a module holds the static members)");
                if (md->kind == "ctor" && !md->params.empty()) decline("a constructor with arguments (" + q + ")");
                globals_.insert(lower(md->name.value_or("")));
            } else if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                if (!f->sym->is_static) decline("the instance field " + q + "." + f->sym->name + ": VB6 classes are not written");
                globals_.insert(lower(f->sym->name));
            } else if (ir::is<ir::Property>(m)) {
                decline("a property (" + q + ")");
            }
        }
        if (holder != nullptr) decline("more than one class with static members (" + q + ")");
        bool any = false;
        for (const ir::Node* m : c.members) any = any || (ir::is<ir::MethodDecl>(m) && ir::get<ir::MethodDecl>(m)->kind == "method") || ir::is<ir::FieldDecl>(m);
        if (any) holder = &c;
    }

    // ---- types
    std::string base_type(const ir::TypeP& t) {
        if (!t) decline("a value of no type");
        if (const auto* p = prim_of(t)) {
            if (p->prim == ir::Prim::U16 && p->encoding) decline("a character (" + where_ + "): VB6 has no character type");
            switch (p->prim) {
                case ir::Prim::Bool: return "Boolean";
                case ir::Prim::I16: return "Integer";
                case ir::Prim::I32: return "Long";
                case ir::Prim::U8: return "Byte";
                case ir::Prim::F32: return "Single";
                case ir::Prim::F64: return "Double";
                case ir::Prim::I64: case ir::Prim::U64: decline("a 64-bit integer (" + where_ + "): VB6 has none");
                case ir::Prim::U16: case ir::Prim::U32: case ir::Prim::I8: decline("an unsigned or signed-byte integer (" + where_ + "): VB6 has none");
                default: decline("the type " + ir::to_text(*t) + " has no VB6 form");
            }
        }
        if (is_string(t)) return "String";
        if (const auto* c = class_type_of(t)) {
            if (structs_.contains(c->name)) return ident(simple(c->name));
            decline("the type " + c->name + " has no VB6 form (" + where_ + ")");
        }
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
            if (a->rank != 1) decline("a multi-dimensional array (" + where_ + ")");
            return base_type(a->elem);
        }
        decline("the type " + ir::to_text(*t) + " has no VB6 form");
    }
    static std::string simple(const std::string& q) {
        const std::size_t d = q.rfind('.');
        return d == std::string::npos ? q : q.substr(d + 1);
    }
    static std::string ident(const std::string& n) { return is_keyword(n) ? n + "_" : n; }
    // "name As T", "name() As T" or "name(0 To n) As T"
    std::string decl(const std::string& name, const ir::TypeP& t) {
        if (const auto* a = t ? std::get_if<ir::ArrayType>(&t->body) : nullptr)
            return name + (a->count ? "(0 To " + std::to_string(*a->count - 1) + ")" : "()") + " As " + base_type(t);
        return name + " As " + base_type(t);
    }

    // ---- names
    std::string local(const std::string& n) {
        const auto it = names_.find(n);
        if (it != names_.end()) return it->second;
        std::string name = ident(n);
        if (globals_.contains(lower(name)) || structs_.contains(name)) name += "_";
        std::string base = name;
        for (int i = 1; used_.contains(lower(name)); ++i) name = base + "_" + std::to_string(i);
        used_.insert(lower(name));
        names_[n] = name;
        return name;
    }

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }

    // ---- expressions
    static bool pure(ir::Node* n) {
        if (n == nullptr) return true;
        if (ir::is<ir::Lit>(n) || ir::is<ir::Name>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return pure(s->obj);
        if (const auto* b = ir::get<ir::Binary>(n)) return b->op != "/" && b->op != "%" && pure(b->left) && pure(b->right);
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op != "++" && u->op != "--" && pure(u->x);
        if (const auto* p = ir::get<ir::Paren>(n)) return pure(p->x);
        return false;
    }

    std::string string_literal(const std::string& s) {
        std::string out, run;
        const auto flush = [&] {
            if (!run.empty()) out += (out.empty() ? "" : " & ") + std::string("\"") + run + "\"";
            run.clear();
        };
        for (const unsigned char c : s) {
            if (c >= 0x80) decline("text that is not ASCII (" + where_ + ")");
            if (c == '"') run += "\"\"";
            else if (c >= 0x20 && c != 0x7f) run += static_cast<char>(c);
            else {
                flush();
                out += (out.empty() ? "" : " & ") + std::string("Chr$(") + std::to_string(c) + ")";
            }
        }
        flush();
        return out.empty() ? "\"\"" : (out.find(" & ") != std::string::npos ? "(" + out + ")" : out);
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no VB6 form (" + where_ + ")"); }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (std::holds_alternative<std::monostate>(l.value)) decline("null (" + where_ + ")");
        if (const auto* b = std::get_if<bool>(&l.value)) return {*b ? "True" : "False", kAtom};
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            if (*i > 2147483647 || *i < -2147483647) decline("an integer that does not fit VB6's Long (" + where_ + ")");
            return {std::to_string(*i), *i < 0 ? kNeg : kAtom};
        }
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (std::isnan(*d) || std::isinf(*d)) decline("a floating-point NaN or infinity (" + where_ + ")");
            std::string s = std::format("{}", *d);
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            return {s + (prim_of(n->type) && prim_of(n->type)->prim == ir::Prim::F32 ? "!" : "#"), *d < 0 ? kNeg : kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) return {string_literal(*s), kAtom};
        decline("a literal of a kind with no VB6 form");
    }
    Ex expr_of(ir::Node*, const ir::Paren& p) { return {"(" + expr(p.x).code + ")", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) return {local(n.sym->name), kAtom};
        if (n.sym->kind == ir::SymKind::Field || n.sym->kind == ir::SymKind::Global) return {ident(n.sym->name), kAtom};
        decline("the name " + n.sym->name + " has no VB6 form (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Select& s) {
        if (ir::is<ir::TypeName>(s.obj)) return {ident(s.sym->name), kAtom};
        if (s.sym->owner && *s.sym->owner == "System.String" && s.sym->name == "Length") return {"Len(" + expr(s.obj).code + ")", kAtom};
        return {expr(s.obj).at(kAtom) + "." + ident(s.sym->name), kAtom};
    }
    Ex expr_of(ir::Node*, const ir::Length& l) { return {"(UBound(" + expr(l.arr).code + ") + 1)", kAtom}; }
    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* one = std::get_if<ir::Node*>(&i.index);
        if (one == nullptr || i.sym) decline("an index of a kind VB6 has no form for (" + where_ + ")");
        if (is_string(i.arr->type)) decline("a character of a string (" + where_ + "): VB6 has no character type");
        return {expr(i.arr).at(kAtom) + "(" + expr(*one).code + ")", kAtom};
    }
    Ex expr_of(ir::Node*, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") decline("an increment whose value is used (" + where_ + ")");
        const Ex x = expr(u.x);
        if (u.op == "!" || u.op == "~") return {"Not " + x.at(kNot), kNot};
        if (u.op == "-") return {"-" + x.at(kNeg), kNeg};
        if (u.op == "+") return x;
        decline("the unary operator " + u.op + " (" + where_ + ")");
    }
    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        const std::string& op = b.op;
        if (op == "&&" || op == "||") {
            if (!pure(b.right)) decline("a " + op + " whose right side has effects (" + where_ + "): VB6 has no short-circuit operators");
            const int level = op == "&&" ? kAnd : kOr;
            return {expr(b.left).at(level) + (op == "&&" ? " And " : " Or ") + expr(b.right).at(level + 1), level};
        }
        if (op == "<<" || op == ">>" || op == ">>>") decline("a shift (" + where_ + "): VB6 has none");
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
            const std::string os = op == "==" ? " = " : op == "!=" ? " <> " : " " + op + " ";
            return {expr(b.left).at(kConcat) + os + expr(b.right).at(kConcat), kCmp};
        }
        if (is_string(n->type) && op == "+") return {strof(b.left).at(kConcat) + " & " + strof(b.right).at(kConcat + 1), kConcat};
        const Ex l = expr(b.left), r = expr(b.right);
        const bool fl = prim_of(n->type) != nullptr && (prim_of(n->type)->prim == ir::Prim::F64 || prim_of(n->type)->prim == ir::Prim::F32);
        if (op == "+") return {l.at(kAdd) + " + " + r.at(kAdd + 1), kAdd};
        if (op == "-") return {l.at(kAdd) + " - " + r.at(kAdd + 1), kAdd};
        if (op == "*") return {l.at(kMul) + " * " + r.at(kMul + 1), kMul};
        if (op == "/") return fl ? Ex{l.at(kMul) + " / " + r.at(kMul + 1), kMul} : Ex{l.at(kIntDiv) + " \\ " + r.at(kIntDiv + 1), kIntDiv};
        if (op == "%") return {l.at(kMod) + " Mod " + r.at(kMod + 1), kMod};
        if (op == "&") return {l.at(kAnd) + " And " + r.at(kAnd + 1), kAnd};
        if (op == "|") return {l.at(kOr) + " Or " + r.at(kOr + 1), kOr};
        if (op == "^") return {l.at(kOr) + " Xor " + r.at(kOr + 1), kOr};
        decline("the operator " + op + " (" + where_ + ")");
    }
    Ex strof(ir::Node* n) {
        if (const auto* c = ir::get<ir::Concat>(n)) return concat(c->parts);
        if (const auto* p = ir::get<ir::Paren>(n)) return strof(p->x);
        const Ex e = expr(n);
        if (is_string(n->type)) return e;
        if (const auto* p = prim_of(n->type)) {
            if (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64) decline("a floating-point number in text (" + where_ + ")");
            return {"CStr(" + e.code + ")", kAtom};
        }
        decline("a value of that type in text (" + where_ + ")");
    }
    Ex concat(const std::vector<ir::Node*>& parts) {
        std::string out;
        for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? " & " : "") + strof(parts[i]).at(kConcat + 1);
        return {out.empty() ? "\"\"" : out, kConcat};
    }
    Ex expr_of(ir::Node*, const ir::Concat& c) { return concat(c.parts); }
    Ex expr_of(ir::Node* n, const ir::Cond& c) {
        if (!pure(c.then) || !pure(c.orelse)) decline("a conditional expression with effects in its branches (" + where_ + "): VB6's IIf evaluates both");
        (void)n;
        return {"IIf(" + expr(c.cond).code + ", " + expr(c.then).code + ", " + expr(c.orelse).code + ")", kAtom};
    }
    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        const ir::TypeP& to = n->type;
        const ir::TypeP& from = c.x->type;
        if (c.implicit || (to && from && *to == *from)) return expr(c.x);
        const Ex x = expr(c.x);
        const auto* tp = prim_of(to);
        const auto* fp = prim_of(from);
        if (tp == nullptr || fp == nullptr) decline("a conversion VB6 has no form for (" + where_ + ")");
        const bool from_float = fp->prim == ir::Prim::F32 || fp->prim == ir::Prim::F64;
        switch (tp->prim) {
            case ir::Prim::I32: return {from_float ? "CLng(Fix(" + x.code + "))" : "CLng(" + x.code + ")", kAtom};
            case ir::Prim::F64: return {"CDbl(" + x.code + ")", kAtom};
            case ir::Prim::F32: return {"CSng(" + x.code + ")", kAtom};
            case ir::Prim::U8: return {"CByte(" + x.at(kAnd) + " And &HFF)", kAtom};
            default: decline("a conversion to " + ir::to_text(*to) + " (" + where_ + ")");
        }
    }
    Ex expr_of(ir::Node* n, const ir::New& nw) {
        if (!nw.args.empty()) decline("a struct made with arguments (" + where_ + ")");
        (void)n;
        decline("a new struct used as a value (" + where_ + "): VB6 declares it with Dim");
    }
    Ex expr_of(ir::Node*, const ir::Call& c) {
        if (!c.sym) decline("a call with no symbol");
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if (owner == "System.Console" && (name == "WriteLine" || name == "Write")) {
            if (c.args.size() > 1) decline("a formatted write (" + where_ + ")");
            const std::string text = c.args.empty() ? "\"\"" : strof(c.args[0]).code;
            return {std::string(name == "WriteLine" ? "WriteLine(" : "WriteText(") + text + ")", kAtom};
        }
        if (owner == "System.String" && name == "Substring") {
            if (c.args.size() == 2) return {"Mid$(" + expr(c.target).code + ", " + expr(c.args[0]).at(kAdd) + " + 1, " + expr(c.args[1]).code + ")", kAtom};
            decline("a one-argument Substring (" + where_ + ")");
        }
        if (owner == "System.Math" && name == "Abs") return {"Abs(" + expr(c.args.at(0)).code + ")", kAtom};
        if (owner.starts_with("System.") || owner.starts_with("java.")) decline("the library member " + owner + "." + name + " has no VB6 form (" + where_ + ")");
        if (c.target != nullptr && !ir::is<ir::TypeName>(c.target)) decline("a call on an object (" + where_ + ")");
        if (c.sym->varargs) decline("a method with a variable number of arguments (" + where_ + ")");
        std::string args;
        for (std::size_t i = 0; i < c.args.size(); ++i) args += (i ? ", " : "") + expr(c.args[i]).code;
        return {ident(name) + "(" + args + ")", kAtom};
    }

    // ---- statements
    std::string assign_text(const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        const Ex target = expr(a.target);
        if (const auto* na = ir::get<ir::NewArray>(a.value); na != nullptr && !a.op) {
            std::string text = "ReDim " + target.code + "(0 To " + (na->dims.size() == 1 ? expr(na->dims[0]).at(kAdd) + " - 1" : std::to_string(na->init.size() - 1)) + ")";
            for (std::size_t i = 0; i < na->init.size(); ++i) text += ": " + target.code + "(" + std::to_string(i) + ") = " + expr(na->init[i]).code;
            if (na->dims.size() > 1) decline("an array of several dimensions (" + where_ + ")");
            return text;
        }
        if (!a.op) return target.code + " = " + expr(a.value).code;
        const std::string op = *a.op;
        Ex value;
        if (is_string(a.target->type) && op == "+") value = {target.at(kConcat) + " & " + strof(a.value).at(kConcat + 1), kConcat};
        else {
            const Ex r = expr(a.value);
            if (op == "+") value = {target.at(kAdd) + " + " + r.at(kAdd + 1), kAdd};
            else if (op == "-") value = {target.at(kAdd) + " - " + r.at(kAdd + 1), kAdd};
            else if (op == "*") value = {target.at(kMul) + " * " + r.at(kMul + 1), kMul};
            else if (op == "/") value = prim_of(a.target->type) && prim_of(a.target->type)->prim == ir::Prim::F64 ? Ex{target.at(kMul) + " / " + r.at(kMul + 1), kMul} : Ex{target.at(kIntDiv) + " \\ " + r.at(kIntDiv + 1), kIntDiv};
            else if (op == "%") value = {target.at(kMod) + " Mod " + r.at(kMod + 1), kMod};
            else if (op == "&") value = {target.at(kAnd) + " And " + r.at(kAnd + 1), kAnd};
            else if (op == "|") value = {target.at(kOr) + " Or " + r.at(kOr + 1), kOr};
            else if (op == "^") value = {target.at(kOr) + " Xor " + r.at(kOr + 1), kOr};
            else decline("the compound operator " + op + "= (" + where_ + ")");
        }
        return target.code + " = " + value.code;
    }

    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no VB6 form (" + where_ + ")"); }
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
    void stmt_of(ir::Node*, const ir::Block& b) {
        for (ir::Node* x : b.stmts) stmt(x);
    }
    void stmt_of(ir::Node*, const ir::Empty&) {}
    void stmt_of(ir::Node*, const ir::Local& l) {
        const std::string n = local(l.sym->name);
        const ir::TypeP type = l.type ? l.type : l.sym->type;
        dims_.push_back("Dim " + decl(n, type));
        if (l.init == nullptr) return;
        if (ir::is<ir::New>(l.init) && ir::get<ir::New>(l.init)->args.empty()) return;   // (a struct: Dim makes it)
        if (ir::is<ir::NewArray>(l.init)) {
            const auto* na = ir::get<ir::NewArray>(l.init);
            std::string text = "ReDim " + n + "(0 To " + (na->dims.size() == 1 ? expr(na->dims[0]).at(kAdd) + " - 1" : std::to_string(na->init.empty() ? 0 : na->init.size() - 1)) + ")";
            if (na->dims.size() > 1) decline("an array of several dimensions (" + where_ + ")");
            line(text);
            for (std::size_t i = 0; i < na->init.size(); ++i) line(n + "(" + std::to_string(i) + ") = " + expr(na->init[i]).code);
            return;
        }
        line(n + " = " + expr(l.init).code);
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) {
        ir::Node* x = e.expr;
        if (const auto* a = ir::get<ir::Assign>(x)) {
            line(assign_text(*a));
            return;
        }
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) {
            const Ex t = expr(u->x);
            line(t.code + " = " + t.code + (u->op == "++" ? " + 1" : " - 1"));
            return;
        }
        if (ir::is<ir::Call>(x)) {
            line("Call " + expr(x).code);
            return;
        }
        decline(std::string(ir::kind_name(*x)) + " as a statement has no VB6 form (" + where_ + ")");
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        line("If " + expr(i.cond).code + " Then");
        indented(i.then);
        const bool has_else = std::holds_alternative<ir::Node*>(i.orelse) ? std::get<ir::Node*>(i.orelse) != nullptr : !std::get<std::vector<ir::Node*>>(i.orelse).empty();
        if (has_else) {
            line("Else");
            indented(i.orelse);
        }
        line("End If");
    }
    void stmt_of(ir::Node*, const ir::While& w) {
        line("Do While " + expr(w.cond).code);
        loops_.push_back("Do");
        indented(w.body);
        loops_.pop_back();
        line("Loop");
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line("Do");
        loops_.push_back("Do");
        indented(w.body);
        loops_.pop_back();
        line("Loop While " + expr(w.cond).code);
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
        return false;
    }
    void stmt_of(ir::Node*, const ir::For& f) {
        const bool cont = [&] {
            if (const auto* one = std::get_if<ir::Node*>(&f.body)) return has_continue(*one);
            const auto& v = std::get<std::vector<ir::Node*>>(f.body);
            return std::any_of(v.begin(), v.end(), [](const ir::Node* x) { return has_continue(x); });
        }();
        if (cont) decline("a loop that continues (" + where_ + "): VB6 has no Continue");
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) stmt(i);
            else {
                ir::ExprStmt es{i};
                stmt_of(nullptr, es);
            }
        }
        line("Do While " + (f.cond ? expr(f.cond).code : std::string("True")));
        loops_.push_back("Do");
        ++depth_;
        suite(f.body);
        for (ir::Node* u : f.update) {
            ir::ExprStmt es{u};
            stmt_of(nullptr, es);
        }
        --depth_;
        loops_.pop_back();
        line("Loop");
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || loops_.empty()) decline("a labelled break, or one outside a loop (" + where_ + ")");
        line("Exit " + loops_.back());
    }
    void stmt_of(ir::Node*, const ir::Continue&) { decline("a continue (" + where_ + "): VB6 has none"); }
    void stmt_of(ir::Node*, const ir::Return& r) {
        if (r.expr != nullptr) line(fn_name_ + " = " + expr(r.expr).code);
        line(std::string("Exit ") + (r.expr != nullptr ? "Function" : "Sub"));
    }
    void stmt_of(ir::Node*, const ir::Goto& g) { line("GoTo " + ident(g.label.value_or("L"))); }
    void stmt_of(ir::Node*, const ir::Labeled& l) {
        line(ident(l.label.value_or("L")) + ":");
        suite(l.body);
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        const auto* sp = prim_of(sw.expr->type);
        if (sp == nullptr) decline("a switch on something that is not an integer (" + where_ + ")");
        line("Select Case " + expr(sw.expr).code);
        std::vector<std::string> labels;
        bool pending_default = false;
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            for (const ir::Node* l : c->labels) labels.push_back(expr(const_cast<ir::Node*>(l)).code);
            for (const auto& [lo, hi] : c->ranges) labels.push_back(std::to_string(lo) + " To " + std::to_string(hi));
            if (c->is_default) pending_default = true;
            std::vector<ir::Node*> body = c->body;
            if (body.empty()) continue;
            bool dropped = false;
            if (const auto* b = ir::get<ir::Break>(body.back()); b != nullptr && !b->label) {
                body.pop_back();
                dropped = true;
            }
            const bool ends = !body.empty() && (ir::is<ir::Return>(body.back()) || ir::is<ir::Goto>(body.back()));
            if (!dropped && !ends && ci + 1 != sw.cases.size()) decline("a switch whose case falls through (" + where_ + ")");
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
    std::string struct_decl(const ir::ClassDecl& c) {
        std::string out = "Public Type " + ident(c.name.value_or(simple(c.qname.value_or("S")))) + "\n";
        for (const ir::Node* m : c.members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                where_ = c.qname.value_or("") + "." + f->sym->name;
                out += "    " + decl(ident(f->sym->name), f->type ? f->type : f->sym->type) + "\n";
            } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                if (md->kind == "ctor" && md->params.empty()) continue;
                decline("a method or constructor of the struct " + c.qname.value_or("") + " (" + md->name.value_or("?") + "): VB6's Type holds data only");
            } else {
                decline("a member of the struct " + c.qname.value_or("") + " VB6's Type cannot hold");
            }
        }
        return out + "End Type\n\n";
    }

    std::string module_body(const ir::ClassDecl& c) {
        std::string out;
        std::string entry;
        for (const ir::Node* m : c.members) {
            if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                where_ = f->sym->name;
                out += "Public " + decl(ident(f->sym->name), f->type ? f->type : f->sym->type) + "\n";
            }
        }
        std::string init;
        for (const ir::Node* m : c.members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr || f->init == nullptr) continue;
            where_ = f->sym->name;
            init += "    " + ident(f->sym->name) + " = " + expr(f->init).code + "\n";
        }
        out += "\n";
        for (const ir::Node* m : c.members) {
            const auto* md = ir::get<ir::MethodDecl>(m);
            if (md == nullptr || md->kind != "method") continue;
            procedure(*md, out, entry, init);
        }
        if (entry.empty()) decline("no Main to start the program");
        return out;
    }

    void procedure(const ir::MethodDecl& md, std::string& out, std::string& entry, const std::string& init) {
        const std::string raw = md.name.value_or("");
        where_ = raw;
        names_.clear();
        used_.clear();
        dims_.clear();
        loops_.clear();
        struct_params_.clear();
        out_.clear();
        depth_ = 1;
        const bool fn = md.ret && !std::holds_alternative<ir::VoidType>(md.ret->body);
        const bool is_main = raw == "Main" || raw == "main";
        fn_name_ = is_main ? "Main_" : ident(raw);
        std::string params;
        std::vector<std::string> copies;
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            if (std::holds_alternative<ir::ArrayType>(type->body)) {
                params += (i ? ", " : "") + std::string("ByRef ") + local(p->sym->name) + "() As " + base_type(type);
                continue;
            }
            const auto* ct = class_type_of(type);
            if (ct != nullptr && structs_.contains(ct->name)) {   // (a Type cannot be passed ByVal: it is copied on entry)
                const std::string n = local(p->sym->name);
                params += (i ? ", " : "") + std::string("ByRef ") + n + "_in As " + base_type(type);
                dims_.push_back("Dim " + n + " As " + base_type(type));
                copies.push_back(n + " = " + n + "_in");
                continue;
            }
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            params += (i ? ", " : "") + std::string(by_ref ? "ByRef " : "ByVal ") + decl(local(p->sym->name), type);
        }
        std::vector<ir::Node*> stmts;
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one != nullptr) {
                if (const auto* b = ir::get<ir::Block>(*one)) stmts = b->stmts;
                else stmts = {*one};
            }
        } else {
            stmts = std::get<std::vector<ir::Node*>>(md.body);
        }
        for (const std::string& c : copies) line(c);
        if (is_main) {
            const std::string i2 = init;
            out_ += i2;
        }
        for (ir::Node* s : stmts) stmt(s);
        std::string text = std::string("Public ") + (fn ? "Function " : "Sub ") + (is_main ? "Main_" : ident(raw)) + "(" + params + ")" + (fn ? " As " + base_type(md.ret) : "") + "\n";
        for (const std::string& d : dims_) text += "    " + d + "\n";
        text += out_ + std::string("End ") + (fn ? "Function" : "Sub") + "\n\n";
        out += text;
        if (is_main) {
            const bool code = fn;
            entry = "Main_";
            out += std::string("Public Sub Main()\n    ") + (code ? "ExitWith Main_()" : "Call Main_") + "\nEnd Sub\n\n";
        }
    }

    static std::string runtime() {
        return "Attribute VB_Name = \"CbRt\"\nOption Explicit\n\n"
               "Private Declare Function GetStdHandle Lib \"kernel32\" (ByVal nStdHandle As Long) As Long\n"
               "Private Declare Function WriteFile Lib \"kernel32\" (ByVal hFile As Long, ByRef lpBuffer As Any, ByVal nNumberOfBytesToWrite As Long, ByRef lpNumberOfBytesWritten As Long, ByVal lpOverlapped As Long) As Long\n"
               "Private Declare Sub ExitProcess Lib \"kernel32\" (ByVal uExitCode As Long)\n\n"
               "Public Sub WriteText(ByVal s As String)\n    Dim b() As Byte, n As Long\n    If Len(s) = 0 Then Exit Sub\n    b = StrConv(s, vbFromUnicode)\n"
               "    WriteFile GetStdHandle(-11), b(0), UBound(b) + 1, n, 0\nEnd Sub\n\n"
               "Public Sub WriteLine(ByVal s As String)\n    WriteText s & vbLf\nEnd Sub\n\n"
               "Public Sub ExitWith(ByVal code As Long)\n    ExitProcess code\nEnd Sub\n";
    }
};

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units) {
    Emitter emitter(units);
    return emitter.run();
}

std::optional<std::filesystem::path> find_vb6() {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto env = fs::get_env("CB_VB6"); env && is_file(fs::from_text(*env))) return fs::from_text(*env);
    for (const char* p : {"C:/Program Files (x86)/Microsoft Visual Studio/VB98/VB6.EXE", "C:/Program Files/Microsoft Visual Studio/VB98/VB6.EXE"})
        if (is_file(p)) return stdfs::path(p);
    return std::nullopt;
}

}  // namespace cb::translate::backends::vb6_l2
