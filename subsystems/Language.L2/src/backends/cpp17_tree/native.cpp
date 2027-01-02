// translate/backends/cpp17_tree/native.cpp -- see native.hpp.
#include "l2/backends/cpp17_tree/native.hpp"
#include "l2/backends/cpp17_tree/native_vector.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <tuple>
#include <utility>
#include <variant>

#include "core/big_stack.hpp"

namespace cb::translate::cpp17tree::native {

namespace {

using ir::Node;
using ir::TypeP;

// What this rule set cannot write: the construct and where it stands.
struct Declined {
    std::string what;
};

// A decompiler scalar's standard spelling: `int4` is std::int32_t, `xunknown8` std::uint64_t, `float8` double. Empty: not one.
std::string scalar_name(std::string_view n) {
    static const std::map<std::string_view, std::string_view, std::less<>> table = {
        {"int1", "std::int8_t"},        {"int2", "std::int16_t"},        {"int4", "std::int32_t"},       {"int8", "std::int64_t"},
        {"uint1", "std::uint8_t"},      {"uint2", "std::uint16_t"},      {"uint4", "std::uint32_t"},     {"uint8", "std::uint64_t"},
        {"xunknown1", "std::uint8_t"},  {"xunknown2", "std::uint16_t"},  {"xunknown4", "std::uint32_t"}, {"xunknown8", "std::uint64_t"},
        {"undefined", "std::uint8_t"},  {"undefined1", "std::uint8_t"},  {"undefined2", "std::uint16_t"}, {"undefined4", "std::uint32_t"},
        {"undefined8", "std::uint64_t"}, {"unkbyte1", "std::uint8_t"},   {"unkbyte2", "std::uint16_t"},  {"unkbyte4", "std::uint32_t"},
        {"unkbyte8", "std::uint64_t"},  {"unkbyte10", "double"},         {"xunknown10", "double"},       {"undefined10", "double"}, {"float4", "float"},             {"float8", "double"},           {"float10", "long double"},
        {"bool", "std::uint8_t"},               {"code", "void"},                {"void", "void"},               {"char", "char"}};
    const auto it = table.find(n);
    if (it != table.end()) return std::string(it->second);
    // (a scalar of an odd width, `unkuint5`: the next standard width holds it)
    for (const std::string_view stem : {std::string_view("unkbyte"), std::string_view("unkuint"), std::string_view("unkint"), std::string_view("xunknown"), std::string_view("uint"), std::string_view("int")})
        if (n.size() == stem.size() + 1 && n.starts_with(stem) && n.back() >= '3' && n.back() <= '7') {
            const bool sign = stem == "unkint" || stem == "int";
            const int width = n.back() <= '4' ? (n.back() == '3' ? 4 : 4) : 8;
            return std::string(sign ? (width == 4 ? "std::int32_t" : "std::int64_t") : (width == 4 ? "std::uint32_t" : "std::uint64_t"));
        }
    // (a value of a width the processor's registers have, or an x87 one: its bytes)
    for (const std::string_view stem : {std::string_view("unkbyte"), std::string_view("unkuint"), std::string_view("unkint"), std::string_view("xunknown"), std::string_view("undefined")})
        if (n.starts_with(stem) && n.size() > stem.size() && n.size() <= stem.size() + 2 && n.substr(stem.size()).find_first_not_of("0123456789") == std::string_view::npos) {
            const int width = std::atoi(std::string(n.substr(stem.size())).c_str());
            if (width >= 9 && width <= 64) return "cb_bytes<" + std::to_string(width) + ">";
        }
    return std::string();
}

// The sizes in an engine helper's name: SUB84 is 4 bytes of an 8-byte value, ZEXT416 a 4-byte value as 16, SEXT816 an 8-byte as 16, CONCAT44 a 4-byte high and a 4-byte low piece.
bool helper_sizes(std::string_view name, std::string& kind, int& a, int& b) {
    static const std::set<int> sizes = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 20, 24, 28, 32, 40, 48, 56, 64};
    for (const char* k : {"SUB", "ZEXT", "SEXT", "CONCAT"}) {
        const std::string_view stem(k);
        if (!name.starts_with(stem) || name.size() < stem.size() + 2) continue;
        const std::string_view digits = name.substr(stem.size());
        if (digits.find_first_not_of("0123456789") != std::string_view::npos) continue;
        for (std::size_t cut = 1; cut < digits.size(); ++cut) {
            const int x = std::atoi(std::string(digits.substr(0, cut)).c_str()), y = std::atoi(std::string(digits.substr(cut)).c_str());
            if (!sizes.contains(x) || !sizes.contains(y) || digits[cut] == '0') continue;
            if (stem == "SUB" && y > x) continue;
            if ((stem == "ZEXT" || stem == "SEXT") && y < x) continue;
            kind = std::string(stem);
            a = x;
            b = y;
            return true;
        }
    }
    return false;
}

std::string prim_text(const ir::PrimType& p) {
    switch (p.prim) {
        case ir::Prim::Bool: return "std::uint8_t";   // (the decompiler's bool is a byte: C++'s would make 0 or 1 of it)
        case ir::Prim::I8: return "std::int8_t";
        case ir::Prim::I16: return "std::int16_t";
        case ir::Prim::I32: return "std::int32_t";
        case ir::Prim::I64: return "std::int64_t";
        case ir::Prim::U8: return "std::uint8_t";
        case ir::Prim::U16: return "std::uint16_t";
        case ir::Prim::U32: return "std::uint32_t";
        case ir::Prim::U64: return "std::uint64_t";
        case ir::Prim::F32: return "float";
        case ir::Prim::F64: return "double";
        case ir::Prim::F80: return "long double";
        case ir::Prim::Char: return "char";
    }
    return "int";
}

bool is_ptr(const TypeP& t) { return t && std::holds_alternative<ir::PtrType>(t->body); }
bool is_fnptr(const TypeP& t) { return t && std::holds_alternative<ir::FnPtrType>(t->body); }
bool is_prim(const TypeP& t) { return t && std::holds_alternative<ir::PrimType>(t->body); }
bool is_scalar_class(const TypeP& t) {
    const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr;
    return c != nullptr && !scalar_name(c->name).empty() && c->name != "code";
}
bool is_float_type(const TypeP& t) {
    if (const auto* p = t ? std::get_if<ir::PrimType>(&t->body) : nullptr) return p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64 || p->prim == ir::Prim::F80;
    if (const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr) return c->name == "float4" || c->name == "float8" || c->name == "float10";
    return false;
}

std::string string_literal(const std::string& s) {
    std::string out = "\"";
    for (const unsigned char c : s) {
        switch (c) {
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            default:
                if (c < 0x20 || c >= 0x7f) out += std::format("\\x{:02x}\"\"", c);   // ("" ends the escape, so a digit after it is not part of it)
                else out.push_back(static_cast<char>(c));
        }
    }
    return out + "\"";
}

// Precedences, high binds tighter.
constexpr int kPrimary = 17, kPostfix = 16, kUnary = 15, kAssign = 2, kCond = 3;

int binary_precedence(std::string_view op) {
    if (op == "*" || op == "/" || op == "%") return 13;
    if (op == "+" || op == "-") return 12;
    if (op == "<<" || op == ">>") return 11;
    if (op == "<" || op == "<=" || op == ">" || op == ">=") return 10;
    if (op == "==" || op == "!=") return 9;
    if (op == "&") return 8;
    if (op == "^") return 7;
    if (op == "|") return 6;
    if (op == "&&") return 5;
    if (op == "||") return 4;
    if (op == ",") return 1;
    return 12;
}

}  // namespace

std::string before_1998(std::string_view s) {
    static const std::map<std::string, std::string, std::less<>> words = {
        {"int8_t", "signed char"}, {"int16_t", "short"}, {"int32_t", "int"}, {"int64_t", "__int64"}, {"uint8_t", "unsigned char"}, {"uint16_t", "unsigned short"}, {"uint32_t", "unsigned int"},
        {"uint64_t", "unsigned __int64"}, {"uintptr_t", "unsigned int"}, {"nullptr_t", "void *"}, {"nullptr", "0"}, {"bool", "int"}, {"true", "1"}, {"false", "0"}};
    const auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    const auto closing = [&](std::size_t at, char open, char close) {   // where the bracket at `at` closes
        int depth = 0;
        for (std::size_t i = at; i < s.size(); ++i) {
            if (s[i] == '"' || (s[i] == '\'' && open == '(')) {
                const char quote = s[i];
                for (++i; i < s.size() && s[i] != quote; ++i) i += s[i] == '\\';
            } else if (s[i] == open) {
                ++depth;
            } else if (s[i] == close && --depth == 0) {
                return i;
            }
        }
        return std::string_view::npos;
    };
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        if (s[i] == '"' || s[i] == '\'') {
            const std::size_t from = i;
            const char quote = s[i];
            for (++i; i < s.size() && s[i] != quote; ++i) i += s[i] == '\\';
            i = std::min(i + 1, s.size());
            out += s.substr(from, i - from);
            continue;
        }
        if (s.substr(i, 2) == "//") return out += s.substr(i);
        if (s.substr(i, 2) == "::" && (out.empty() || (!letter(out.back()) && (out.back() != '>' || out.ends_with("->"))))) {   // (a name of the whole program's: there is no other it could be)
            i += 2;
            continue;
        }
        if (!letter(s[i])) {
            out += s[i++];
            continue;
        }
        std::size_t end = i;
        while (end < s.size() && letter(s[end])) ++end;
        std::string_view word = s.substr(i, end - i);
        if (word == "std" && s.substr(end, 2) == "::") {
            i = end + 2;
            continue;
        }
        if (word == "cb_whole" && s.substr(end, 2) == "::") {   // (a function of the whole program's where a method has its name)
            out += "::";
            i = end + 2;
            continue;
        }
        if ((word == "static_cast" || word == "reinterpret_cast") && end < s.size() && s[end] == '<') {
            const std::size_t type_end = closing(end, '<', '>');
            const std::size_t value_end = type_end != std::string_view::npos && type_end + 1 < s.size() && s[type_end + 1] == '(' ? closing(type_end + 1, '(', ')') : std::string_view::npos;
            if (value_end != std::string_view::npos) {
                const std::string type = before_1998(s.substr(end + 1, type_end - end - 1)), value = before_1998(s.substr(type_end + 2, value_end - type_end - 2));
                out += "((" + type + ")(" + value + "))";
                i = value_end + 1;
                continue;
            }
        }
        if (word == "override") {
            while (!out.empty() && out.back() == ' ') out.pop_back();
        } else if (word.size() > 3 && word.ends_with("ull") && std::isdigit(static_cast<unsigned char>(word[0])) != 0) {
            out += std::string(word.substr(0, word.size() - 3)) + "ui64";
        } else if (const auto it = words.find(word); it != words.end()) {
            out += it->second;
            if (s.substr(end, 3) == "(0)" && word == "uint64_t") {   // (`std::uint64_t(0)`: two words make no conversion)
                out.resize(out.size() - it->second.size());
                out += "((" + it->second + ")0)";
                end += 3;
            }
        } else {
            out += word;
        }
        i = end;
    }
    return out;
}

namespace {

class Writer {
public:
    Writer(std::span<Node* const> units, const Options& options) : units_(units), options_(options) {}
    Output run();

private:
    // ---- the program
    std::span<Node* const> units_;
    const Options& options_;
    std::vector<Span> spans_;
    std::size_t counted_to_ = 0, counted_lines_ = 0;   // (the lines in out_ up to counted_to_)
    std::size_t line_now() {   // the number of the line the next one written takes
        if (counted_to_ > out_.size()) counted_to_ = counted_lines_ = 0;   // (taken back: counted again)
        for (; counted_to_ < out_.size(); ++counted_to_) counted_lines_ += out_[counted_to_] == '\n';
        return counted_lines_ + 1;
    }
    std::vector<Node*> classes_, functions_, globals_;
    std::map<std::string, Node*> class_by_name_, function_by_name_;
    std::vector<std::string> declined_;
    std::set<std::string> records_written_;
    std::map<std::string, const ir::RecordType*> records_;
    std::string where_;
    const ir::ClassDecl* current_class_ = nullptr;
    // The classes, `cls` or its bases, that declare a field `name`: `cls` alone when it does (it hides its bases'); else every base's
    // that does, by their qnames -- more than one is a name C++ cannot find unqualified.
    void field_declarers(const ir::ClassDecl& cls, const std::string& name, std::vector<std::string>& out, int depth = 0) const {
        if (depth > 32) return;
        for (Node* m : cls.members)
            if (const auto* f = ir::get<ir::FieldDecl>(m); f != nullptr && f->sym && f->sym->name == name) {
                out.push_back(cls.qname.value_or(cls.name.value_or("")));
                return;
            }
        const auto base = [&](const TypeP& t) {
            if (const auto* ct = t ? std::get_if<ir::ClassType>(&t->body) : nullptr)
                if (const auto it = class_by_name_.find(ct->name); it != class_by_name_.end())
                    if (const auto* bc = ir::get<ir::ClassDecl>(it->second)) field_declarers(*bc, name, out, depth + 1);
        };
        base(cls.extends);
        for (const TypeP& b : cls.implements) base(b);
    }
    // The method `name` of `args` parameters the class `of` (a qname) declares or inherits, if one does
    static constexpr std::size_t kAnyArity = static_cast<std::size_t>(-1);   // (declared_method: one of the name taking something, whatever its number)
    const ir::MethodDecl* declared_method(const std::string& of, const std::string& name, std::size_t args, int depth = 0) const {
        if (depth > 32) return nullptr;
        const auto it = class_by_name_.find(of);
        const auto* cls = it != class_by_name_.end() ? ir::get<ir::ClassDecl>(it->second) : nullptr;
        if (cls == nullptr) return nullptr;
        for (Node* m : cls->members)
            if (const auto* md = ir::get<ir::MethodDecl>(m); md != nullptr && md->name && *md->name == name && (args == kAnyArity ? md->params.size() > 0 : md->params.size() == args)) return md;
        std::vector<TypeP> bases = cls->implements;
        bases.insert(bases.begin(), cls->extends);
        for (const TypeP& b : bases)
            if (const auto* ct = b ? std::get_if<ir::ClassType>(&b->body) : nullptr)
                if (const auto* md = declared_method(ct->name, name, args, depth + 1)) return md;
        return nullptr;
    }
    // the arguments of a constructor of the class `of` (a qname), each as the constructor of their number takes it (of several, the one of their types)
    std::string ctor_args(const std::string& of, const std::vector<Node*>& args) {
        const auto it = class_by_name_.find(of);
        const auto* cls = it != class_by_name_.end() ? ir::get<ir::ClassDecl>(it->second) : nullptr;
        const ir::MethodDecl* ctor = nullptr;
        if (cls != nullptr)
            for (Node* m : cls->members)
                if (const auto* md = ir::get<ir::MethodDecl>(m); md != nullptr && md->kind && *md->kind == "ctor" && md->params.size() == args.size()) {
                    bool exact = true;
                    for (std::size_t i = 0; i < args.size(); ++i) {
                        const auto* pp = ir::get<ir::Param>(md->params[i]);
                        exact = exact && pp != nullptr && pp->type && args[i]->type && *pp->type == *args[i]->type;
                    }
                    ctor = md;
                    if (exact) break;
                }
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const auto* pp = ctor != nullptr ? ir::get<ir::Param>(ctor->params[i]) : nullptr;
            out += (i ? ", " : "") + (pp != nullptr ? coerced(args[i], pp->type, kAssign + 1) : expr(args[i], kAssign + 1));
        }
        return out;
    }
    // `field` as the class `of` (a qname) reaches it: qualified by the base that declares it when two of its bases do
    std::string member_of(const std::string& of, const ir::Sym* sym, const std::string& field) const {
        const auto it = class_by_name_.find(of);
        const auto* cls = it != class_by_name_.end() ? ir::get<ir::ClassDecl>(it->second) : nullptr;
        if (cls == nullptr) return field;
        std::vector<std::string> by;
        field_declarers(*cls, field, by);
        if (by.size() < 2) return field;
        const std::string owner = sym != nullptr ? sym->owner.value_or("") : std::string();
        return "::" + (std::find(by.begin(), by.end(), owner) != by.end() ? owner : by.front()) + "::" + field;
    }
    std::string class_pointed_to(const TypeP& t) const {
        const auto* pt = t ? std::get_if<ir::PtrType>(&t->body) : nullptr;
        const auto* ct = pt != nullptr && pt->to ? std::get_if<ir::ClassType>(&pt->to->body) : nullptr;
        return ct != nullptr ? ct->name : std::string();
    }
    std::map<std::string, TypeP> local_types_;   // the locals of the function being written
    std::map<std::string, TypeP> global_types_;  // the globals as the unit declares them

    // ---- text
    std::string out_;
    int depth_ = 0;
    void line(const std::string& s) { out_ += std::string(static_cast<std::size_t>(depth_) * 4, ' ') + (old() ? before_1998(s) : s) + "\n"; }
    bool old() const { return options_.before_1998 && !c_mode_; }
    void blank() {
        if (!out_.empty() && out_.back() == '\n' && (out_.size() < 2 || out_[out_.size() - 2] != '\n')) out_ += "\n";
    }
    [[noreturn]] static void decline(std::string what) { throw Declined{std::move(what)}; }

    // ---- types
    std::string type_text(const TypeP& t);
    std::string decl(const TypeP& t, const std::string& name);
    std::string base_type(const TypeP& t);
    void collect_records(const TypeP& t);

    // ---- the classes
    static std::string scope_of(const std::string& qname);
    static std::string leaf_of(const std::string& qname);
    std::vector<Node*> classes_in_order() const;
    void write_records();
    void write_class(Node* node);
    std::string params_text(const std::vector<Node*>& params, bool names);
    std::string method_head(const ir::ClassDecl& c, const ir::MethodDecl& m, bool in_class);
    void write_method_body(const ir::ClassDecl& c, Node* node);
    void write_function(Node* node);
    void write_objects();
    void write_global(Node* node);
    // A call of a function that returns an object, given the place for it as its first argument: what the compilers of before 1998 make of such a call.
    static bool returns_object(const ir::Call& c) {
        const auto* nm = c.target != nullptr ? ir::get<ir::Name>(c.target) : nullptr;
        const ir::Sym* s = c.sym ? c.sym.get() : nm != nullptr ? nm->sym.get() : nullptr;
        return s != nullptr && std::find(s->flags.begin(), s->flags.end(), "returns-object") != s->flags.end();
    }
    std::string with_place(const ir::Call& c) {
        std::string words, given;
        for (Node* x : c.args) {
            words += words.empty() ? "int" : ", int";
            given += (given.empty() ? "" : ", ") + mk_cast("int", expr(x));
        }
        if (!c.sym) {
            const std::string& name = ir::get<ir::Name>(c.target)->sym->name;
            return "((int (" + std::string(clears_.contains(name) ? "__stdcall " : "") + "*)(" + words + "))" + name + ")(" + given + ")";
        }
        const auto* u = ir::get<ir::Unary>(c.target);
        const std::string object = ir::is<ir::This>(c.target) ? std::string("this") : expr(u != nullptr && u->op == "*" ? u->x : c.target, kPostfix), of = c.sym->owner.value_or("");
        return "(" + object + "->*(int (" + of + "::*)(" + words + "))&" + of + "::" + c.sym->name + ")(" + given + ")";
    }
    std::string own_name(const ir::MethodDecl& m) const { return (m.name && clears_.contains(*m.name) ? "__stdcall " : "") + m.name.value_or("f"); }   // (with its calling convention)
    void write_prototype(Node* node);

    // ---- statements and expressions
    void stmt(Node* s);
    void body(const ir::Suite& suite);
    void block_body(const std::vector<Node*>& stmts);
    std::string expr(Node* e, int min_prec = 0);
    std::string coerced(Node* value, const TypeP& want, int min_prec);   // the value, converted when it is a pointer and a number is wanted (or the other way round)
    TypeP type_of(Node* n);
    TypeP element_of(const ir::Index& ix);
    Node* fold_piece(Node* object, long& extra);   // `(a + 32)._0_4_`: the array and the 32 bytes to add to the piece's offset
    TypeP ret_type_;
    std::string expr_inner(Node* e, int& prec);
    std::string args_text(const std::vector<Node*>& args);
    // The text (and precedence) of each argument of the calls being written. A call writes its arguments, then again with what its function wants
    // of them: written anew each time, the work doubled with every call inside a call (txfaux.dll of Windows 2000: more than an hour).
    std::map<const Node*, std::optional<std::pair<std::string, int>>> argument_text_;
    std::string lit_text(Node* e);
    std::string cast_text(Node* e);
    std::string pointer_sum_assign(const ir::Assign& a, Node* place, Node* bare_value);
    std::string value_call(Node* e);
    static bool is_zero_lit(Node* e);
    // a conversion of `x` to `type`: what C++ needs (cb_cast: a pointer from a number, a number from a pointer, one pointer from another, one number from another) or, in the C unit, a C cast
    // A throw in C is the runtime's call the original binary makes: _CxxThrowException(the object's address, its throw information).
    // The tree holds the object as `*pointer` (what the program built it in); the throw information is the runtime's own record, which the tree does not keep.
    std::string c_throw(Node* x) {
        if (x == nullptr) return "_CxxThrowException(0, 0)";   // (a rethrow)
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && u->op == "*" && !u->postfix) x = u->x;
        else decline("a throw of a value that is not an object in memory");
        while (const auto* cast = ir::get<ir::Cast>(x)) x = cast->x;   // (the address as it is: the class the program throws may not be one C declares)
        return "_CxxThrowException((void *)(" + expr(x, kAssign + 1) + "), 0)";
    }
    std::string mk_cast(const std::string& type, const std::string& x) const { return c_mode_ || options_.before_1998 ? "((" + type + ")(" + x + "))" : "cb_cast<" + type + ">(" + x + ")"; }
    // a pointer, or what may be one, as the number it is. (Before 1998 by its type where that is known: code made without optimisation would call a helper.)
    std::string number_of(Node* x) {
        const TypeP t = old() ? type_of(x) : TypeP();
        if (t && (is_ptr(t) || std::holds_alternative<ir::ArrayType>(t->body))) return "((unsigned int)(" + expr(x) + "))";
        if (t && (is_prim(t) || is_scalar_class(t))) return "((" + type_text(t) + ")(" + expr(x) + "))";
        return "cb_num(" + expr(x) + ")";
    }
    // a structure of two words by value (a POINT)
    static bool is_pair(const Node* x) {
        const auto* c = x != nullptr && x->type ? std::get_if<ir::ClassType>(&x->type->body) : nullptr;
        return c != nullptr && c->name == "cb_pair";
    }
    // whether a number of 32 bits has a sign, as it is written or as the engine says it (nothing: no such number, or one of which the engine only knows the bytes)
    static std::optional<bool> has_sign(const TypeP& t, bool written) {
        if (const auto* p = t ? std::get_if<ir::PrimType>(&t->body) : nullptr) return p->prim == ir::Prim::I32 ? std::optional(true) : p->prim == ir::Prim::U32 ? std::optional(false) : std::nullopt;
        const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr;
        if (c == nullptr || (!written && c->name != "int4" && c->name != "uint4")) return std::nullopt;
        const std::string as = scalar_name(c->name);
        return as == "std::int32_t" ? std::optional(true) : as == "std::uint32_t" ? std::optional(false) : std::nullopt;
    }
    // A comparison of two numbers the program compares with their signs (or without them), one of which is declared the other way: a variable outside the functions that
    // another function uses otherwise (WB32's 42fac0 is `if (1 < g47aa3c)`, by jle). Converted for it; nothing where the declarations say what the program does.
    std::string compared(const ir::Binary& b, int prec) {
        struct Side {
            Node* x = nullptr;
            bool literal = false;
            std::optional<bool> is, written;
        };
        bool large = false;   // (a number that is none of an `int`: it says itself how it is compared)
        const auto side = [&](Node* x) {
            const Node* bare = x;
            while (true) {
                if (const auto* p = ir::get<ir::Paren>(bare)) bare = p->x;
                else if (const auto* c = ir::get<ir::Cast>(bare)) bare = c->x;
                else break;
            }
            if (const auto* lit = ir::get<ir::Lit>(bare); lit != nullptr) {
                const auto* i = std::get_if<std::int64_t>(&lit->value);
                const auto* u = std::get_if<std::uint64_t>(&lit->value);
                large = large || !((i != nullptr && *i >= INT32_MIN && *i <= INT32_MAX) || (u != nullptr && *u <= static_cast<std::uint64_t>(INT32_MAX)));
            }
            return Side{x, ir::is<ir::Lit>(bare), x != nullptr ? has_sign(x->type, false) : std::nullopt, has_sign(type_of(x), true)};
        };
        const Side l = side(b.left), r = side(b.right);
        if (large || (l.literal && r.literal) || (!l.literal && (!l.is || !l.written)) || (!r.literal && (!r.is || !r.written))) return std::string();
        const bool sign = (l.literal || *l.is) && (r.literal || *r.is);   // (C compares without signs where either has none)
        const bool now = (l.literal || *l.written) && (r.literal || *r.written);
        if (sign == now) return std::string();
        const auto text = [&](const Side& s, int min) {
            if (s.literal || *s.written == sign) return expr(s.x, min);
            return mk_cast(sign ? "std::int32_t" : "std::uint32_t", expr(s.x, kAssign + 1));
        };
        return text(l, prec) + " " + b.op + " " + text(r, prec + 1);
    }
    // a store into a place whose type is not known here (or not the value's): the value converted to what the place is
    std::string stored(Node* place, Node* value) {
        if (old()) {
            const Node* bare = value;
            while (const auto* cast = ir::get<ir::Cast>(bare)) bare = cast->x;
            const auto* name = ir::get<ir::Name>(bare);
            const bool function = name != nullptr && name->sym && (name->sym->kind == ir::SymKind::Function || (name->sym->name.starts_with("sub_") && !global_types_.contains(name->sym->name)));   // (no template takes a function of C)
            const TypeP held = type_of(place);
            if (held && (is_fnptr(held) || (is_ptr(held) && std::get<ir::PtrType>(held->body).to && std::holds_alternative<ir::FnType>(std::get<ir::PtrType>(held->body).to->body))))   // (nor a pointer to a function by reference)
                return "cb_set(*(void **)&(" + expr(place, kAssign + 1) + "), (void *)(" + expr(value, kAssign + 1) + "))";
            const std::string given = function ? "(void *)" + name->sym->name : expr(value, kAssign + 1);
            if (const auto* variable = ir::get<ir::Name>(place); variable != nullptr && variable->sym && variable->sym->kind == ir::SymKind::Local && held && (is_ptr(held) || is_prim(held)))
                return expr(place, kUnary) + " = " + mk_cast(type_text(held), given);
            // (a word, stored as the word it is: code made without optimisation has a jump where cb_set ends, which a store of the source has not -- WB32's 42fda0)
            if (!ir::is<ir::Name>(place) && held && (is_ptr(held) || has_sign(held, true))) return "*(unsigned int *)&(" + expr(place, kAssign + 1) + ") = (unsigned int)(" + given + ")";
            return "cb_set(" + expr(place, kAssign + 1) + ", " + given + ")";
        }
        return expr(place, kUnary) + " = cb_cast<std::remove_reference_t<decltype(" + expr(place) + ")>>(" + expr(value, kAssign + 1) + ")";
    }
    // a function the C library's headers declare: they are read before 1998's C++ without a namespace to keep the program's own declaration in, so a call goes
    // through its address, as the function of any arguments the code takes it for
    bool in_headers(const std::string& name) const {
        static const std::set<std::string> names = {
            "_CxxThrowException", "_errno", "_exit", "_filbuf", "_flsbuf", "_itoa", "_ltoa", "_ultoa", "_isctype", "_memccpy", "_memicmp", "_purecall", "_snprintf", "_splitpath", "_makepath", "_strdup", "_stricmp",
            "_strlwr", "_strnicmp", "_strrev", "_strupr", "_vsnprintf", "_wcsicmp", "abort", "abs", "atexit", "atof", "atoi", "atol", "bsearch", "calloc", "exit", "fclose", "fflush", "fgetc", "fgets", "fopen", "fprintf",
            "fputc", "fputs", "fread", "free", "fseek", "ftell", "fwrite", "getenv", "isalnum", "isalpha", "isdigit", "islower", "isprint", "isspace", "isupper", "isxdigit", "labs", "ldiv", "malloc", "mbstowcs", "mbtowc",
            "memchr", "memcmp", "memcpy", "memmove", "memset", "printf", "putenv", "qsort", "rand", "realloc", "remove", "rename", "setlocale", "sprintf", "srand", "sscanf", "strcat", "strchr", "strcmp", "strcoll", "strcpy",
            "strcspn", "strdup", "strerror", "strlen", "strncat", "strncmp", "strncpy", "strpbrk", "strrchr", "strspn", "strstr", "strtod", "strtok", "strtol", "strtoul", "system", "tolower", "toupper", "vfprintf",
            "vsprintf", "wcscat", "wcschr", "wcscmp", "wcscpy", "wcslen", "wcsncmp", "wcsncpy", "wcsrchr", "wcstombs", "wctomb"};
        return old() && names.contains(name);
    }
    std::string by_address(const std::string& name, const std::string& arguments) const { return "((" + result_word() + " (*)(...))" + name + ")(" + arguments + ")"; }
    // the end of a function that gives a value and gives none there: before 1998 the compiler wants a return (what is in the result's register stays)
    std::string unset_result() {
        if (!old() || !ret_type_ || std::holds_alternative<ir::VoidType>(ret_type_->body) || !(is_ptr(ret_type_) || is_prim(ret_type_) || is_scalar_class(ret_type_))) return ";";
        return " { " + type_text(ret_type_) + " as_it_is; return as_it_is; }";
    }
    // a function that gives a value, with a loop without an end as its last statement and no `return` anywhere: Visual C++ 4 does not take it without one (C2202), and makes
    // no code of it there
    bool never_ends(Node* function, const std::vector<Node*>& stmts) {
        if (!old() || unset_result() == ";" || stmts.empty()) return false;
        const auto always = [](const Node* cond) {
            const auto* l = ir::get<ir::Lit>(cond);
            const auto* i = l != nullptr ? std::get_if<std::int64_t>(&l->value) : nullptr;
            const auto* u = l != nullptr ? std::get_if<std::uint64_t>(&l->value) : nullptr;
            const auto* b = l != nullptr ? std::get_if<bool>(&l->value) : nullptr;
            return cond == nullptr || (i != nullptr && *i != 0) || (u != nullptr && *u != 0) || (b != nullptr && *b);
        };
        const Node* last = stmts.back();
        for (const ir::Block* inside = ir::get<ir::Block>(last); inside != nullptr && !inside->stmts.empty(); inside = ir::get<ir::Block>(last)) last = inside->stmts.back();   // (the whole body may be one block)
        const auto* w = ir::get<ir::While>(last);
        const auto* d = ir::get<ir::DoWhile>(last);
        if (!(w != nullptr && always(w->cond)) && !(d != nullptr && always(d->cond))) return false;
        return std::ranges::none_of(ir::walk(function), [](const Node* n) { return ir::is<ir::Return>(n); });
    }
    // an array bigger than the program's whole memory, which nothing names: a place the engine took for a variable (C1126)
    bool no_variable(const ir::Local& l) const {
        const auto* a = l.type ? std::get_if<ir::ArrayType>(&l.type->body) : nullptr;
        return old() && a != nullptr && a->count && *a->count >= 0x40000000u && l.init == nullptr && !named_.contains(l.sym->name);
    }
    std::set<std::string> named_;   // the variables the function being written names
    // the slot a call through an object's table is of, and with how many arguments
    static std::optional<std::pair<std::int64_t, std::size_t>> slot_of(const ir::Call& c) {
        constexpr std::int64_t kMostSlots = 512;
        if (c.args.size() < 2) return std::nullopt;
        const Node* at = c.args[1];
        while (const auto* cast = ir::get<ir::Cast>(at)) at = cast->x;
        const auto* literal = ir::get<ir::Lit>(at);
        std::optional<std::int64_t> number;
        if (literal != nullptr) {
            if (const auto* i = std::get_if<std::int64_t>(&literal->value)) number = *i;
            if (const auto* u = std::get_if<std::uint64_t>(&literal->value); u != nullptr && *u < static_cast<std::uint64_t>(kMostSlots)) number = static_cast<std::int64_t>(*u);
        }
        if (!number || *number < 0 || *number >= kMostSlots) return std::nullopt;
        return std::pair(*number, c.args.size() - 2);
    }
    std::string outside() const { return c_mode_ || options_.before_1998 ? "" : "cbx::"; }   // (where what the program names and does not hold is declared)
    // the same for a call of `name`: a method of that name (MFC's CDC::SaveDC, whose code calls Windows' SaveDC) would be found first
    std::string outside(const std::string& name) const { return old() && !c_mode_ && method_names_.contains(name) ? "cb_whole::" : outside(); }
    std::set<std::string> method_names_;
    // a goto from outside a try block to a label inside it (C++ refuses the jump): the goto sets a flag and goes to a label before the try, whose first statement jumps on to the label
    std::map<const Node*, std::string> redirected_gotos_;      // the goto -> its label
    std::map<const Node*, std::vector<std::string>> try_entries_;   // the try -> the labels inside it that are jumped to from outside
    std::map<std::string, const Node*> label_try_;             // a label -> the try it is entered through
    std::map<const Node*, int> try_entry_id_;
    std::string stmt_kind_;   // (the kind of the statement being written: for what a decline says)
    std::set<std::string> moved_, raw_;   // the functions the C++ leaves to the companion: written as C from the tree, or as the engine's text
    bool c_unit_ = false;
    std::string strip_std(std::string t) const {   // (a type as the C unit spells it)
        if (!c_mode_) return t;
        for (std::size_t at = t.find("std::"); at != std::string::npos; at = t.find("std::")) t.erase(at, 5);
        return t;
    }
    std::string c_text_;
    std::vector<Span> c_spans_;
    std::vector<std::string> in_c_, as_text_, moved_why_;
    bool write_function_body(Node* node, bool want_head);
    void write_c_unit();
    void write_c_helpers();
    void write_link_aliases();
    void write_c_records();
    std::string word_ = "std::uint64_t";   // a pointer's width as a number (the unit's target)
    bool c_mode_ = false;   // the C unit: the same tree written as C (a function the C++ writer could not make compile)
    Node* statement_call_ = nullptr;   // the call that is a whole statement (its value is not used)
    std::set<std::string> extern_functions_, extern_variables_;
    std::set<std::string> direct_;                  // the imports the original calls through their slots: declared dllimport for the compilers of its time
    std::set<std::string> clears_;                  // the program's own functions that do ("clears:Name")
    std::set<std::string> stdcall_;                 // the imports a 32-bit program calls with the callee clearing the stack (their names are decorated with the bytes of their arguments)
    std::map<std::string, std::size_t> extern_arity_;   // the most arguments a call of each external gives
    std::map<std::string, std::size_t> declared_arity_;   // what an import takes, by its declaration (the unit's "stdcall:Name:bytes")
    std::set<std::string> vector_used_;             // the processor instructions the unit calls that native_vector writes (<immintrin.h>)
    bool vector_types_ = false;                     // the unit holds a 16- or 32-byte value (an array of unknown bytes of that size): `cb_bytes<N>`
    bool is_vector_array(const TypeP& t) const;
    std::set<std::string> wide_functions_;          // the functions that use an array of unknown bytes as a value (assigned, cast to): all such arrays are `cb_bytes<N>` in them
    bool wide_arrays_ = false;                      // (the one being written is one)
    std::set<std::string> pseudo_;                  // what the engine names for a processor instruction (cpuid, a vector operation): there is no function of that name
    std::string stdcall_word() const { return std::string(c_mode_ ? "uint32_t" : "std::uint32_t"); }
    std::string argument_word() const { return strip_std(options_.word == 4 ? "std::uint32_t" : "std::uint64_t"); }
    std::string result_word() const { return strip_std(options_.word == 4 && old() ? "std::uint32_t" : "std::uint64_t"); }
    bool used_end_label_ = false;
    void collect_externals();
    void write_helpers();
    void write_joins();
    void write_support();
    void write_support_before_1998();
    void write_vcall_before_1998();
    void write_slots_before_1998();

    void collect_units();
    void walk_types(Node* root);
};

// ---------------------------------------------------------------------------------------------------------------- types

std::string Writer::base_type(const TypeP& t) {
    if (!t) return strip_std("std::uint64_t");
    return strip_std(std::visit(
        [&](const auto& b) -> std::string {
            using B = std::decay_t<decltype(b)>;
            if constexpr (std::is_same_v<B, ir::PrimType>) return prim_text(b);
            else if constexpr (std::is_same_v<B, ir::VoidType>) return "void";
            else if constexpr (std::is_same_v<B, ir::ClassType>) {
                const std::string s = scalar_name(b.name);
                if (b.name == "BADTYPE") return word_;   // (a type the engine could not make out)
                if (!c_mode_ && s.empty()) {   // (a class of the C++ library the program names, as the library names it)
                    static const std::set<std::string> library = {"bad_exception", "bad_alloc", "bad_cast", "bad_typeid", "bad_array_new_length", "exception", "type_info", "length_error", "out_of_range",
                                                                  "invalid_argument", "domain_error", "runtime_error", "logic_error", "range_error", "overflow_error", "underflow_error", "system_error", "bad_function_call"};
                    if (library.contains(b.name) && !class_by_name_.contains(b.name)) return "::std::" + b.name;
                }
                if (c_mode_ && s.starts_with("cb_bytes<")) decline("a processor register's bytes (in C)");
                if (s.starts_with("cb_bytes<")) vector_types_ = true;
                return s.empty() ? (c_mode_ ? b.name : "::" + b.name) : s;
            } else if constexpr (std::is_same_v<B, ir::RecordType>) {
                return b.name ? *b.name : "std::uint8_t";
            } else if constexpr (std::is_same_v<B, ir::NullType>) return c_mode_ ? "void *" : "std::nullptr_t";
            else return "std::uint64_t";
        },
        t->body));
}

// A processor register's bytes: an array of 16 or 32 unknown bytes (the engine's `xunknown1 [16]`). It is a value in C++ (copied, passed, returned), as the register is.
bool Writer::is_vector_array(const TypeP& t) const {
    if (options_.before_1998) return false;   // (no processor of the time had such a register: a buffer)
    const auto* a = t ? std::get_if<ir::ArrayType>(&t->body) : nullptr;
    if (a == nullptr || !a->count) return false;
    if (*a->count != 16 && *a->count != 32 && !(wide_arrays_ && *a->count >= 2 && *a->count <= 64)) return false;   // (a processor register's width: other sizes are buffers the program takes the address of, unless the function makes values of them)
    const auto* e = a->elem ? std::get_if<ir::ClassType>(&a->elem->body) : nullptr;
    return e != nullptr && e->name == "xunknown1";
}

std::string Writer::decl(const TypeP& t, const std::string& name) {
    if (!t) return strip_std("std::uint64_t ") + name;
    if (!c_mode_ && is_vector_array(t)) {
        vector_types_ = true;
        return "cb_bytes<" + std::to_string(*std::get_if<ir::ArrayType>(&t->body)->count) + "> " + name;
    }
    if (const auto* p = std::get_if<ir::PtrType>(&t->body)) {
        const TypeP& to = p->to;
        if (!c_mode_ && is_vector_array(to)) return decl(to, "*" + name);
        const bool paren = to && (std::holds_alternative<ir::ArrayType>(to->body) || std::holds_alternative<ir::FnType>(to->body));
        if (to && std::holds_alternative<ir::FnType>(to->body)) return decl(to, "(*" + name + ")");
        return decl(to, paren ? "(*" + name + ")" : "*" + name);
    }
    if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
        return decl(a->elem, name + "[" + (a->count ? std::to_string(*a->count) : std::string()) + "]");
    }
    if (const auto* f = std::get_if<ir::FnPtrType>(&t->body)) return decl(f->fn, "(*" + name + ")");
    if (const auto* f = std::get_if<ir::FnType>(&t->body)) {
        std::string ps;
        for (std::size_t i = 0; i < f->params.size(); ++i) ps += (i ? ", " : "") + type_text(f->params[i].type);
        if (f->variadic) ps += (ps.empty() ? "" : ", ") + std::string("...");
        return type_text(f->result.type ? f->result.type : ir::void_type()) + " " + name + "(" + ps + ")";
    }
    const std::string base = base_type(t);
    if (name.empty()) return base;
    return base + (name[0] == '*' || name[0] == '(' ? " " : " ") + name;
}

std::string Writer::type_text(const TypeP& t) {
    if (!t) return strip_std("std::uint64_t");
    if (is_ptr(t) || is_fnptr(t) || std::holds_alternative<ir::ArrayType>(t->body)) return decl(t, "");
    return base_type(t);
}

void Writer::collect_records(const TypeP& t) {
    if (!t) return;
    if (const auto* r = std::get_if<ir::RecordType>(&t->body)) {
        if (r->name && !records_.contains(*r->name)) {
            records_[*r->name] = r;
            for (const ir::RecordField& field : r->fields) collect_records(field.type);
        }
    } else if (const auto* pointer = std::get_if<ir::PtrType>(&t->body)) {
        collect_records(pointer->to);
    } else if (const auto* array = std::get_if<ir::ArrayType>(&t->body)) {
        collect_records(array->elem);
    } else if (const auto* fnptr = std::get_if<ir::FnPtrType>(&t->body)) {
        collect_records(fnptr->fn);
    } else if (const auto* fn = std::get_if<ir::FnType>(&t->body)) {
        collect_records(fn->result.type);
        for (const ir::FnParam& param : fn->params) collect_records(param.type);
    }
}

void Writer::walk_types(Node* root) {
    for (Node* n : ir::walk(root)) {
        collect_records(n->type);
        ir::visit(*n, [&](auto& k) {
            using K = std::decay_t<decltype(k)>;
            if constexpr (std::is_same_v<K, ir::Local> || std::is_same_v<K, ir::Param> || std::is_same_v<K, ir::FieldDecl>) collect_records(k.type);
            if constexpr (std::is_same_v<K, ir::MethodDecl>) collect_records(k.ret);
        });
    }
}

// ---------------------------------------------------------------------------------------------------------------- the program

std::string Writer::scope_of(const std::string& qname) {
    const std::size_t at = qname.rfind("::");
    return at == std::string::npos ? std::string() : qname.substr(0, at);
}
std::string Writer::leaf_of(const std::string& qname) {
    const std::size_t at = qname.rfind("::");
    return at == std::string::npos ? qname : qname.substr(at + 2);
}

void Writer::collect_units() {
    std::function<void(Node*)> take = [&](Node* n) {
        if (n == nullptr) return;
        if (auto* u = ir::get<ir::Unit>(n)) {
            for (Node* t : u->types) take(t);
        } else if (auto* m = ir::get<ir::Module>(n)) {
            for (Node* t : m->units) take(t);
        } else if (ir::is<ir::ClassDecl>(n)) {
            classes_.push_back(n);
        } else if (ir::is<ir::MethodDecl>(n)) {
            functions_.push_back(n);
        } else if (ir::is<ir::FieldDecl>(n)) {
            globals_.push_back(n);
        }
    };
    for (Node* u : units_) {
        take(u);
        if (const auto* unit = ir::get<ir::Unit>(u); unit != nullptr && unit->target && unit->target->pointer && *unit->target->pointer == 32) word_ = "std::uint32_t";
        if (const auto* unit = ir::get<ir::Unit>(u))
            for (const std::string& i : unit->imports)
                if (i.starts_with("clears:")) {   // (a function of the program that removes its own arguments)
                    clears_.insert(i.substr(7));
                } else if (i.starts_with("direct:")) {   // (called through its slot, not through a stub of the program's)
                    direct_.insert(i.substr(7));
                } else if (i.starts_with("stdcall:")) {   // ("stdcall:Name" or "stdcall:Name:bytes", the bytes of arguments its declaration gives)
                    const std::string rest = i.substr(8);
                    const std::size_t colon = rest.find(':');
                    const std::string name = rest.substr(0, colon);
                    stdcall_.insert(name);
                    if (colon != std::string::npos) declared_arity_[name] = static_cast<std::size_t>(std::stoul(rest.substr(colon + 1))) / 4;
                }
    }
    for (Node* c : classes_) {
        const auto* d = ir::get<ir::ClassDecl>(c);
        class_by_name_[d->qname.value_or(d->name.value_or(""))] = c;
        for (Node* member : d->members)
            if (const auto* m = ir::get<ir::MethodDecl>(member); m != nullptr && m->name) method_names_.insert(*m->name);
    }
    for (Node* f : functions_) function_by_name_[ir::get<ir::MethodDecl>(f)->name.value_or("")] = f;
    for (Node* g : globals_)
        if (const auto* f = ir::get<ir::FieldDecl>(g); f != nullptr && f->sym) global_types_[f->sym->name] = f->type;
    {   // (a function that assigns an array of unknown bytes, or makes one from a number: those arrays are values in it)
        const auto bytes_array = [](const TypeP& t) {
            const auto* a = t ? std::get_if<ir::ArrayType>(&t->body) : nullptr;
            const auto* e = a != nullptr && a->elem ? std::get_if<ir::ClassType>(&a->elem->body) : nullptr;
            return a != nullptr && a->count && *a->count >= 2 && *a->count <= 64 && e != nullptr && e->name == "xunknown1";
        };
        const auto named = [&](Node* x) { const auto* nm = ir::get<ir::Name>(x); return nm != nullptr && nm->sym ? nm->sym->type : TypeP(); };
        for (Node* f : functions_)
            for (Node* x : ir::walk(f)) {
                bool value = false;
                if (const auto* c = ir::get<ir::Cast>(x)) value = bytes_array(x->type) && !ir::is<ir::Name>(c->x);
                else if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && !a->op) value = bytes_array(named(a->target)) || bytes_array(a->target ? a->target->type : TypeP()) || bytes_array(named(a->value));
                if (value) {
                    wide_functions_.insert(ir::get<ir::MethodDecl>(f)->name.value_or(""));
                    break;
                }
            }
    }
    for (Node* n : classes_) walk_types(n);
    for (Node* n : functions_) walk_types(n);
    for (Node* n : globals_) walk_types(n);
    collect_externals();
}

// What the program's code calls or names that nothing in the program declares: the library's functions and the registers the engine named (an import, `MXCSR`,
// `register0x00000010`). They are declared in a namespace of their own (extern "C": the import's name, whatever header the program's includes bring).
void Writer::collect_externals() {
    static const std::set<std::string> builtin = {
        "printf", "fprintf", "sprintf", "snprintf", "vprintf", "vfprintf", "vsprintf", "puts", "putchar", "fputs", "fputc", "fopen", "fclose", "fread", "fwrite", "fflush", "getchar", "scanf", "sscanf",
        "memcpy", "memmove", "memset", "memcmp", "memchr", "strlen", "strcpy", "strncpy", "strcmp", "strncmp", "strcat", "strncat", "strchr", "strrchr", "strstr", "malloc", "calloc", "realloc", "free",
        "abort", "exit", "atexit", "abs", "labs", "atoi", "atol", "strtol", "strtoul", "qsort", "bsearch", "rand", "srand", "getenv", "system", "toupper", "tolower", "isalpha", "isdigit", "isspace", "isalnum",
        "sqrt", "pow", "floor", "ceil", "fabs", "sin", "cos", "tan", "atan", "atan2", "log", "log10", "exp", "fmod", "round", "operator", "new", "delete", "sizeof", "true", "false", "nullptr", "this",
        "LOCK", "UNLOCK", "NAN", "ROUND", "POPCOUNT", "ABS", "main"};
    const auto intrinsic = [](const std::string& n) {
        for (const char* stem : {"SUB", "ZEXT", "SEXT", "CARRY", "SCARRY", "SBORROW", "CONCAT", "cb_", "std::"}) {
            const std::string_view v(stem);
            if (n.size() > v.size() && n.starts_with(v) && (v == "cb_" || v == "std::" || (n[v.size()] >= '0' && n[v.size()] <= '9'))) return true;
        }
        return false;
    };
    std::set<std::string> called, used, declared;
    for (const auto& [name, node] : function_by_name_) declared.insert(name);
    for (const auto& [name, node] : class_by_name_) {
        declared.insert(name);
        declared.insert(leaf_of(name));
    }
    for (Node* g : globals_)
        if (const auto* f = ir::get<ir::FieldDecl>(g); f != nullptr && f->sym) declared.insert(f->sym->name);
    const auto scan = [&](Node* root) {
        for (Node* x : ir::walk(root)) {
            if (const auto* l = ir::get<ir::Local>(x); l != nullptr && l->sym) declared.insert(l->sym->name);
            else if (const auto* p = ir::get<ir::Param>(x); p != nullptr && p->sym) declared.insert(p->sym->name);
            else if (const auto* c = ir::get<ir::Catch>(x); c != nullptr && c->sym) declared.insert(c->sym->name);
            else if (const auto* call = ir::get<ir::Call>(x)) {
                if (const auto* t = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr; t != nullptr && t->sym && !call->sym) called.insert(t->sym->name);
            } else if (const auto* n = ir::get<ir::Name>(x); n != nullptr && n->sym) used.insert(n->sym->name);
        }
    };
    for (Node* n : functions_) scan(n);
    for (Node* n : classes_) scan(n);
    for (Node* g : globals_)   // (what an object outside the functions is made from)
        if (const auto* f = ir::get<ir::FieldDecl>(g); f != nullptr && f->init != nullptr && f->mods.size() == 2) {
            scan(f->init);
            for (Node* x : ir::walk(f->init))
                if (const auto* call = ir::get<ir::Call>(x); call != nullptr && call->target != nullptr && !call->sym)
                    if (const auto* t = ir::get<ir::Name>(call->target); t != nullptr && t->sym) extern_arity_[t->sym->name] = std::max(extern_arity_[t->sym->name], call->args.size());
        }
    for (Node* root : functions_)
        for (Node* x : ir::walk(root))
            if (const auto* call = ir::get<ir::Call>(x); call != nullptr && call->target != nullptr && !call->sym)
                if (const auto* t = ir::get<ir::Name>(call->target); t != nullptr && t->sym) {
                    std::size_t& most = extern_arity_[t->sym->name];
                    most = std::max(most, call->args.size() + static_cast<std::size_t>(std::ranges::count_if(call->args, [](const Node* a) { return is_pair(a); })));   // (a structure of two words is two)
                }
    for (const auto& [name, n] : declared_arity_) extern_arity_[name] = n;   // (an import's declaration says how many it takes: what the calls show is only a guess)
    for (const std::string& n : called)
        if (!declared.contains(n) && !builtin.contains(n) && !intrinsic(n)) {
            if (!n.starts_with("sub_") && !n.starts_with("func_0x") && vec::find(n) != nullptr) {   // (a processor instruction: written as the intrinsic it is)
                vector_used_.insert(n);
                continue;
            }
            extern_functions_.insert(n);
            // (a name of lower case letters that is not the library's, nor an import's: the engine's word for a processor instruction)
            // (a processor instruction the engine writes as a function: a vector or x87 operation, cpuid; no library has a function of that name)
            static const std::regex instruction(R"(^(v(p[a-z0-9_]+|mov[a-z0-9_]*|cvt[a-z0-9_]*|zeroupper|zeroall|perm[a-z0-9_]*|blend[a-z0-9_]*|broadcast[a-z0-9_]*|fmadd[a-z0-9_]*|insert[a-z0-9_]*|extract[a-z0-9_]*|gather[a-z0-9_]*)|p(add|sub|mul|and|or|xor|cmp|min|max|abs|avg|sad|shuf|sll|srl|sra|ack|unpck|mov|ext|ins|test|align|hadd|sign|blend)[a-z0-9]*|(add|sub|mul|div|max|min|sqrt|rcp|rsqrt|and|andn|or|xor|cmp|round|cvt[a-z0-9]*|cvtt[a-z0-9]*|comi|ucomi|shuf|unpck[hl]|movm|movh|movl|blend|dp|hadd|hsub|pack[a-z]*|aes[a-z]*|sha[a-z0-9]*|pclmul[a-z]*|crc32)(ps|pd|ss|sd|dq|qdq)?|f2xm1|fscale|fyl2x|fyl2xp1|fptan|fpatan|fsin|fcos|fsincos|fprem1?|frndint|fxam|fchs|fabs|cpuid[a-z0-9_]*|xgetbv|rdtscp?|rdrand|rdseed|lzcnt|tzcnt|popcnt|bswap|[a-z]*_avx2?|[a-z]*_sse[0-9]*|[a-z]*_avx512[a-z]*)$)");
            if (!n.starts_with("sub_") && !n.starts_with("func_0x") && !builtin.contains(n) && !stdcall_.contains(n) && std::regex_match(n, instruction)) pseudo_.insert(n);
        }
    for (const std::string& n : used)
        if (!declared.contains(n) && !called.contains(n) && !builtin.contains(n) && !intrinsic(n) && n != "_" && n.find("::") == std::string::npos) {
            if (n.starts_with("sub_") || n.starts_with("func_0x")) extern_functions_.insert(n);   // (a function the program holds no body of, named by its address)
            else extern_variables_.insert(n);
        }
}

std::vector<Node*> Writer::classes_in_order() const {
    std::vector<Node*> out;
    std::set<std::string> placed;
    std::function<void(Node*)> place = [&](Node* n) {
        const auto* d = ir::get<ir::ClassDecl>(n);
        const std::string name = d->qname.value_or(d->name.value_or(""));
        if (!placed.insert(name).second) return;
        auto base = [&](const TypeP& t) {
            if (const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr)
                if (const auto it = class_by_name_.find(c->name); it != class_by_name_.end()) place(it->second);
        };
        base(d->extends);
        for (const TypeP& b : d->implements) base(b);
        out.push_back(n);
    };
    for (Node* n : classes_) place(n);
    return out;
}

void Writer::write_records() {
    if (records_.empty()) return;
    line("#pragma pack(push, 1)");
    for (const auto& [name, r] : records_) {
        line(std::format("struct {};", name));
    }
    for (const auto& [name, r] : records_) {
        if (!records_written_.insert(name).second) continue;
        line(std::format("struct {} {{", name));
        ++depth_;
        std::uint64_t at = 0;
        for (const ir::RecordField& f : r->fields) {
            if (f.offset > at) line(std::format("std::uint8_t _pad_{:x}[{}];", at, f.offset - at));
            line(decl(f.type, f.name) + ";");
            std::uint64_t size = 8;
            if (const auto* c = f.type ? std::get_if<ir::ClassType>(&f.type->body) : nullptr) {
                const std::string s = scalar_name(c->name);
                size = s.find("8") != std::string::npos && s.find("int8_t") != std::string::npos && c->name.back() == '1' ? 1 : 8;
                if (!c->name.empty() && c->name.back() >= '1' && c->name.back() <= '8') size = static_cast<std::uint64_t>(c->name.back() - '0');
                if (c->name == "float10") size = 10;
            } else if (const auto* p = f.type ? std::get_if<ir::PrimType>(&f.type->body) : nullptr) {
                switch (p->prim) {
                    case ir::Prim::Bool: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: size = 1; break;
                    case ir::Prim::I16: case ir::Prim::U16: size = 2; break;
                    case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: size = 4; break;
                    default: size = 8;
                }
            } else if (const auto* a = f.type ? std::get_if<ir::ArrayType>(&f.type->body) : nullptr) {
                size = 0;
                (void)a;
            }
            at = f.offset + size;
        }
        if (r->size > at) line(std::format("std::uint8_t _pad_{:x}[{}];", at, r->size - at));
        --depth_;
        line("};");
    }
    line("#pragma pack(pop)");
    blank();
}

// ---------------------------------------------------------------------------------------------------------------- classes

// Whether this is the last parameter with a name of a function with a variable number of arguments.
bool open_list(const ir::Param& last) { return std::find(last.mods.begin(), last.mods.end(), "open") != last.mods.end(); }

std::string Writer::params_text(const std::vector<Node*>& params, bool names) {
    std::string out;
    for (std::size_t i = 0; i < params.size(); ++i) {
        const auto* p = ir::get<ir::Param>(params[i]);
        if (i) out += ", ";
        out += names && p->sym ? decl(p->type, p->sym->name) : type_text(p->type);
        if (open_list(*p)) out += ", ...";
    }
    return out;
}

std::string Writer::method_head(const ir::ClassDecl& c, const ir::MethodDecl& m, bool in_class) {
    const std::string leaf = leaf_of(c.qname.value_or(c.name.value_or("")));
    const std::string kind = m.kind.value_or("method");
    const auto has = [&](const char* mod) { return std::find(m.mods.begin(), m.mods.end(), mod) != m.mods.end(); };
    const std::string qual = in_class ? "" : c.qname.value_or(leaf) + "::";   // (out of line: the class by its whole name, its namespaces with it)
    if (kind == "ctor") return qual + leaf + "(" + params_text(m.params, true) + ")";
    if (kind == "dtor") return std::string(in_class && has("virtual") ? "virtual " : "") + qual + "~" + leaf + "()" + (in_class && has("override") ? " override" : "");
    std::string head = in_class && has("virtual") ? "virtual " : "";
    const TypeP& ret = m.ret;
    head += decl(ret ? ret : ir::void_type(), qual + m.name.value_or("method") + "(" + params_text(m.params, true) + ")");
    if (in_class && has("override")) head += " override";
    if (in_class && has("pure")) head += " = 0";
    return head;
}

void Writer::write_class(Node* node) {
    const auto& c = *ir::get<ir::ClassDecl>(node);
    const std::string qname = c.qname.value_or(c.name.value_or(""));
    const std::string scope = scope_of(qname);
    std::vector<std::string> spaces;
    for (std::size_t from = 0; !scope.empty() && from <= scope.size();) {
        const std::size_t at = scope.find("::", from);
        spaces.push_back(scope.substr(from, at == std::string::npos ? std::string::npos : at - from));
        if (at == std::string::npos) break;
        from = at + 2;
    }
    for (const std::string& s : spaces) line("namespace " + s + " {");
    std::string head = (c.kind.value_or("class") == "struct" ? "struct " : "class ") + leaf_of(qname);
    std::string bases;
    const auto add_base = [&](const TypeP& t) {
        if (const auto* ct = t ? std::get_if<ir::ClassType>(&t->body) : nullptr) bases += (bases.empty() ? " : public ::" : ", public ::") + ct->name;
    };
    add_base(c.extends);
    for (const TypeP& b : c.implements) add_base(b);
    line(head + bases + " {");
    line("public:");
    ++depth_;
    for (Node* m : c.members) {
        if (const auto* f = ir::get<ir::FieldDecl>(m)) {
            line(decl(f->type, f->sym ? f->sym->name : "field") + ";");
        } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
            line(method_head(c, *md, true) + ";");
        }
    }
    if (std::find(c.mods.begin(), c.mods.end(), "default_ctor") != c.mods.end()) line(leaf_of(qname) + (old() ? "() {}" : "() = default;"));
    if (std::find(c.mods.begin(), c.mods.end(), "first_word") != c.mods.end()) line("int first_word() const { return *(int *)this; }");   // (an inline function of the source: what it gives goes through the register a call's value is in)
    --depth_;
    line("};");
    for (std::size_t i = 0; i < spaces.size(); ++i) line("}");
}

void Writer::write_method_body(const ir::ClassDecl& c, Node* node) {
    const auto& m = *ir::get<ir::MethodDecl>(node);
    where_ = c.qname.value_or("") + "::" + m.name.value_or("");
    const std::string kind = m.kind.value_or("method");
    if (std::find(m.mods.begin(), m.mods.end(), "pure") != m.mods.end()) return;
    std::vector<Node*> stmts = ir::statements(m.body);
    std::string init;
    if (kind == "ctor") {
        // the leading CtorCall statements are the initialiser list
        std::size_t used = 0;
        for (Node* s : stmts) {
            const auto* cc = ir::get<ir::CtorCall>(s);
            if (cc == nullptr) break;
            ++used;
            // (a base is named as the class's base list names it: its whole name, the namespace with it)
            std::string base = cc->sym ? cc->sym->name : std::string("Base");
            std::vector<TypeP> bases = c.implements;
            bases.insert(bases.begin(), c.extends);
            for (const TypeP& b : bases)
                if (const auto* ct = b ? std::get_if<ir::ClassType>(&b->body) : nullptr; ct != nullptr && ct->name != base && leaf_of(ct->name) == base) base = ct->name;
            current_class_ = &c;
            init += (init.empty() ? " : ::" : ", ::") + base + "(" + ctor_args(base, cc->args) + ")";
        }
        stmts.erase(stmts.begin(), stmts.begin() + static_cast<std::ptrdiff_t>(used));
    }
    current_class_ = &c;
    local_types_.clear();
    ret_type_ = m.ret;
    for (Node* n : ir::walk(node))
        if (const auto* l = ir::get<ir::Local>(n)) local_types_[l->sym->name] = l->type;
    for (Node* pn : m.params)   // (a parameter is what it is declared, as a local is)
        if (const auto* pp = ir::get<ir::Param>(pn); pp != nullptr && pp->sym && pp->type) local_types_[pp->sym->name] = pp->type;
    named_.clear();
    for (const Node* n : ir::walk(node))
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) named_.insert(nm->sym->name);
    const std::size_t first = line_now();
    line(method_head(c, m, false) + init + " {");
    ++depth_;
    const std::size_t mark = out_.size();   // (what a body that cannot be written leaves is taken back)
    const int mark_depth = depth_;
    bool declined = false;
    (void)declined;
    try {
        if (std::find(m.mods.begin(), m.mods.end(), "stub") != m.mods.end()) line("std::abort();" + (old() ? unset_result() : std::string()) + "   // no source was recovered for this virtual function");
        used_end_label_ = false;
        block_body(stmts);
        if (used_end_label_) line("result_as_it_is_:" + unset_result());
        else if (never_ends(node, stmts)) line(unset_result());
    } catch (const Declined& d) {
        out_.resize(mark);
        counted_to_ = counted_lines_ = 0;   // (the lines are counted again)
        depth_ = mark_depth;
        declined_.push_back(where_ + ": " + d.what);
        line("/* not recovered: " + d.what + " */");
        if (old() && unset_result() != ";") line(unset_result());
        declined = true;
    }
    --depth_;
    line("}");
    spans_.push_back({c.qname.value_or("") + "::" + m.name.value_or(""), first, line_now() - 1});
    current_class_ = nullptr;
}

void Writer::write_prototype(Node* node) {
    const auto& m = *ir::get<ir::MethodDecl>(node);
    line(std::string(c_unit_ && !c_mode_ ? "extern " + std::string(1, '"') + "C" + std::string(1, '"') + " " : "") + decl(m.ret ? m.ret : ir::void_type(), own_name(m) + "(" + params_text(m.params, false) + ")") + ";");
}

// A free function's definition. false: the writer cannot write its body (what was begun is taken back: nothing of it is left).
bool Writer::write_function_body(Node* node, bool want_head) {
    const auto& m = *ir::get<ir::MethodDecl>(node);
    where_ = m.name.value_or("");
    wide_arrays_ = wide_functions_.contains(where_) && !c_mode_;
    struct EndWide {
        bool& flag;
        ~EndWide() { flag = false; }
    } end_wide{wide_arrays_};
    local_types_.clear();
    ret_type_ = m.ret;
    for (Node* n : ir::walk(node))
        if (const auto* l = ir::get<ir::Local>(n)) local_types_[l->sym->name] = l->type;
    for (Node* pn : m.params)   // (a parameter is what it is declared, as a local is)
        if (const auto* pp = ir::get<ir::Param>(pn); pp != nullptr && pp->sym && pp->type) local_types_[pp->sym->name] = pp->type;
    named_.clear();
    for (const Node* n : ir::walk(node))
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) named_.insert(nm->sym->name);
    redirected_gotos_.clear();
    try_entries_.clear();
    label_try_.clear();
    try_entry_id_.clear();
    if (!c_mode_) {   // (a goto from outside a try block to a label inside it)
        const std::vector<Node*> everything = ir::walk(node);
        std::vector<const Node*> gotos;
        for (Node* n : everything)
            if (ir::is<ir::Goto>(n)) gotos.push_back(n);
        if (!gotos.empty()) {
            for (Node* n : everything) {
                const auto* tr = ir::get<ir::Try>(n);
                if (tr == nullptr || tr->body == nullptr) continue;
                std::set<std::string> labels;
                std::set<const Node*> inside;
                for (Node* x : ir::walk(tr->body)) {
                    inside.insert(x);
                    if (const auto* lb = ir::get<ir::Labeled>(x); lb != nullptr && lb->label) labels.insert(*lb->label);
                }
                for (const Node* g : gotos) {
                    const auto* gt = ir::get<ir::Goto>(g);
                    if (inside.contains(g) || !gt->label || !labels.contains(*gt->label) || label_try_.contains(*gt->label)) continue;
                    redirected_gotos_[g] = *gt->label;
                    label_try_[*gt->label] = n;
                    auto& list = try_entries_[n];
                    if (std::find(list.begin(), list.end(), *gt->label) == list.end()) list.push_back(*gt->label);
                    try_entry_id_.emplace(n, static_cast<int>(try_entry_id_.size()));
                }
            }
            // (the other gotos to a label already taken by a try)
            for (const Node* g : gotos) {
                const auto* gt = ir::get<ir::Goto>(g);
                if (gt->label && label_try_.contains(*gt->label) && !redirected_gotos_.contains(g)) {
                    const Node* tr = label_try_[*gt->label];
                    bool within = false;
                    for (Node* x : ir::walk(ir::get<ir::Try>(tr)->body))
                        if (x == g) within = true;
                    if (!within) redirected_gotos_[g] = *gt->label;
                }
            }
        }
    }
    const std::size_t mark = out_.size();
    const int mark_depth = depth_;
    const auto take_back = [&] {
        out_.resize(mark);
        counted_to_ = counted_lines_ = 0;   // (the lines are counted again)
        depth_ = mark_depth;
    };
    try {
        // (before 1998: said by the prototype alone, or the templates the body is the first to use would be C's too)
        if (want_head) line(std::string(c_unit_ && !c_mode_ && !old() ? "extern " + std::string(1, '"') + "C" + std::string(1, '"') + " " : "") + decl(m.ret ? m.ret : ir::void_type(), own_name(m) + "(" + params_text(m.params, true) + ")") + " {");
        ++depth_;
        used_end_label_ = false;
        for (const auto& [label, tr] : label_try_) line("bool cb_go_" + label + " = false;");
        block_body(ir::statements(m.body));
        if (used_end_label_) line("result_as_it_is_:" + unset_result());
        else if (never_ends(node, ir::statements(m.body))) line(unset_result());
        --depth_;
        line("}");
        if (c_mode_) {   // (the allocator's names in C)
            std::string body_text = out_.substr(mark);
            for (const auto& [from, to] : {std::pair<std::string, std::string>{"operator new[]", "malloc"}, {"operator new", "malloc"}, {"operator delete[]", "free"}, {"operator delete", "free"}})
                for (std::size_t at = body_text.find(from); at != std::string::npos; at = body_text.find(from, at + to.size())) body_text.replace(at, from.size(), to);
            out_.resize(mark);
            out_ += body_text;
        }
        if (c_mode_) {   // (what C does not have words for: left to the engine's own text)
            static const char* const kNotC[] = {"cb_", "static_cast<", "reinterpret_cast<", "dynamic_cast<", "nullptr", "std::", "decltype", "template", "::", "new "};
            std::string code(std::string_view(out_).substr(mark));   // (what is written, not the text the program holds: the contents of string literals are blanked)
            for (std::size_t k = 0; k < code.size(); ++k) {
                if (code[k] != '"') continue;
                std::size_t e = k + 1;
                while (e < code.size() && code[e] != '"') e += code[e] == '\\' ? 2 : 1;
                for (std::size_t q = k + 1; q < e && q < code.size(); ++q) code[q] = ' ';
                k = e;
            }
            const std::string_view body = code;
            for (const char* w : kNotC)
                if (const auto at = body.find(w); at != std::string_view::npos) decline(std::string("C++ in the body: ") + w + " in `" + std::string(body.substr(at > 40 ? at - 40 : 0, 90)) + "`");
        }
        return true;
    } catch (const Declined& d) {
        declined_.push_back(where_ + ": " + d.what + (c_mode_ ? " (in C)" : ""));
        take_back();
        return false;
    }
}

void Writer::write_function(Node* node) {
    const auto& m = *ir::get<ir::MethodDecl>(node);
    where_ = m.name.value_or("");
    if (moved_.contains(where_) || raw_.contains(where_)) return;   // (the companion's)
    std::string comment;
    for (const std::string& c : m.comments) comment += "// " + c + "\n";
    if (!comment.empty()) out_ += comment;
    const std::size_t first = line_now();
    if (!write_function_body(node, true)) {   // (not reached once the probe has found what the writer cannot write)
        line("/* not recovered: see the declined list */");
        return;
    }
    spans_.push_back({where_, first, line_now() - 1});
}

// The objects outside the functions and the variables that start with what a call gives, in the order they are made ("starts:42999a": by the function there).
void Writer::write_objects() {
    std::map<std::uint64_t, const ir::FieldDecl*> made;
    constexpr std::string_view kStarts = "starts:";
    for (Node* g : globals_)
        if (const auto* f = ir::get<ir::FieldDecl>(g); f != nullptr && f->init != nullptr && f->sym)
            for (const std::string& m : f->mods)
                if (m.starts_with(kStarts)) made.emplace(std::stoull(m.substr(kStarts.size()), nullptr, 16), f);
    for (const auto& [at, f] : made) {
        where_ = f->sym->name;
        const std::size_t first = line_now();
        line(std::format("// made before main, at {:#x}", at));
        const std::string text = decl(f->type, f->sym->name);
        if (const auto* object = ir::get<ir::New>(f->init)) {
            const std::string given = object->sym && object->sym->owner ? ctor_args(*object->sym->owner, object->args) : args_text(object->args);
            line(text + (given.empty() ? "" : "(" + given + ")") + ";");
        } else {
            line(text + " = " + coerced(f->init, f->type, kAssign + 1) + ";");
        }
        spans_.push_back({"object " + f->sym->name, first, line_now() - 1});
    }
}

void Writer::write_global(Node* node) {
    const auto& f = *ir::get<ir::FieldDecl>(node);
    for (const std::string& m : f.mods) {
        if (!m.starts_with("at:") || !f.sym) continue;
        // ("at:BLOCK:OFFSET": a global that is a place in the program's data block -- its name stands for the object there)
        const std::size_t colon = m.find(':', 3);
        const std::string block = m.substr(3, colon - 3), offset = m.substr(colon + 1);
        if (c_mode_ && std::holds_alternative<ir::ClassType>(f.type->body) && ir::is<ir::New>(f.init)) line("#define " + f.sym->name + " (*((unsigned char *)" + block + " + 0x" + offset + "))");   // (an object: C knows its place alone)
        else if (std::holds_alternative<ir::ArrayType>(f.type->body)) line("#define " + f.sym->name + " ((unsigned char *)" + block + " + 0x" + offset + ")");   // (an address in it, of what is not known)
        else line("#define " + f.sym->name + " (*(" + type_text(f.type) + " *)((unsigned char *)" + block + " + 0x" + offset + "))");
        return;
    }
    if (const auto* words = ir::get<ir::NewArray>(f.init); words != nullptr && !c_mode_ && std::ranges::any_of(f.mods, [](const std::string& m) { return m.starts_with("block:"); })) {
        // (the program's data block: the words the image starts it with, on one line; the rest zero)
        std::string list;
        list.reserve(words->init.size() * 11);
        for (Node* w : words->init) {
            const auto* l = ir::get<ir::Lit>(w);
            const std::uint64_t v = l == nullptr ? 0 : std::holds_alternative<std::int64_t>(l->value) ? static_cast<std::uint64_t>(std::get<std::int64_t>(l->value)) : std::get<std::uint64_t>(l->value);
            list += (list.empty() ? "" : ",") + std::format("{:#x}", v);
        }
        line(std::string(c_unit_ ? "extern " + std::string(1, '"') + "C" + std::string(1, '"') + " " : "") + decl(f.type, f.sym->name) + " = {" + list + "};");
        return;
    }
    std::string text = std::string(c_unit_ && !c_mode_ ? "extern " + std::string(1, '"') + "C" + std::string(1, '"') + " " : (c_mode_ ? "extern " : "static ")) + decl(f.type, f.sym ? f.sym->name : "g");
    if (f.init != nullptr && !c_mode_) {
        if (const auto* words = ir::get<ir::NewArray>(f.init); words != nullptr && is_vector_array(f.type)) {   // (a vector register's constant: its bytes as 8-byte words, the first the lowest)
            std::string list;
            for (Node* w : words->init) list += (list.empty() ? "" : ", ") + expr(w, kAssign + 1);
            vector_types_ = true;
            text += " = cb_bytes_of<" + std::to_string(*std::get_if<ir::ArrayType>(&f.type->body)->count) + ">(" + list + ")";
        } else {
            text += " = " + expr(f.init, kAssign + 1);
        }
    }
    line(text + ";");
}

// ---------------------------------------------------------------------------------------------------------------- statements

void Writer::block_body(const std::vector<Node*>& stmts) {
    for (Node* s : stmts) stmt(s);
}

void Writer::body(const ir::Suite& suite) {
    ++depth_;
    block_body(ir::statements(suite));
    --depth_;
}

void Writer::stmt(Node* s) {
    if (s == nullptr) return;
    stmt_kind_ = std::string(ir::kind_name(*s));
    if (const auto* b = ir::get<ir::Block>(s)) {
        line("{");
        ++depth_;
        block_body(b->stmts);
        --depth_;
        line("}");
    } else if (const auto* l = ir::get<ir::Local>(s)) {
        local_types_[l->sym->name] = l->type;
        if (no_variable(*l)) return;
        std::string text = decl(l->type, l->sym->name);
        if (const auto* made = ir::get<ir::New>(l->init); made != nullptr && std::ranges::find(l->mods, "object") != l->mods.end()) {   // (an object of its class, not a pointer to one)
            const std::string given = made->sym && made->sym->owner ? ctor_args(*made->sym->owner, made->args) : args_text(made->args);
            line(text + (given.empty() ? "" : "(" + given + ")") + ";");
            return;
        }
        if (l->init != nullptr) text += " = " + coerced(l->init, l->type, kAssign + 1);
        line(text + ";");
    } else if (const auto* e = ir::get<ir::ExprStmt>(s)) {
        if (!ir::is<ir::Empty>(e->expr)) {
            statement_call_ = e->expr;
            line(expr(e->expr) + ";");
            statement_call_ = nullptr;
        }
    } else if (const auto* i = ir::get<ir::If>(s)) {
        line("if (" + expr(i->cond) + ") {");
        body(i->then);
        std::vector<Node*> other = ir::statements(i->orelse);
        while (other.size() == 1 && ir::is<ir::If>(other[0])) {   // else if
            const auto* n = ir::get<ir::If>(other[0]);
            line("} else if (" + expr(n->cond) + ") {");
            body(n->then);
            other = ir::statements(n->orelse);
        }
        if (!other.empty()) {
            line("} else {");
            ++depth_;
            block_body(other);
            --depth_;
        }
        line("}");
    } else if (const auto* w = ir::get<ir::While>(s)) {
        line("while (" + expr(w->cond) + ") {");
        body(w->body);
        line("}");
    } else if (const auto* d = ir::get<ir::DoWhile>(s)) {
        line("do {");
        body(d->body);
        line("} while (" + expr(d->cond) + ");");
    } else if (const auto* f = ir::get<ir::For>(s)) {
        std::string init, upd;
        const auto nothing = [](Node* n) {   // (an empty part of a for is nothing, bare or as an empty statement)
            if (const auto* es = ir::get<ir::ExprStmt>(n)) n = es->expr;
            return n == nullptr || ir::is<ir::Empty>(n);
        };
        for (Node* n : f->init)
            if (!nothing(n)) init += (init.empty() ? "" : ", ") + expr(n);
        for (Node* n : f->update)
            if (!nothing(n)) upd += (upd.empty() ? "" : ", ") + expr(n);
        line("for (" + init + "; " + (f->cond ? expr(f->cond) : std::string()) + "; " + upd + ") {");
        body(f->body);
        line("}");
    } else if (const auto* sw = ir::get<ir::Switch>(s)) {
        const TypeP st = type_of(sw->expr);   // (a pointer switched on: the number it is)
        line("switch (" + (st && is_ptr(st) ? (c_mode_ ? "(uintptr_t)(" + expr(sw->expr) + ")" : number_of(sw->expr)) : expr(sw->expr)) + ") {");
        for (Node* c : sw->cases) {
            const auto* cs = ir::get<ir::Case>(c);
            if (cs == nullptr) decline("a switch member that is not a case");
            for (Node* label : cs->labels) line("case " + expr(label) + ":");
            for (const auto& [lo, hi] : cs->ranges) {
                if (c_mode_) decline("a case range in C");
                line(std::format("case {} ... {}:", lo, hi));
            }
            if (cs->is_default) line("default:");
            ++depth_;
            line("{");
            ++depth_;
            block_body(cs->body);
            --depth_;
            line("}");
            --depth_;
        }
        line("}");
    } else if (const auto* r = ir::get<ir::Return>(s)) {
        if (r->expr == nullptr && ret_type_ && !std::holds_alternative<ir::VoidType>(ret_type_->body)) {   // (a bare return of a function that gives a value: the result register as it is -- the function runs off its end there)
            used_end_label_ = true;
            line("goto result_as_it_is_;");
        } else {
            line(r->expr != nullptr ? "return " + coerced(r->expr, ret_type_, 0) + ";" : std::string("return;"));
        }
    } else if (ir::is<ir::Break>(s)) {
        line("break;");
    } else if (ir::is<ir::Continue>(s)) {
        line("continue;");
    } else if (const auto* g = ir::get<ir::Goto>(s)) {
        if (redirected_gotos_.contains(s)) {
            line("cb_go_" + g->label.value_or("L") + " = true;");
            line("goto cb_try_" + std::to_string(try_entry_id_.at(label_try_.at(g->label.value_or("L")))) + ";");
        } else {
            line("goto " + g->label.value_or("L") + ";");
        }
    } else if (const auto* l2 = ir::get<ir::Labeled>(s)) {
        line(l2->label.value_or("L") + ":;");
        block_body(ir::statements(l2->body));
    } else if (const auto* c = ir::get<ir::Comment>(s)) {
        line("// " + c->text.value_or(""));
    } else if (const auto* em = ir::get<ir::Empty>(s)) {
        if (em->note) line("// " + *em->note);
    } else if (const auto* tr = ir::get<ir::Try>(s)) {
        if (c_mode_) decline("try in C");
        const auto entry = try_entries_.find(s);
        if (entry != try_entries_.end()) line("cb_try_" + std::to_string(try_entry_id_.at(s)) + ":;");
        line("try {");
        ++depth_;
        if (entry != try_entries_.end())
            for (const std::string& label : entry->second) line("if (cb_go_" + label + ") { cb_go_" + label + " = false; goto " + label + "; }");
        if (const auto* tbody = ir::get<ir::Block>(tr->body)) block_body(tbody->stmts);
        --depth_;
        for (Node* cn : tr->catches) {
            const auto* handler = ir::get<ir::Catch>(cn);
            std::string head = "} catch (...) {";
            if (!handler->types.empty()) {
                const bool ref = handler->sym && std::find(handler->sym->flags.begin(), handler->sym->flags.end(), "ref") != handler->sym->flags.end();
                const std::string name = handler->sym ? handler->sym->name : std::string("exception");
                head = ref ? "} catch (" + type_text(handler->types[0]) + "& " + name + ") {" : "} catch (" + type_text(handler->types[0]) + " " + name + ") {";
            }
            line(head);
            ++depth_;
            if (const auto* cbody = ir::get<ir::Block>(handler->body)) block_body(cbody->stmts);
            --depth_;
        }
        line("}");
    } else if (const auto* t = ir::get<ir::Throw>(s)) {
        if (c_mode_) line(c_throw(t->expr) + ";");
        else line("throw " + (t->expr ? expr(t->expr) : std::string()) + ";");
    } else if (const auto* mf = ir::get<ir::MachineFragment>(s)) {
        line("/* machine code: " + mf->name.value_or("") + " */");
    } else {
        const auto* u = ir::get<ir::Unsupported>(s);
        decline(std::string("statement ") + std::string(ir::kind_name(*s)) + (u != nullptr ? " (" + u->kind.value_or("?") + ": " + u->raw.value_or("") + ")" : std::string()));
    }
}

// ---------------------------------------------------------------------------------------------------------------- expressions

bool Writer::is_zero_lit(Node* e) {
    const auto* l = ir::get<ir::Lit>(e);
    if (l == nullptr) return false;
    if (const auto* i = std::get_if<std::int64_t>(&l->value)) return *i == 0;
    if (const auto* u = std::get_if<std::uint64_t>(&l->value)) return *u == 0;
    return std::holds_alternative<std::monostate>(l->value);
}

std::string Writer::lit_text(Node* e) {
    const auto& l = *ir::get<ir::Lit>(e);
    if (const auto* s = std::get_if<std::string>(&l.value)) {
        if (*s == "INFINITY") return c_mode_ ? "(1e308 * 10.0)" : "std::numeric_limits<double>::infinity()";   // (the engine's name for the number, not a string)
        if (*s == "NAN" || *s == "-NAN" || *s == "-INFINITY") {   // (the engine's names for the numbers, not strings)
            const std::string nan = c_mode_ ? "(0.0 / 0.0)" : "std::numeric_limits<double>::quiet_NaN()";
            return *s == "NAN" ? nan : *s == "-NAN" ? "-" + nan : (c_mode_ ? "(-1e308 * 10.0)" : "-std::numeric_limits<double>::infinity()");
        }
        if (is_float_type(e->type) && !s->empty()) {   // (a floating literal the engine keeps as text: "0.0", "1e-9")
            const bool number = s->find_first_not_of("0123456789.+-eEfxXabcdefABCDEFpP") == std::string::npos && s->find_first_of("0123456789") != std::string::npos;
            if (number) return *s;
        }
        return string_literal(*s);
    }
    if (std::holds_alternative<std::monostate>(l.value)) return c_mode_ ? "0" : "nullptr";
    if (const auto* b = std::get_if<bool>(&l.value)) return *b ? "true" : "false";
    if (const auto* d = std::get_if<double>(&l.value)) {
        if (std::isnan(*d)) return "std::numeric_limits<double>::quiet_NaN()";
        if (std::isinf(*d)) return *d < 0 ? "-std::numeric_limits<double>::infinity()" : "std::numeric_limits<double>::infinity()";
        std::string t = std::format("{:.17g}", *d);
        if (t.find_first_of(".eEn") == std::string::npos) t += ".0";
        return t;
    }
    std::uint64_t v = 0;
    bool neg = false;
    if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
        neg = *i < 0;
        v = neg ? 0 - static_cast<std::uint64_t>(*i) : static_cast<std::uint64_t>(*i);
    } else {
        v = std::get<std::uint64_t>(l.value);
    }
    std::string text = l.text && !l.text->empty() && !neg ? *l.text : (neg ? "-" : "") + std::to_string(v);
    // (the engine's spelling may carry a suffix of its own, `0xffffffffffffffe0U`: the suffix is chosen here, by the value, once)
    while (!neg && text.size() > 2 && (text.back() == 'u' || text.back() == 'U' || text.back() == 'l' || text.back() == 'L')) text.pop_back();
    if (!neg && v > 0x7fffffffull) text += v > 0xffffffffull ? "ull" : "u";
    return text;
}

std::string Writer::args_text(const std::vector<Node*>& args) {
    std::string out;
    for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + expr(args[i], kAssign + 1);
    return out;
}

// A call through a pointer to a function that returns nothing, whose result the program uses (the engine saw a value in the result's register): the
// pointer is taken as a pointer to a function that returns a number, and the call is written so. Empty: not such a call.
std::string Writer::value_call(Node* e) {
    while (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
    const auto* call = ir::get<ir::Call>(e);
    if (call == nullptr || call->sym || call->target == nullptr) return {};
    Node* target = call->target;
    if (const auto* u = ir::get<ir::Unary>(target); u != nullptr && u->op == "*" && !u->postfix) target = u->x;
    TypeP held = type_of(target);
    if (!held) return {};
    if (const auto* fp = std::get_if<ir::FnPtrType>(&held->body)) held = fp->fn;
    else if (const auto* pt = std::get_if<ir::PtrType>(&held->body)) held = pt->to;
    const auto* fn = held ? std::get_if<ir::FnType>(&held->body) : nullptr;
    if (fn == nullptr || (fn->result.type && !std::holds_alternative<ir::VoidType>(fn->result.type->body))) return {};
    std::string ps;
    for (std::size_t i = 0; i < fn->params.size(); ++i) ps += (i ? ", " : "") + type_text(fn->params[i].type);
    for (std::size_t i = fn->params.size(); i < call->args.size(); ++i) ps += (i ? ", " : "") + argument_word();
    std::string given;   // (each argument as the kind of word the pointer's type says it is)
    for (std::size_t i = 0; i < call->args.size(); ++i) {
        const TypeP pt = i < fn->params.size() ? fn->params[i].type : TypeP();
        given += (i ? ", " : "") + mk_cast(pt ? type_text(pt) : argument_word(), expr(call->args[i], kAssign + 1));
    }
    return mk_cast(result_word() + " (*)(" + ps + ")", expr(target)) + "(" + given + ")";
}

// A sum or difference into a place that is a pointer: whatever the variable the engine added to was kept as, the sum is converted to the place's type.
// (Its own function: the expression writer's frame is deep in long expressions and does not take more locals.) Empty: not such an assignment.
std::string Writer::pointer_sum_assign(const ir::Assign& a, Node* place, Node* bare_value) {
    const auto* sum = ir::get<ir::Binary>(bare_value);
    const TypeP want = type_of(a.target);
    if (sum == nullptr || (sum->op != "+" && sum->op != "-") || !want || !is_ptr(want) || !ir::is<ir::Name>(sum->left) || !ir::is<ir::Lit>(sum->right)) return {};
    return expr(place, kUnary) + " = " + mk_cast(type_text(want), expr(bare_value, kAssign + 1));
}

std::string Writer::cast_text(Node* e) {
    const auto& c = *ir::get<ir::Cast>(e);
    const TypeP& to = e->type;
    {   // (a throw used as a value: C++ takes the throw where a value goes; C's is already the call then 0)
        Node* inner = c.x;
        while (const auto* p = ir::get<ir::Paren>(inner)) inner = p->x;
        if (ir::is<ir::ThrowExpr>(inner)) return c_mode_ ? mk_cast(type_text(to), expr(inner, kAssign)) : "(" + expr(inner, kAssign) + ", " + mk_cast(type_text(to), "0") + ")";
    }
    TypeP from = c.x ? c.x->type : TypeP();
    if (const auto* ix = ir::get<ir::Index>(c.x)) from = element_of(*ix);   // (an element: what the pointer or array holds)
    if (!from)
        if (const auto* nm = ir::get<ir::Name>(c.x)) {
            from = nm->sym ? nm->sym->type : TypeP();
            if (!from && nm->sym)
                if (const auto it = local_types_.find(nm->sym->name); it != local_types_.end()) from = it->second;
        }
    if (const TypeP better = type_of(c.x)) from = better;   // (what the operand is as written: a member is what its structure declares)
    if (c.implicit) {   // (an implicit conversion between a number and a pointer is the compiler's to make in the engine's C, not C++'s: written out)
        const TypeP have = type_of(c.x);
        const auto addressy = [](const TypeP& t) { return t && (is_ptr(t) || is_fnptr(t) || std::holds_alternative<ir::ArrayType>(t->body)); };
        if (to && (is_ptr(to) || is_fnptr(to)) && !(have && addressy(have)) && ir::is<ir::Lit>(c.x) && !is_zero_lit(c.x) && !std::holds_alternative<std::string>(ir::get<ir::Lit>(c.x)->value))
            return mk_cast(type_text(to), expr(c.x, kAssign + 1));   // (an address the program wrote as a number)
        if (!(to && have && addressy(to) != addressy(have) && (is_prim(have) || is_scalar_class(have) || is_prim(to) || is_scalar_class(to) || addressy(have)))) return expr(c.x, kUnary);
    }
    const std::string t = type_text(to);
    if (c.conv && *c.conv == ir::ConvKind::Bitcast && to) {   // (the same bytes as another type, a float's as a number or a number's as a float: not the value converted)
        if (!c_mode_) return (old() ? "cb_bits((" + t + " *)0, " : "cb_bits<" + t + ">(") + expr(c.x, kAssign + 1) + ")";
        if (from) return "(((union { " + type_text(from) + " from_; " + t + " to_; }){ " + expr(c.x, kAssign + 1) + " }).to_)";
    }
    if (const std::string vc = value_call(c.x); !vc.empty()) {
        return mk_cast(t, vc);
    }
    if (c.conv && *c.conv == ir::ConvKind::RefCast) return c_mode_ ? mk_cast(t, expr(c.x, kAssign + 1)) : "static_cast<" + t + ">(" + expr(c.x) + ")";
    if (c.conv && *c.conv == ir::ConvKind::TryCast) return "dynamic_cast<" + t + ">(" + expr(c.x) + ")";
    if (to && is_ptr(to) && is_zero_lit(c.x)) return c_mode_ ? "0" : "nullptr";
    if (to && (is_ptr(to) || is_fnptr(to)))   // (a floating zero kept in a pointer's place: the null pointer, which no compiler converts a double to)
        if (const auto* fl = ir::get<ir::Lit>(c.x)) {
            const auto* d = std::get_if<double>(&fl->value);
            const auto* st = std::get_if<std::string>(&fl->value);
            if ((d != nullptr && *d == 0.0) || (st != nullptr && is_float_type(c.x->type) && !st->empty() && std::strtod(st->c_str(), nullptr) == 0.0 && st->find_first_of("123456789") == std::string::npos))
                return c_mode_ ? "0" : "nullptr";
            if (d != nullptr || (st != nullptr && (is_float_type(c.x->type) || *st == "NAN" || *st == "-NAN" || *st == "INFINITY" || *st == "-INFINITY")))   // (any other floating number: its integer, as the word the program kept)
                return mk_cast(t, (c_mode_ ? "(uintptr_t)(" : "static_cast<std::uintptr_t>(") + expr(c.x) + ")");
        }
    const bool ptrish_to = to && (is_ptr(to) || is_fnptr(to));
    const bool ptrish_from = from && (is_ptr(from) || is_fnptr(from) || std::holds_alternative<ir::ArrayType>(from->body));
    if (ptrish_to || ptrish_from) {
        // a pointer from a number, a number from a pointer, one pointer from another
        if (ptrish_to && ptrish_from && to && from && is_ptr(to) && is_ptr(from)) {
            const auto* a = std::get_if<ir::PtrType>(&to->body);
            const auto* b = std::get_if<ir::PtrType>(&from->body);
            if (a->to && b->to && *a->to == *b->to) return expr(c.x, kUnary);
        }
        // (a number from what the node says is a pointer: the member the record declares may be the number already, which reinterpret_cast refuses)
        return mk_cast(t, expr(c.x, kAssign + 1));
    }
    if (!c_mode_ && to && t.starts_with("cb_bytes<")) return mk_cast(t, expr(c.x, kAssign + 1));
    if (to && (is_prim(to) || is_scalar_class(to)) && (!from || is_prim(from) || is_scalar_class(from))) return c_mode_ || !from ? mk_cast(t, expr(c.x, kAssign + 1)) : "static_cast<" + t + ">(" + expr(c.x) + ")";
    if (to && std::holds_alternative<ir::RecordType>(to->body) && !c_mode_) return mk_cast(t, expr(c.x, kAssign + 1));
    if (from && std::holds_alternative<ir::RecordType>(from->body) && !c_mode_) return mk_cast(t, expr(c.x, kAssign + 1));   // (a structure's bytes read as a number: VizRainbowGlyphs' two floats as a double)
    if (!c_mode_ && to && (is_vector_array(to) || t.starts_with("cb_bytes<"))) return mk_cast(t, expr(c.x, kAssign + 1));
    return c_mode_ ? mk_cast(t, expr(c.x, kAssign + 1)) : "(" + t + ")" + expr(c.x, kUnary);
}

Node* Writer::fold_piece(Node* object, long& extra) {
    while (true) {
        if (const auto* p = ir::get<ir::Paren>(object)) {
            object = p->x;
            continue;
        }
        const auto* b = ir::get<ir::Binary>(object);
        if (b == nullptr || b->op != "+") return object;
        const TypeP at = type_of(b->left);
        const auto* lit = ir::get<ir::Lit>(b->right);
        if (!at || !std::holds_alternative<ir::ArrayType>(at->body) || lit == nullptr) return object;
        if (const auto* i = std::get_if<std::int64_t>(&lit->value)) extra += static_cast<long>(*i);
        else if (const auto* u = std::get_if<std::uint64_t>(&lit->value)) extra += static_cast<long>(*u);
        else return object;
        object = b->left;
    }
}

TypeP Writer::element_of(const ir::Index& ix) {
    const auto* address = ir::get<ir::Unary>(ix.arr);
    TypeP at = ir::is<ir::Name>(ix.arr) || ir::is<ir::Index>(ix.arr) || ir::is<ir::Select>(ix.arr) || (address != nullptr && address->op == "&" && !address->postfix) ? type_of(ix.arr) : TypeP();   // (the address of a variable: a pointer to what the variable is declared)   // (a variable is indexed as what it is declared; an element as what it is)
    if (!at) at = ix.arr ? ix.arr->type : TypeP();
    if (!at) at = type_of(ix.arr);
    if (at) {
        if (const auto* p = std::get_if<ir::PtrType>(&at->body)) return p->to;
        if (const auto* a = std::get_if<ir::ArrayType>(&at->body)) return a->elem;
    }
    return ix.elem;
}

TypeP Writer::type_of(Node* n) {
    if (n == nullptr) return TypeP();
    if (ir::is<ir::This>(n) && current_class_ != nullptr && current_class_->qname)   // (the object: a pointer to the class whose member is being written)
        return ir::pointer_to(ir::class_type(*current_class_->qname));
    if (const auto* ix = ir::get<ir::Index>(n)) {   // (an Index's own type is the element's when what is indexed is a number; else what the pointer or array holds)
        const TypeP held = type_of(ix->arr);
        if (held && (is_prim(held) || is_scalar_class(held)) && !is_ptr(held) && n->type && !std::holds_alternative<ir::VoidType>(n->type->body)) return n->type;
        return element_of(*ix);
    }
    if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && !u->postfix) {   // (the address of a place is a pointer to what the place is)
        if (const TypeP of = type_of(u->x); of && !std::holds_alternative<ir::VoidType>(of->body) && !std::holds_alternative<ir::ArrayType>(of->body)) return ir::pointer_to(of);
    }
    if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "*" && !u->postfix) {   // (what a pointer holds is what it points to, whatever the engine says the read is)
        if (const TypeP of = type_of(u->x); of && is_ptr(of))
            if (const TypeP to = std::get<ir::PtrType>(of->body).to; to && !std::holds_alternative<ir::VoidType>(to->body)) return to;
    }
    if (const auto* sel = ir::get<ir::Select>(n); sel != nullptr && sel->sym && sel->obj != nullptr) {   // a member of a structure the program recovered: as the structure declares it
        Node* object = sel->obj;
        if (const auto* u = ir::get<ir::Unary>(object); u != nullptr && u->op == "*" && !u->postfix) object = u->x;
        TypeP of = type_of(object);
        if (of)
            if (const auto* p = std::get_if<ir::PtrType>(&of->body)) of = p->to;
        if (of)
            if (const auto* r = std::get_if<ir::RecordType>(&of->body)) {
                // (a structure of that name is written once, whichever function's version came first: the member is what that one declares)
                const ir::RecordType* written = r;
                if (r->name)
                    if (const auto it = records_.find(*r->name); it != records_.end()) written = it->second;
                for (const ir::RecordField& f : written->fields)
                    if (!f.pad && f.name == sel->sym->name && f.type) return f.type;
            }
    }
    if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && (b->op == "+" || b->op == "-")) {   // (a pointer moved by a number is the kind of pointer it was, whatever the engine says the sum is)
        const TypeP lt = type_of(b->left);
        if (lt && is_ptr(lt) && std::get<ir::PtrType>(lt->body).to && !std::holds_alternative<ir::VoidType>(std::get<ir::PtrType>(lt->body).to->body)) {
            const TypeP rt = type_of(b->right);
            Node* r = b->right;
            while (const auto* c = ir::get<ir::Cast>(r)) r = c->x;
            while (const auto* p = ir::get<ir::Paren>(r)) r = p->x;
            // (a sum the program keeps as a number of a pointer and a number that is no constant: the writer gives it as the number it is)
            if (b->op == "+" && !c_mode_ && n->type && is_prim(n->type) && !is_ptr(n->type) && !ir::is<ir::Lit>(r) && rt && is_prim(rt) && !is_ptr(rt)) return n->type;
            if (!(rt && is_ptr(rt))) return lt;
        }
        if (lt && is_prim(lt) && !is_ptr(lt) && !std::holds_alternative<ir::VoidType>(lt->body)) {   // (a number moved by a number is a number, whatever the engine says the sum is)
            const TypeP rt = type_of(b->right);
            if (b->right != nullptr && (ir::is<ir::Lit>(b->right) || (rt && is_prim(rt) && !is_ptr(rt)) || ir::is<ir::Binary>(b->right) || ir::is<ir::Cast>(b->right))) return lt;
        }
    }
    if (const auto* call = ir::get<ir::Call>(n); call != nullptr && returns_object(*call)) return ir::i32_type();   // (the place, as the number it is)
    if (const auto* call = ir::get<ir::Call>(n); call != nullptr && !call->sym && call->target != nullptr)   // (a call of a function the program has: what that function returns)
        if (const auto* tn = ir::get<ir::Name>(call->target); tn != nullptr && tn->sym)
            if (const auto fn = function_by_name_.find(tn->sym->name); fn != function_by_name_.end())
                if (const auto* decl = ir::get<ir::MethodDecl>(fn->second); decl != nullptr && decl->ret) return decl->ret;
    if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) {   // (a variable is what its declaration says, whatever the expression that names it was typed as)
        if (const auto it = local_types_.find(nm->sym->name); it != local_types_.end() && it->second) return it->second;
        if (const auto it = global_types_.find(nm->sym->name); it != global_types_.end() && it->second) return it->second;
        if (nm->sym->type) return nm->sym->type;
    }
    if (n->type) return n->type;
    return TypeP();
}

std::string Writer::coerced(Node* value, const TypeP& want, int min_prec) {
    const TypeP have = type_of(value);
    if (want && (is_ptr(want) || is_fnptr(want)) && ir::is<ir::Lit>(value) && !is_zero_lit(value) && !std::holds_alternative<std::string>(ir::get<ir::Lit>(value)->value) && !(have && (is_ptr(have) || is_fnptr(have)))) return mk_cast(type_text(want), expr(value, kAssign + 1));   // (a number kept in a pointer)
    if (const std::string vc = value_call(value); !vc.empty()) return want && (is_ptr(want) || is_fnptr(want)) ? mk_cast(type_text(want), vc) : vc;
    std::string text = expr(value, min_prec);
    if (want && is_fnptr(want)) {   // (a function by name where a pointer to another kind of function is kept)
        const auto* fnn = ir::get<ir::Name>(value);
        if (fnn != nullptr && fnn->sym && fnn->sym->kind == ir::SymKind::Function && !(have && is_fnptr(have) && *have == *want)) return mk_cast(type_text(want), text);
    }
    if (!have || !want) return text;
    const auto addressy = [](const TypeP& t) { return is_ptr(t) || is_fnptr(t) || std::holds_alternative<ir::ArrayType>(t->body); };
    const bool a = addressy(have), b = addressy(want);
    if (a && b && is_ptr(have) && is_ptr(want) && !(*have == *want) && !std::holds_alternative<ir::VoidType>(want->body)) return mk_cast(type_text(want), text);
    if (is_fnptr(have) && is_fnptr(want) && !(*have == *want)) return mk_cast(type_text(want), text);   // (a function of another kind of arguments, where the program keeps it)
    if (a == b || std::holds_alternative<ir::VoidType>(want->body)) return text;
    if (is_zero_lit(value)) return b ? (c_mode_ ? "0" : "nullptr") : text;
    return mk_cast(type_text(want), expr(value, kAssign + 1));
}

std::string Writer::expr(Node* e, int min_prec) {
    int prec = kPrimary;
    std::string text;
    if (const auto kept = argument_text_.find(e); kept != argument_text_.end() && kept->second) {
        std::tie(text, prec) = *kept->second;
    } else {
        text = expr_inner(e, prec);
        if (const auto open = argument_text_.find(e); open != argument_text_.end()) open->second.emplace(text, prec);   // (found again: writing it opened and closed others)
    }
    return prec < min_prec ? "(" + text + ")" : text;
}

std::string Writer::expr_inner(Node* e, int& prec) {
    if (e == nullptr) return "";
    prec = kPrimary;
    if (const auto* n = ir::get<ir::Name>(e)) {
        if (n->sym && !c_mode_ && extern_variables_.contains(n->sym->name)) return outside() + n->sym->name;
        if (n->sym && old() && is_float_type(e->type) && !local_types_.contains(n->sym->name))   // (a floating number the unit declares as its bytes, for another function reads those: read as what it is, not converted -- DCWbGraphicFreehand's 1.5)
            if (const auto it = global_types_.find(n->sym->name); it != global_types_.end() && it->second && (is_prim(it->second) || is_scalar_class(it->second)) && !is_ptr(it->second) && !is_float_type(it->second)) {
                prec = kUnary;
                return "*(" + type_text(e->type) + " *)&" + n->sym->name;
            }
        return n->sym ? n->sym->name : std::string("_");
    }
    if (ir::is<ir::Lit>(e)) {
        const std::string t = lit_text(e);
        if (!t.empty() && t[0] == '-') prec = kUnary;
        return t;
    }
    if (ir::is<ir::This>(e)) return "this";
    if (const auto* es = ir::get<ir::ExprStmt>(e)) return expr(es->expr);
    if (const auto* te = ir::get<ir::ThrowExpr>(e)) {
        if (c_mode_) {   // (C has no throw: the runtime's call, as a value of 0 where an expression is wanted)
            prec = kPrimary;
            return "(" + c_throw(te->x) + ", 0)";
        }
        prec = kAssign;
        return te->x != nullptr ? "throw " + expr(te->x, kAssign) : std::string("throw");
    }
    if (const auto* p = ir::get<ir::Paren>(e)) {   // (what the parentheses held, with its own precedence: the one that holds it decides whether they stay)
        int inner = kPrimary;
        std::string t = expr_inner(p->x, inner);
        prec = inner;
        return t;
    }
    if (const auto* s = ir::get<ir::Select>(e)) {
        prec = kPostfix;
        const std::string field = s->sym ? s->sym->name : std::string("field");
        if (field.size() >= 5 && field[0] == '_' && field.back() == '_' && s->obj != nullptr && field.find_first_not_of("0123456789_") == std::string::npos) {   // (the engine's `x._1_7_`: bytes 1 to 7 of x)
            const std::size_t mid = field.find('_', 1);
            if (mid != std::string::npos && mid + 1 < field.size() - 1) {
                prec = kPostfix;
                long extra = 0;
                Node* piece_obj = fold_piece(s->obj, extra);
                const std::string piece_from = std::to_string(std::atoi(field.substr(1, mid - 1).c_str()) + extra);
                if (extra != 0) {
                    const int bytes = std::atoi(field.substr(mid + 1, field.size() - mid - 2).c_str());
                    if (c_mode_) return "get_part_(&(" + expr(piece_obj) + "), " + piece_from + ", " + std::to_string(bytes) + ")";
                    return "cb_part(" + expr(piece_obj) + ", " + piece_from + ", " + std::to_string(bytes) + ")";
                }
                if (c_mode_) {   // (the bytes of a number: shifted down and masked)
                    if (const TypeP held = type_of(s->obj); held && (std::holds_alternative<ir::RecordType>(held->body) || std::holds_alternative<ir::ArrayType>(held->body))) {   // (of a structure: its bytes)
                        const int whole = std::atoi(field.substr(mid + 1, field.size() - mid - 2).c_str());
                        return "get_part_(&(" + expr(s->obj) + "), " + field.substr(1, mid - 1) + ", " + std::to_string(whole) + ")";
                    }
                    const int bytes = std::atoi(field.substr(mid + 1, field.size() - mid - 2).c_str());
                    return "(((uint64_t)(" + expr(s->obj) + ") >> " + std::to_string(8 * std::atoi(field.substr(1, mid - 1).c_str())) + ") & " + (bytes >= 8 ? std::string("~0ull") : std::to_string((1ull << (8 * bytes)) - 1) + "ull") + ")";
                }
                if (const TypeP held = type_of(s->obj); !c_mode_ && is_vector_array(held) && is_float_type(e->type)) {   // (a float or a double of a register: its bytes as that)
                    const int bytes = std::atoi(field.substr(mid + 1, field.size() - mid - 2).c_str());
                    if (bytes == 4 || bytes == 8) return "cb_partf<" + std::string(bytes == 4 ? "float" : "double") + ">(" + expr(s->obj) + ", " + field.substr(1, mid - 1) + ")";
                }
                const std::string part = "cb_part(" + expr(s->obj) + ", " + field.substr(1, mid - 1) + ", " + field.substr(mid + 1, field.size() - mid - 2) + ")";
                if (!c_mode_ && e->type && (is_ptr(e->type) || is_fnptr(e->type))) return mk_cast(type_text(e->type), part);   // (a pointer the program kept in a register's bytes)
                return part;
            }
        }
        if (field.starts_with("field_0x") && s->obj != nullptr) {   // (a place in the structure the structure does not name: the object's address and the offset)
            Node* object = s->obj;
            bool pointer_object = false;
            if (const auto* u = ir::get<ir::Unary>(object); u != nullptr && u->op == "*" && !u->postfix) {
                object = u->x;
                pointer_object = true;
            }
            bool named = false;
            TypeP of = type_of(object);
            if (of)
                if (const auto* pt = std::get_if<ir::PtrType>(&of->body)) of = pt->to;
            if (of)
                if (const auto* r = std::get_if<ir::RecordType>(&of->body))
                    for (const ir::RecordField& f : r->fields) named = named || (!f.pad && f.name == field);
            if (!named && (pointer_object || (of && std::holds_alternative<ir::RecordType>(of->body)))) {
                const std::string base = pointer_object ? expr(object) : "&" + expr(object, kUnary);
                return "(*" + mk_cast((e->type ? type_text(e->type) : strip_std(word_)) + " *", mk_cast(strip_std("std::uint8_t") + " *", base) + " + 0x" + field.substr(8)) + ")";
            }
        }
        if (ir::is<ir::This>(s->obj))
            return "this->" + (current_class_ != nullptr ? member_of(current_class_->qname.value_or(current_class_->name.value_or("")), s->sym.get(), field) : field);
        // (a field the class pointed to neither declares nor inherits -- a method of the class run on one of its bases' sub-objects
        // reads past the base -- is the bytes at its offset from that pointer)
        const auto unreached = [&](const std::string& of, Node* pointer) -> std::optional<std::string> {
            if (!s->sym || c_mode_) return std::nullopt;
            // (where the field is: its index, or the offset its name f_<hex> says)
            std::optional<std::uint64_t> at;
            if (s->sym->index) at = static_cast<std::uint64_t>(*s->sym->index);
            else if (field.size() > 2 && field.starts_with("f_") && field.find_first_not_of("0123456789abcdef", 2) == std::string::npos) at = std::stoull(field.substr(2), nullptr, 16);
            if (!at) return std::nullopt;
            const auto raw = [&] { return "(*" + mk_cast((e->type ? type_text(e->type) : strip_std(word_)) + " *", mk_cast(strip_std("std::uint8_t") + " *", expr(pointer)) + std::format(" + 0x{:x}", *at)) + ")"; };
            const auto known = class_by_name_.find(of);
            if (of.empty() || known == class_by_name_.end()) {   // (a pointer to no class -- a word, a byte -- has no fields: the bytes at the place)
                const auto to_word = [&](const TypeP& pt) {
                    const auto* p = pt ? std::get_if<ir::PtrType>(&pt->body) : nullptr;
                    return p != nullptr && p->to && (std::holds_alternative<ir::PrimType>(p->to->body) || std::holds_alternative<ir::VoidType>(p->to->body) || is_scalar_class(p->to));
                };
                if (to_word(type_of(pointer)) || to_word(pointer->type)) return raw();
                if (const TypeP held = type_of(pointer); held && (is_prim(held) || is_scalar_class(held)) && !is_ptr(held) && !std::holds_alternative<ir::VoidType>(held->body))   // (a number the program keeps an address in: the bytes at that address)
                    return "(*" + mk_cast((e->type ? type_text(e->type) : strip_std(word_)) + " *", number_of(pointer) + std::format(" + 0x{:x}", *at)) + ")";
                return std::nullopt;
            }
            const auto it = class_by_name_.find(of);
            const auto* cls = it != class_by_name_.end() ? ir::get<ir::ClassDecl>(it->second) : nullptr;
            if (cls == nullptr || !s->sym->index) return std::nullopt;
            std::vector<std::string> by;
            field_declarers(*cls, field, by);
            if (!by.empty()) return std::nullopt;
            return raw();
        };
        // (a pointer the function keeps in a number -- one stack slot the compiler gave values of several types: ImageFont's xStack_1f8 --
        // read through as the pointer the engine says it is)
        const auto through = [&](Node* p, Node* named) {
            while (const auto* cs = ir::get<ir::Cast>(named)) named = cs->x;   // (the variable under the conversions the engine put around it)
            if (const TypeP h = type_of(named); !c_mode_ && h && (is_prim(h) || is_scalar_class(h)) && !is_ptr(h) && p->type && is_ptr(p->type))
                return mk_cast(type_text(p->type), expr(p));
            return expr(p, kPostfix);
        };
        if (const auto* u = ir::get<ir::Unary>(s->obj); u != nullptr && u->op == "*" && !u->postfix) {
            const std::string of = class_pointed_to(type_of(u->x));
            if (const auto raw = unreached(of, u->x)) return *raw;
            return through(u->x, u->x) + "->" + member_of(of.empty() ? class_pointed_to(u->x->type) : of, s->sym.get(), field);
        }
        if (const auto* cs = ir::get<ir::Cast>(s->obj); cs != nullptr && cs->conv && *cs->conv == ir::ConvKind::RefCast) {
            const std::string of = class_pointed_to(s->obj->type);
            if (const auto raw = unreached(of, s->obj)) return *raw;
            return through(s->obj, cs->x) + "->" + member_of(of, s->sym.get(), field);
        }
        return expr(s->obj, kPostfix) + "." + field;
    }
    if (const auto* i = ir::get<ir::Index>(e)) {
        prec = kPostfix;
        std::vector<Node*> idx = ir::statements(i->index);
        std::string text = expr(i->arr, kPostfix);
        if (const TypeP held = type_of(i->arr); held && (is_prim(held) || is_scalar_class(held)) && !is_ptr(held)) {   // (an element of what a number addresses: through the pointer it is)
            const TypeP at = e->type && !std::holds_alternative<ir::VoidType>(e->type->body) ? e->type : TypeP();
            text = "(" + mk_cast((at ? type_text(at) : strip_std(word_)) + " *", expr(i->arr)) + ")";
        }
        for (Node* x : idx) text += "[" + expr(x) + "]";
        return text;
    }
    if (const auto* u = ir::get<ir::Unary>(e)) {
        if (u->op == "++" || u->op == "--") {
            prec = u->postfix ? kPostfix : kUnary;
            return u->postfix ? expr(u->x, kPostfix) + u->op : u->op + expr(u->x, kUnary);
        }
        prec = kUnary;
        std::string op = u->op;
        if (op == "-" || op == "+") {   // (- -x is not --x)
            const std::string inner = expr(u->x, kUnary);
            return op + (!inner.empty() && (inner[0] == '-' || inner[0] == '+') ? "(" + inner + ")" : inner);
        }
        if (op == "*" && !u->postfix && !c_mode_ && e->type && is_ptr(e->type)) {   // (`*&place` read whole, the pointer of the very type the place keeps: the place -- ImageFont's field at 0x24, whose address the engine typed a pointer to bytes)
            Node* at = u->x;
            while (const auto* cs = ir::get<ir::Cast>(at)) at = cs->x;
            if (const auto* amp = ir::get<ir::Unary>(at); amp != nullptr && amp->op == "&" && !amp->postfix)
                if (const TypeP held = type_of(amp->x); held && is_ptr(held) && *held == *e->type) {
                    prec = kPostfix;
                    return "(" + expr(amp->x) + ")";
                }
        }
        if (op == "*" && !u->postfix) {   // (the object at an address the program keeps in a number: through the pointer to what it holds)
            const TypeP held = type_of(u->x);
            if (!held || !(is_ptr(held) || is_fnptr(held) || std::holds_alternative<ir::ArrayType>(held->body))) {
                const TypeP at = e->type;
                if (at && (std::holds_alternative<ir::VoidType>(at->body) || std::holds_alternative<ir::FnType>(at->body) || std::holds_alternative<ir::ArrayType>(at->body) || is_fnptr(at)))
                    return op + expr(u->x, kUnary);
                return "*" + mk_cast((at ? type_text(at) : strip_std(word_)) + " *", expr(u->x));
            }
        }
        if (op == "&" && !u->postfix && !c_mode_)   // (the address of bytes of a place, `&x._4_4_`: the place's address and the offset -- cb_part is a value)
            if (const auto* ps = ir::get<ir::Select>(u->x); ps != nullptr && ps->sym && ps->obj != nullptr) {
                const std::string& fname = ps->sym->name;
                const std::size_t mid = fname.size() >= 5 && fname[0] == '_' && fname.back() == '_' && fname.find_first_not_of("0123456789_") == std::string::npos ? fname.find('_', 1) : std::string::npos;
                if (mid != std::string::npos && mid + 1 < fname.size() - 1) {
                    prec = kPostfix;
                    const std::string at = "(" + mk_cast(strip_std("std::uint8_t") + " *", "&" + expr(ps->obj, kUnary)) + " + " + fname.substr(1, mid - 1) + ")";
                    return e->type && is_ptr(e->type) ? mk_cast(type_text(e->type), at) : at;
                }
            }
        if (op == "&" && !u->postfix && !c_mode_ && e->type && is_ptr(e->type) && (ir::is<ir::Unary>(u->x) || ir::is<ir::Index>(u->x) || ir::is<ir::Select>(u->x))) {   // (the address of a place, as the pointer the engine says it is)
            prec = kPostfix;
            return mk_cast(type_text(e->type), "&" + expr(u->x, kUnary));
        }
        return op + expr(u->x, kUnary);
    }
    if (const auto* b = ir::get<ir::Binary>(e)) {
        prec = binary_precedence(b->op);
        if (b->op == ",")   // (`x = x, y`: the engine's copy of a register into itself is no step -- `this = this` cannot be written)
            if (const auto* as = ir::get<ir::Assign>(b->left); as != nullptr && (!as->op || *as->op == "=") && expr(as->target) == expr(as->value)) return expr(b->right, 1);
        if (!c_mode_ && (b->op == "<" || b->op == "<=" || b->op == ">" || b->op == ">="))
            if (std::string t = compared(*b, prec); !t.empty()) return t;
        if (!c_mode_ && (b->op == "==" || b->op == "!=" || b->op == "<" || b->op == "<=" || b->op == ">" || b->op == ">=")) {   // (the null pointer against a number is that number's zero)
            const auto null_lit = [](Node* x) {
                while (true) {
                    if (const auto* p = ir::get<ir::Paren>(x)) x = p->x;
                    else if (const auto* cs = ir::get<ir::Cast>(x)) x = cs->x;
                    else break;
                }
                const auto* l = ir::get<ir::Lit>(x);
                return l != nullptr && (std::holds_alternative<std::monostate>(l->value) || is_zero_lit(x));
            };
            const auto plain = [&](Node* x) { const TypeP t = type_of(x); return t && (is_prim(t) || is_scalar_class(t)) && !is_ptr(t); };
            if (null_lit(b->left) && plain(b->right)) return "0 " + b->op + " " + expr(b->right, prec + 1);
            if (null_lit(b->right) && plain(b->left)) return expr(b->left, prec) + " " + b->op + " 0";
        }
        if (!c_mode_ && (b->op == "<" || b->op == "<=" || b->op == ">" || b->op == ">=" || b->op == "==" || b->op == "!=")) {   // (pointers of unlike kinds: the numbers they are)
            const TypeP lt = type_of(b->left), rt = type_of(b->right);
            if (lt && rt && is_ptr(lt) && is_ptr(rt) && !(*lt == *rt) && std::get<ir::PtrType>(lt->body).to && std::get<ir::PtrType>(rt->body).to && !std::holds_alternative<ir::VoidType>(std::get<ir::PtrType>(lt->body).to->body) && !std::holds_alternative<ir::VoidType>(std::get<ir::PtrType>(rt->body).to->body))
                return number_of(b->left) + " " + b->op + " " + number_of(b->right);
        }
        if (old() && b->op == "&") {   // (the low word or byte of a number: LOWORD and LOBYTE are casts, which that compiler makes another instruction of than of a mask)
            const auto* mask = ir::get<ir::Lit>(b->right);
            const auto* i = mask != nullptr ? std::get_if<std::int64_t>(&mask->value) : nullptr;
            const auto* u = mask != nullptr ? std::get_if<std::uint64_t>(&mask->value) : nullptr;
            const std::uint64_t value = i != nullptr ? static_cast<std::uint64_t>(*i) : u != nullptr ? *u : 0;
            const TypeP t = type_of(b->left);
            const std::string whole = t && (is_prim(t) || is_scalar_class(t)) ? type_text(t) : std::string();
            if ((value == 0xFFFF || value == 0xFF) && (whole == "std::int32_t" || whole == "std::uint32_t" || whole == "int" || whole == "unsigned int" || whole == "unsigned"))
                return std::string(whole.find('u') != std::string::npos ? "(unsigned int)" : "") + (value == 0xFF ? "(unsigned char)(" : "(unsigned short)(") + expr(b->left) + ")";
        }
        if (b->op == "<" || b->op == "<=" || b->op == ">" || b->op == ">=") {   // (a pointer against a number: the pointer as the number it is)
            const auto addressy = [&](Node* x) { const TypeP t = type_of(x); return t && (is_ptr(t) || std::holds_alternative<ir::ArrayType>(t->body)); };
            const bool l = addressy(b->left), r = addressy(b->right);
            const auto number = [](Node* x) { while (const auto* c = ir::get<ir::Cast>(x)) x = c->x; while (const auto* p = ir::get<ir::Paren>(x)) x = p->x; return ir::is<ir::Lit>(x); };
            if (!c_mode_ && number(b->left) != number(b->right))   // (a number against a variable whose type is not known here: it may be a pointer)
                return (number(b->left) ? expr(b->left, prec) : number_of(b->left)) + " " + b->op + " " + (number(b->right) ? expr(b->right, prec + 1) : number_of(b->right));
            if (l != r && !c_mode_) {
                const std::string lt = l ? "reinterpret_cast<std::uintptr_t>(" + expr(b->left) + ")" : expr(b->left, prec);
                const std::string rt = r ? "reinterpret_cast<std::uintptr_t>(" + expr(b->right) + ")" : expr(b->right, prec + 1);
                return lt + " " + b->op + " " + rt;
            }
        }
        if (b->op == "==" || b->op == "!=") {   // (a pointer against a number, or one whose kind is not known here: both as the numbers they are)
            const auto number = [](Node* x) { while (const auto* c = ir::get<ir::Cast>(x)) x = c->x; while (const auto* p = ir::get<ir::Paren>(x)) x = p->x; return ir::is<ir::Lit>(x); };
            const TypeP lt = type_of(b->left), rt = type_of(b->right);
            const auto nonzero_number = [&](Node* x) { while (const auto* c = ir::get<ir::Cast>(x)) x = c->x; while (const auto* p = ir::get<ir::Paren>(x)) x = p->x; return ir::is<ir::Lit>(x) && !is_zero_lit(x); };
            const bool same = lt && rt && *lt == *rt && !is_ptr(lt);
            const auto plain_number = [&](Node* x, const TypeP& t) { return number(x) || (t && (is_prim(t) || is_scalar_class(t)) && !is_ptr(t)); };
            if (!same && !(plain_number(b->left, lt) && plain_number(b->right, rt)) && !(lt && rt && is_ptr(lt) && is_ptr(rt) && *lt == *rt && !nonzero_number(b->left) && !nonzero_number(b->right))) {
                const auto as_number = [&](Node* x, const TypeP& t, int min) {
                    if (is_zero_lit(x) || (number(x) && !(t && is_ptr(t)))) return expr(x, min);
                    return c_mode_ ? expr(x, min) : number_of(x);
                };
                return as_number(b->left, lt, prec) + " " + b->op + " " + as_number(b->right, rt, prec + 1);
            }
        }
        if (!c_mode_ && b->op == "+" && e->type && (is_prim(e->type) || is_scalar_class(e->type)) && !is_ptr(e->type)) {   // (a sum the program keeps as a number: an address in it is the number it is, not a pointer stepped by its type's size)
            const auto lit = [](Node* x) { while (const auto* c = ir::get<ir::Cast>(x)) x = c->x; while (const auto* p = ir::get<ir::Paren>(x)) x = p->x; return ir::is<ir::Lit>(x); };
            // (an object's address; or any pointer added to a number that is no constant -- a word's pointer moved by an offset stays one, stepped as the program reads through it)
            const auto addressy = [&](Node* x) {
                const TypeP t = type_of(x);
                if (!class_pointed_to(t).empty()) return true;
                Node* other = x == b->left ? b->right : b->left;
                const TypeP ot = type_of(other);
                return t && is_ptr(t) && !lit(other) && ot && is_prim(ot) && !is_ptr(ot);
            };
            if (addressy(b->left) || addressy(b->right))
                return (addressy(b->left) ? number_of(b->left) : expr(b->left, prec)) + " + " + (addressy(b->right) ? number_of(b->right) : expr(b->right, prec + 1));
        }
        if (b->op == "-") {   // (a pointer taken from a number, or from a pointer of another kind: the difference of the addresses)
            const TypeP lt = type_of(b->left), rt = type_of(b->right);
            const auto addressy = [](const TypeP& t) { return t && (is_ptr(t) || std::holds_alternative<ir::ArrayType>(t->body)); };
            if ((addressy(rt) && !addressy(lt)) || (addressy(lt) && addressy(rt) && !(*lt == *rt))) {
                const auto number = [&](Node* x, const TypeP& t) { return addressy(t) ? (c_mode_ ? "((uintptr_t)(" + expr(x) + "))" : number_of(x)) : expr(x, kUnary); };
                return number(b->left, lt) + " - " + number(b->right, rt);
            }
        }
        if (!c_mode_ && (b->op == "&" || b->op == "|" || b->op == "^")) {   // (a register's bytes against memory, or against the bytes of a bigger register: read as the register is)
            const auto vector_text = [&](Node* x) {
                const TypeP t = type_of(x);
                const std::string text = t && is_vector_array(t) ? type_text(t) : std::string();
                return text.starts_with("cb_bytes<") ? text : std::string();
            };
            // the address of the bytes an operand stands for, when it is not a register of the other's size: an array (or a bigger register) or a place inside one
            const auto memory = [&](Node* x, const std::string& want) -> std::string {
                if (const auto* sum = ir::get<ir::Binary>(x); sum != nullptr && (sum->op == "+" || sum->op == "-") && sum->right != nullptr && ir::is<ir::Lit>(sum->right)) {
                    const TypeP bt = type_of(sum->left);
                    if (bt && std::holds_alternative<ir::ArrayType>(bt->body)) {
                        const std::string at = is_vector_array(bt) ? "(" + expr(sum->left) + ").b" : expr(sum->left, kPostfix);
                        return at + " " + sum->op + " " + expr(sum->right, 13);
                    }
                    return {};
                }
                const TypeP t = type_of(x);
                if (!t || !std::holds_alternative<ir::ArrayType>(t->body)) return {};
                if (is_vector_array(t)) return vector_text(x) == want ? std::string() : "(" + expr(x) + ").b";
                return expr(x);
            };
            const std::string lv = vector_text(b->left), rv = vector_text(b->right);
            if (!lv.empty()) {
                if (const std::string m = rv.empty() || rv != lv ? memory(b->right, lv) : std::string(); !m.empty())
                    return expr(b->left, prec) + " " + b->op + " cb_load<" + lv.substr(9, lv.find('>') - 9) + ">(" + m + ")";
            }
            if (!rv.empty()) {
                if (const std::string m = lv.empty() || rv != lv ? memory(b->left, rv) : std::string(); !m.empty())
                    return "cb_load<" + rv.substr(9, rv.find('>') - 9) + ">(" + m + ") " + b->op + " " + expr(b->right, prec + 1);
            }
        }
        if ((b->op == "&" || b->op == "|" || b->op == "^" || b->op == "<<" || b->op == ">>" || b->op == "*" || b->op == "/" || b->op == "%")) {   // (arithmetic of numbers on what the program kept as a pointer)
            const auto addressy = [&](Node* x) { const TypeP t = type_of(x); return t && (is_ptr(t) || std::holds_alternative<ir::ArrayType>(t->body)); };
            const auto number = [&](Node* x) { return c_mode_ ? "((uintptr_t)(" + expr(x) + "))" : number_of(x); };
            const std::string l = addressy(b->left) ? number(b->left) : expr(b->left, prec);
            const std::string r = addressy(b->right) ? number(b->right) : expr(b->right, prec + 1);
            return l + " " + b->op + " " + r;
        }
        return expr(b->left, prec) + " " + b->op + " " + expr(b->right, prec + 1);
    }
    if (const auto* a = ir::get<ir::Assign>(e)) {
        prec = kAssign;
        const auto dropped = [](const Node* v) {   // (a value that is nothing, whatever the engine wrapped around it)
            while (true) {
                if (const auto* p = ir::get<ir::Paren>(v)) v = p->x;
                else if (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
                else break;
            }
            return v != nullptr && ir::is<ir::Empty>(v);
        };
        if (!a->op) {   // (a call of the C library that gives nothing back, where the engine's register held a result: the call alone -- C does not take a void as a value)
            const Node* v = a->value;
            while (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
            if (const auto* call = ir::get<ir::Call>(v)) {
                const auto* hn = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
                const std::string cn = hn != nullptr && hn->sym ? hn->sym->name : call->sym ? call->sym->name : std::string();
                if (cn == "abort" || cn == "exit" || cn == "_exit" || cn == "quick_exit") return expr(const_cast<Node*>(v), kAssign);
            }
        }
        if (!a->op && !c_mode_) {   // (the C library's allocation: free gives nothing back -- the call alone; malloc and its kin give an address -- as the place takes it)
            const Node* v = a->value;
            while (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
            if (const auto* call = ir::get<ir::Call>(v)) {
                const auto* hn = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
                const std::string cn = hn != nullptr && hn->sym ? hn->sym->name : call->sym ? call->sym->name : std::string();
                if (cn == "free") return expr(const_cast<Node*>(v), kAssign);
                if (cn == "malloc" || cn == "calloc" || cn == "realloc" || cn == "_malloc_crt" || cn == "_calloc_crt") {
                    const TypeP want = type_of(a->target);
                    return expr(a->target, kUnary) + " = " + (want ? mk_cast(type_text(want), expr(const_cast<Node*>(v))) : expr(const_cast<Node*>(v)));
                }
            }
        }
        if (!a->op && dropped(a->value)) {   // (the result of a call the writer dropped -- the stack cookie's check -- where the engine's register held it: nothing known; the place is set to nothing)
            const TypeP want = type_of(a->target);
            return expr(a->target, kUnary) + " = " + (want && (is_ptr(want) || is_fnptr(want)) ? (c_mode_ ? "0" : "nullptr") : "0");
        }
        Node* place = a->target;   // (what is assigned to is the place, not a conversion of it)
        while (const auto* cs = ir::get<ir::Cast>(place)) {
            if (!(ir::is<ir::Name>(cs->x) || ir::is<ir::Select>(cs->x) || ir::is<ir::Index>(cs->x) || ir::is<ir::Unary>(cs->x) || ir::is<ir::Cast>(cs->x) || ir::is<ir::Paren>(cs->x))) break;
            place = cs->x;
        }
        if (const auto* part = ir::get<ir::Select>(a->target); part != nullptr && !a->op && part->sym && part->obj != nullptr) {   // (a store into bytes of a variable: `x._0_1_ = v`)
            const std::string& field = part->sym->name;
            const std::size_t mid = field.size() >= 5 && field[0] == '_' && field.back() == '_' && field.find_first_not_of("0123456789_") == std::string::npos ? field.find('_', 1) : std::string::npos;
            if (mid != std::string::npos && mid + 1 < field.size() - 1) {
                prec = kPostfix;
                long extra = 0;
                Node* piece_obj = fold_piece(part->obj, extra);
                const std::string piece_from = std::to_string(std::atoi(field.substr(1, mid - 1).c_str()) + extra);
                if (c_mode_) return "PUT_PART(" + expr(piece_obj) + ", " + piece_from + ", " + field.substr(mid + 1, field.size() - mid - 2) + ", " + expr(a->value) + ")";
                return "cb_put(" + expr(piece_obj) + ", " + piece_from + ", " + field.substr(mid + 1, field.size() - mid - 2) + ", " + expr(a->value) + ")";
            }
        }
        if (!a->op && ir::is<ir::Name>(a->target)) {   // (an address into a variable the program kept as another kind of pointer, or a number into one it kept as a pointer: converted to what the variable is)
            const Node* v = a->value;
            while (true) {
                if (const auto* p = ir::get<ir::Paren>(v)) v = p->x;
                else if (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
                else break;
            }
            const auto* amp = ir::get<ir::Unary>(v);
            const bool address = ir::is<ir::AddressOf>(v) || (amp != nullptr && amp->op == "&" && !amp->postfix);
            const bool number = ir::is<ir::Lit>(v) && !is_zero_lit(const_cast<Node*>(v)) && !std::holds_alternative<std::string>(ir::get<ir::Lit>(v)->value);
            const TypeP want = type_of(a->target);
            if (address || (number && (!want || is_ptr(want)))) return c_mode_ ? expr(place, kUnary) + " = " + expr(a->value) : stored(place, a->value);
        }
        Node* bare_value = a->value;   // (the value without the conversions the engine put around it)
        while (true) {
            if (const auto* p = ir::get<ir::Paren>(bare_value)) bare_value = p->x;
            else if (const auto* cs = ir::get<ir::Cast>(bare_value)) bare_value = cs->x;
            else break;
        }
        if (!a->op && !c_mode_ && ir::is<ir::Lit>(bare_value) && !is_zero_lit(bare_value) && !std::holds_alternative<std::string>(ir::get<ir::Lit>(bare_value)->value) && (ir::is<ir::Index>(place) || ir::is<ir::Select>(place) || ir::is<ir::Unary>(place))) {   // (a number into a place that is a pointer)
            const TypeP want = type_of(place);
            if (want && is_ptr(want)) return stored(place, a->value);
        }
        if (!a->op && !c_mode_ && ir::is<ir::Name>(place) && !is_zero_lit(bare_value)) {   // (a number into a variable kept as a pointer -- a slot the compiler reused for both: ImageFont's pxStack_1e0)
            const TypeP want = type_of(place);
            const TypeP vt = type_of(bare_value);
            if (want && is_ptr(want) && vt && is_prim(vt) && !is_ptr(vt) && !std::holds_alternative<ir::VoidType>(vt->body))
                return stored(place, a->value);
        }
        if (!a->op && !c_mode_) {   // (a register's bytes stored at an address inside an array: the bytes at that address)
            const auto* sum = ir::get<ir::Binary>(place);
            const TypeP vt = type_of(a->value);
            if (sum != nullptr && sum->op == "+" && vt && is_vector_array(vt)) {
                const TypeP at = type_of(sum->left);
                if (at && (std::holds_alternative<ir::ArrayType>(at->body) || is_ptr(at))) return "cb_store(" + expr(place) + ", " + expr(a->value) + ")";
            }
        }
        if (!a->op && !c_mode_)
            if (std::string t = pointer_sum_assign(*a, place, bare_value); !t.empty()) return t;
        if (!a->op && !c_mode_) {   // (a number the engine's helper makes (SUB168, ZEXT, CONCAT) into a place that is a pointer)
            const Node* v = a->value;
            while (const auto* p = ir::get<ir::Paren>(v)) v = p->x;
            const auto* call = ir::get<ir::Call>(v);
            const auto* callee = call != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
            const std::string helper = callee != nullptr && callee->sym ? callee->sym->name : call != nullptr && call->sym ? call->sym->name : std::string();
            const TypeP want = type_of(a->target);
            if (!helper.empty() && (helper.starts_with("SUB") || helper.starts_with("ZEXT") || helper.starts_with("SEXT") || helper.starts_with("CONCAT")) && want && is_ptr(want))
                return stored(place, a->value);
        }
        if (!a->op && !c_mode_) {   // (what the program says is a pointer where a number is, or the other way, or one whose kind is not known here: converted to what the target is)
            const TypeP want = type_of(a->target);
            TypeP have = type_of(a->value);
            if (const TypeP bare = type_of(bare_value); bare && bare_value != a->value) have = bare;   // (what the value is under the conversions the engine put around it)
            const auto addressy = [](const TypeP& t) { return t && (is_ptr(t) || is_fnptr(t) || std::holds_alternative<ir::ArrayType>(t->body)); };
            const bool scalar_want = want && (is_prim(want) || is_scalar_class(want) || is_ptr(want) || is_fnptr(want));
            if (!ir::is<ir::Lit>(a->value) && (!want || !have || addressy(want) != addressy(have) || (addressy(want) && !(*want == *have))) && (!want || scalar_want) && !(want && have && std::holds_alternative<ir::VoidType>(have->body))) {
                if (!(have && std::holds_alternative<ir::RecordType>(have->body)))
                    return stored(place, a->value);
            }
        }
        if (!a->op && c_mode_) {   // (a number stored into an array -- the bytes of a value the engine kept in a stack slot: C does not assign arrays; the number's bytes are copied)
            const TypeP at = type_of(place), vt = type_of(a->value);
            if (at && std::holds_alternative<ir::ArrayType>(at->body) && !(vt && (std::holds_alternative<ir::RecordType>(vt->body) || (std::holds_alternative<ir::ArrayType>(vt->body) && !ir::is<ir::Call>(a->value))))) {
                prec = kPrimary;
                const std::string where = expr(place, kAssign + 1);
                return "memcpy(" + where + ", &(uint64_t){(uint64_t)(" + expr(a->value, kAssign + 1) + ")}, sizeof(" + where + ") < sizeof(uint64_t) ? sizeof(" + where + ") : sizeof(uint64_t))";
            }
        }
        return expr(place, kUnary) + " " + a->op.value_or("") + "= " + (a->op ? expr(a->value, kAssign) : coerced(a->value, type_of(a->target), kAssign));
    }
    if (const auto* c = ir::get<ir::Cond>(e)) {
        prec = kCond;
        return expr(c->cond, kCond + 1) + " ? " + expr(c->then, kAssign) + " : " + expr(c->orelse, kCond);
    }
    if (const auto* cv = ir::get<ir::Cast>(e); cv != nullptr && !c_mode_ && e->type) {   // (what a destructor gives back, used as a value: nothing -- the call, then the type's zero)
        const Node* x = cv->x;
        while (const auto* inner = ir::get<ir::Cast>(x)) x = inner->x;
        if (const auto* call = ir::get<ir::Call>(x); call != nullptr && call->sym && call->sym->name.starts_with("~")) {
            prec = kPrimary;
            return "(" + expr(const_cast<Node*>(x), kAssign) + ", " + mk_cast(type_text(e->type), "0") + ")";
        }
    }
    if (ir::is<ir::Cast>(e)) {
        std::string t = cast_text(e);
        prec = t.starts_with("static_cast<") || t.starts_with("reinterpret_cast<") || t.starts_with("cb_cast<") || t.starts_with("((") ? kPostfix : kUnary;
        if (t == "nullptr" || t == "0") prec = kPrimary;
        return t;
    }
    if (const auto* c = ir::get<ir::Call>(e)) {
        prec = kPostfix;
        if (returns_object(*c)) return with_place(*c);
        struct Arguments {   // (kept while this call is written)
            decltype(argument_text_)& kept;
            std::vector<const Node*> mine;
            ~Arguments() {
                for (const Node* n : mine) kept.erase(n);
            }
        } arguments{argument_text_, {}};
        for (const Node* x : c->args)
            if (x != nullptr && argument_text_.try_emplace(x).second) arguments.mine.push_back(x);
        std::string a = args_text(c->args);
        if (!c_mode_ && !c->args.empty()) {   // (the engine's joins and cuts of a value take numbers: an address the engine kept there is its number)
            const auto* hn = c->target != nullptr ? ir::get<ir::Name>(c->target) : nullptr;
            const std::string hname = hn != nullptr && hn->sym ? hn->sym->name : c->sym ? c->sym->name : std::string();
            if (hname.starts_with("CONCAT") || hname.starts_with("SUB") || hname.starts_with("ZEXT") || hname.starts_with("SEXT")) {
                std::string adapted;
                for (std::size_t i = 0; i < c->args.size(); ++i) {
                    const TypeP at = type_of(c->args[i]);
                    adapted += (i ? ", " : "") + (at && (is_ptr(at) || std::holds_alternative<ir::ArrayType>(at->body)) ? number_of(c->args[i]) : expr(c->args[i], kAssign + 1));
                }
                a = adapted;
            }
            if (!c_mode_ && !hname.empty()) {   // (the C library's text functions take text: a buffer of bytes, a literal kept as a number, as the characters they are)
                static const std::map<std::string, std::vector<std::size_t>> text_args = {
                    {"sprintf", {0, 1}}, {"strlen", {0}}, {"strcmp", {0, 1}}, {"strncmp", {0, 1}}, {"strcpy", {0, 1}}, {"strncpy", {0, 1}},
                    {"strcat", {0, 1}}, {"strcspn", {0, 1}}, {"strspn", {0, 1}}, {"strtok", {0, 1}}, {"strrchr", {0}}, {"strchr", {0}},
                    {"strstr", {0, 1}}, {"_stricmp", {0, 1}}, {"_strnicmp", {0, 1}}, {"atoi", {0}}, {"atof", {0}}, {"sscanf", {0, 1}}};
                if (const auto it = text_args.find(hname); it != text_args.end()) {
                    const TypeP chars = ir::pointer_to(ir::class_type("char"));
                    std::string typed;
                    for (std::size_t i = 0; i < c->args.size(); ++i) {
                        std::string t;
                        if (std::find(it->second.begin(), it->second.end(), i) != it->second.end()) {
                            const Node* v = c->args[i];
                            while (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
                            const auto* lit = ir::get<ir::Lit>(v);
                            const TypeP have = type_of(c->args[i]);
                            if (lit != nullptr && std::holds_alternative<std::string>(lit->value)) t = string_literal(std::get<std::string>(lit->value));
                            else if (have && *have == *chars) t = expr(c->args[i], kAssign + 1);
                            else t = mk_cast("char *", expr(c->args[i], kAssign + 1));
                        } else {
                            t = expr(c->args[i], kAssign + 1);
                        }
                        typed += (i ? ", " : "") + t;
                    }
                    a = typed;
                }
            }
        }
        if (!c->sym) {   // through an expression: a function by name (the decompiler's call of a function) or a pointer
            if (const auto* nm = ir::get<ir::Name>(c->target); nm != nullptr && nm->sym && nm->sym->kind == ir::SymKind::Function) {
                // (an argument of the other kind of word than the function takes -- a pointer for a number, a number for a pointer -- is converted)
                if (const auto fn = function_by_name_.find(nm->sym->name); fn != function_by_name_.end()) {
                    const auto& params = ir::get<ir::MethodDecl>(fn->second)->params;
                    std::string adapted;
                    // (arguments past the function's parameters: registers the engine took for arguments the function never reads)
                    for (std::size_t i = 0; i < c->args.size() && i < params.size(); ++i) {
                        std::string one = expr(c->args[i], kAssign + 1);
                        TypeP at = type_of(c->args[i]);
                        if (i < params.size()) {
                            const TypeP pt = ir::get<ir::Param>(params[i])->type;
                            const bool arg_ptr = at && (is_ptr(at) || std::holds_alternative<ir::ArrayType>(at->body));
                            const bool param_ptr = pt && (is_ptr(pt) || is_fnptr(pt));
                            // (a number or pointer of another kind than the parameter's, or one whose kind is not known here: converted to it)
                            if (pt && (is_prim(pt) || is_scalar_class(pt) || param_ptr) && !(at && *at == *pt) && !(ir::is<ir::Lit>(c->args[i]) && !param_ptr)) one = mk_cast(type_text(pt), one);
                            else if (at && pt && arg_ptr != param_ptr) one = mk_cast(type_text(pt), one);
                        }
                        adapted += (i ? ", " : "") + one;
                    }
                    for (std::size_t i = c->args.size(); i < params.size(); ++i) adapted += (i ? ", " : "") + std::string("0");   // (an argument the engine saw no register for)
                    if (!params.empty() && open_list(*ir::get<ir::Param>(params.back())))
                        for (std::size_t i = params.size(); i < c->args.size(); ++i) adapted += ", " + expr(c->args[i], kAssign + 1);
                    const auto* callee = ir::get<ir::MethodDecl>(fn->second);
                    if (e != statement_call_ && callee->ret && std::holds_alternative<ir::VoidType>(callee->ret->body)) {   // (the engine saw a value in the result's register: the call, then that register's nothing)
                        prec = kPrimary;
                        return "(" + nm->sym->name + "(" + adapted + "), " + (c_mode_ ? "(uint64_t)0" : "std::uint64_t(0)") + ")";
                    }
                    return nm->sym->name + "(" + adapted + ")";
                }
                // (a function of the C library the program calls by name: an argument that is a pointer is given as the address it is, whatever kind of number or pointer the engine kept it as;
                // an argument the engine saw no register for is 0)
                static const std::map<std::string, std::string> library_arguments = {   // p an address, s a string, n a number
                    {"memcpy", "ppn"}, {"memmove", "ppn"}, {"memset", "pnn"}, {"memcmp", "ppn"}, {"memchr", "mnn"}, {"strlen", "s"}, {"strcpy", "ss"}, {"strncpy", "ssn"}, {"strcmp", "ss"},
                    {"strncmp", "ssn"}, {"strcat", "ss"}, {"strncat", "ssn"}, {"strchr", "sn"}, {"strrchr", "sn"}, {"strstr", "ss"}, {"puts", "s"}, {"fputs", "sp"}, {"fputc", "np"},
                    {"fflush", "p"}, {"fclose", "p"}, {"fopen", "ss"}, {"fread", "pnnp"}, {"fwrite", "pnnp"}, {"free", "p"}, {"realloc", "pn"}, {"atoi", "s"}, {"atol", "s"}, {"strtol", "spn"},
                    {"strtoul", "spn"}, {"qsort", "pnnp"}, {"bsearch", "ppnnp"}, {"getenv", "s"}, {"system", "s"}, {"atexit", "F"},
                    {"printf", "s"}, {"fprintf", "ps"}, {"sprintf", "ss"}, {"scanf", "s"}, {"fscanf", "ps"}, {"sscanf", "ss"}};
                // (before 1998 nothing converts an address to a FILE's: a function that takes one is called by its own address)
                static const std::set<std::string> takes_a_file = {"fclose", "fflush", "fprintf", "fputc", "fputs", "fread", "fwrite"};
                const bool file = in_headers(nm->sym->name) && takes_a_file.contains(nm->sym->name);
                if (const auto lib = library_arguments.find(nm->sym->name); lib != library_arguments.end() && !c->args.empty() && !file) {
                    std::string adapted;
                    const std::string& kinds = lib->second;
                    // (text of the program given where the function only reads: the text itself. A first argument of two is a place to write or one the result points into)
                    const auto plain_text = [&](std::size_t i) -> const std::string* {
                        if (i >= kinds.size() || kinds[i] != 's' || c_mode_ || !(i > 0 || kinds.size() == 1 || nm->sym->name == "strcmp" || nm->sym->name == "strncmp")) return nullptr;
                        const Node* v = c->args[i];
                        while (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
                        const auto* lit = ir::get<ir::Lit>(v);
                        return lit != nullptr ? std::get_if<std::string>(&lit->value) : nullptr;
                    };
                    for (std::size_t i = 0; i < std::max(c->args.size(), kinds.size()); ++i) {
                        std::string one;
                        if (i >= c->args.size()) one = "0";
                        else if (const std::string* words = plain_text(i)) one = string_literal(*words);
                        else if (i < kinds.size() && (kinds[i] == 'p' || kinds[i] == 's' || kinds[i] == 'm') && !c_mode_) one = (kinds[i] == 's' ? "static_cast<char *>(cb_ptr(" : kinds[i] == 'm' ? "static_cast<void *>(cb_ptr(" : "cb_ptr(") + expr(c->args[i]) + (kinds[i] == 'p' ? ")" : "))");
                        else if (i < kinds.size() && kinds[i] == 'F' && !c_mode_) one = "cb_cast<void (*)()>(" + expr(c->args[i]) + ")";
                        else if (i < kinds.size() && kinds[i] == 'n' && !c_mode_ && [&] { const TypeP at = type_of(c->args[i]); return at && (is_ptr(at) || std::holds_alternative<ir::ArrayType>(at->body)); }()) one = number_of(c->args[i]);   // (a pointer the engine kept where a number goes)
                        else one = expr(c->args[i], kAssign + 1);
                        adapted += (i ? ", " : "") + one;
                    }
                    static const std::set<std::string> returns_address = {"memchr", "strchr", "strrchr", "strstr", "memcpy", "memmove", "memset", "strcpy", "strncpy", "strcat", "strncat", "fopen", "realloc", "getenv"};
                    const std::string library_call = nm->sym->name + "(" + adapted + ")";
                    if (returns_address.contains(nm->sym->name) && e != statement_call_ && e->type && (is_prim(e->type) || is_scalar_class(e->type)) && !is_ptr(e->type)) {   // (the address the program kept as a number)
                        prec = kPostfix;
                        return mk_cast(type_text(e->type), library_call);
                    }
                    return library_call;
                }
                if (vector_used_.contains(nm->sym->name) && !c_mode_) {   // (a processor instruction: its intrinsic; one with an immediate takes it as a template argument)
                    const vec::Op* op = vec::find(nm->sym->name);
                    std::vector<Node*> operands = c->args;
                    std::string imm;
                    if (op->imm) {
                        if (operands.empty() || !ir::is<ir::Lit>(operands.back())) decline("a processor instruction whose immediate is not a number: " + nm->sym->name);
                        imm = "<" + expr(operands.back()) + ">";
                        operands.pop_back();
                    }
                    std::string given;
                    for (std::size_t i = 0; i < operands.size(); ++i) given += (i ? ", " : "") + expr(operands[i], kAssign + 1);
                    return nm->sym->name + imm + "(" + given + ")";
                }
                if (c_mode_ && pseudo_.contains(nm->sym->name)) {   // (an x87 operation that is the library's function: written as it)
                    const std::string& w = nm->sym->name;
                    const auto arg = [&](std::size_t i) { return i < c->args.size() ? "(double)(" + expr(c->args[i], kAssign) + ")" : std::string("0.0"); };
                    const std::size_t given = c->args.size();
                    prec = kPostfix;
                    if (w == "fsin" && given == 1) return "sin(" + arg(0) + ")";
                    if (w == "fcos" && given == 1) return "cos(" + arg(0) + ")";
                    if (w == "fptan" && given == 1) return "tan(" + arg(0) + ")";
                    if (w == "fpatan" && given == 2) return "atan2(" + arg(0) + ", " + arg(1) + ")";
                    if (w == "fscale" && given == 2) return "ldexp(" + arg(0) + ", (int)(" + expr(c->args[1], kAssign) + "))";
                    if (w == "f2xm1" && given == 1) return "(pow(2.0, " + arg(0) + ") - 1.0)";
                }
                if (vector_used_.contains(nm->sym->name) || pseudo_.contains(nm->sym->name)) decline("a processor instruction: " + nm->sym->name);
                if (stdcall_.contains(nm->sym->name)) {   // (an import of a 32-bit program: as many arguments as its name says)
                    std::string adapted;
                    const std::size_t want = extern_arity_[nm->sym->name];
                    std::string takes;   // (what it takes as this call gives it, where that is a structure by value: `PtInRect(&rect, point)`)
                    const bool pairs = std::ranges::any_of(c->args, [](const Node* a) { return is_pair(a); });
                    std::size_t words = 0;
                    for (std::size_t i = 0; words < want; ++i) {
                        const bool pair = i < c->args.size() && is_pair(c->args[i]);
                        adapted += (i ? ", " : "") + (i >= c->args.size() ? std::string("0") : pair ? expr(c->args[i], kAssign + 1) : mk_cast(stdcall_word(), expr(c->args[i], kAssign + 1)));
                        takes += (i ? ", " : "") + (pair ? std::string("cb_pair") : stdcall_word());
                        words += pair ? 2 : 1;
                    }
                    const std::string called = outside(nm->sym->name) + nm->sym->name;
                    const std::string call = (pairs ? "((" + stdcall_word() + " (__stdcall *)(" + takes + "))" + called + ")" : called) + "(" + adapted + ")";
                    const TypeP rt = e->type;
                    if (rt && (is_ptr(rt) || is_fnptr(rt) || is_prim(rt) || is_scalar_class(rt)) && e != statement_call_) {
                        prec = kPostfix;
                        return mk_cast(type_text(rt), call);
                    }
                    return call;
                }
                if (extern_functions_.contains(nm->sym->name) && !c_mode_) {   // (what the library gives back, as the kind of thing the program took it for)
                    const std::string call = in_headers(nm->sym->name) ? by_address(nm->sym->name, a) : outside(nm->sym->name) + nm->sym->name + "(" + a + ")";
                    const TypeP rt = e->type;
                    if (rt && (is_ptr(rt) || is_fnptr(rt) || is_prim(rt) || is_scalar_class(rt)) && e != statement_call_) {
                        prec = kPostfix;
                        return mk_cast(type_text(rt), call);
                    }
                    return call;
                }
                if (in_headers(nm->sym->name)) {   // (the program's own copy of a function the headers declare: WB32's vsprintf)
                    const std::string call = by_address(nm->sym->name, a);
                    if (e == statement_call_ || !e->type || !(is_ptr(e->type) || is_prim(e->type) || is_scalar_class(e->type))) return call;
                    prec = kPostfix;
                    return mk_cast(type_text(e->type), call);
                }
                return nm->sym->name + "(" + a + ")";
            }
            {   // (a call through the address a variable holds: `(*p)()` is p(): a function of any arguments unless the pointer says what it is)
                Node* fx = c->target;
                if (const auto* u = ir::get<ir::Unary>(fx); u != nullptr && u->op == "*" && !u->postfix) fx = u->x;
                const TypeP held = type_of(fx);
                bool known = held && (is_fnptr(held) || (is_ptr(held) && std::get<ir::PtrType>(held->body).to && std::holds_alternative<ir::FnType>(std::get<ir::PtrType>(held->body).to->body)));
                if (known) {   // (one that declares fewer arguments than the call gives is called as a function of any)
                    const ir::FnType* ft = nullptr;
                    if (const auto* fp = std::get_if<ir::FnPtrType>(&held->body)) ft = fp->fn ? std::get_if<ir::FnType>(&fp->fn->body) : nullptr;
                    else ft = std::get_if<ir::FnType>(&std::get<ir::PtrType>(held->body).to->body);
                    if (ft != nullptr && !ft->variadic && c->args.size() > ft->params.size()) known = false;
                }
                if (!known && !c_mode_) return "(" + mk_cast(result_word() + " (*)(...)", expr(fx)) + ")(" + a + ")";
                if (!known) return "((uint64_t (*)())(" + expr(fx) + "))(" + a + ")";
            }
            return expr(c->target, kPostfix) + "(" + a + ")";
        }
        const std::string name = strip_std(c->sym->name);
        if (std::find(c->sym->flags.begin(), c->sym->flags.end(), "cpp-template") != c->sym->flags.end()) {   // the library's own: the text, its $n the arguments
            std::string out;
            for (std::size_t k = 0; k < name.size(); ++k) {
                if (name[k] == '$' && k + 1 < name.size() && name[k + 1] >= '0' && name[k + 1] <= '9') {
                    const std::size_t index = static_cast<std::size_t>(name[k + 1] - '0');
                    out += index < c->args.size() ? expr(c->args[index], kUnary) : std::string("0");
                    ++k;
                } else {
                    out.push_back(name[k]);
                }
            }
            prec = kPrimary;
            return out;
        }
        if (name == "cb_vcall" && c_mode_) {   // (a call through the object's table, as C says it; on a 32-bit program the object goes in a register C cannot name)
            if (c->args.size() < 2) decline("a virtual call without its slot");
            const bool thiscall = word_ != "uint64_t";   // (32-bit: the object goes in ecx, which a fastcall of a dummy second word does)
            const std::string result = c->typeargs.empty() ? "void" : (std::holds_alternative<TypeP>(c->typeargs[0]) ? type_text(std::get<TypeP>(c->typeargs[0])) : "void");
            std::string rest;
            for (std::size_t i = 2; i < c->args.size(); ++i) rest += ", " + expr(c->args[i], kAssign + 1);
            const std::string object = expr(c->args[0], kAssign + 1);
            return "((" + result + (thiscall ? " (__fastcall *)())" : " (*)())") + "((*(void ***)(" + object + "))[" + expr(c->args[1]) + "]))(" + object + (thiscall ? ", 0" : "") + rest + ")";
        }
        if (name == "cb_vcall") {
            std::string targs = c->typeargs.empty() ? "void" : (std::holds_alternative<TypeP>(c->typeargs[0]) ? type_text(std::get<TypeP>(c->typeargs[0])) : "void");
            if (const auto slot = old() ? slot_of(*c) : std::nullopt) {   // (the slot of a class with that many virtual functions, called as the original called it)
                std::string given;
                for (std::size_t i = 2; i < c->args.size(); ++i) given += (i > 2 ? ", " : "") + ("(unsigned int)(" + expr(c->args[i], kAssign + 1) + ")");
                const std::string call = std::format("((cb_slot_{}_{} *)({}))->call({})", slot->first, slot->second, expr(c->args[0], kAssign + 1), given);
                return targs == "void" ? call : mk_cast(targs, call);
            }
            if (old()) return targs == "void" ? "cb_vcall(" + a + ")" : mk_cast(targs, "cb_vcall(" + a + ")");
            return "cb_vcall<" + targs + ">(" + a + ")";
        }
        if ((name == "memcpy" || name == "memmove" || name == "memset") && !c->args.empty()) {   // (the places are numbers or pointers of any type: cb_ptr takes either)
            std::string adapted;
            for (std::size_t i = 0; i < c->args.size(); ++i)
                adapted += (i ? ", " : "") + (i == 0 || (i == 1 && name != "memset") ? (c_mode_ ? expr(c->args[i], kAssign + 1) : "cb_ptr(" + expr(c->args[i]) + ")") : expr(c->args[i], kAssign + 1));
            prec = kPostfix;
            return name + "(" + adapted + ")";
        }
        const std::string qualified = c->form == ir::CallForm::Direct && c->sym->owner ? "::" + *c->sym->owner + "::" + name : name;
        if (c->target != nullptr && !c_mode_) {   // (a member's arguments as its declaration takes them)
            std::string of = c->sym->owner.value_or("");
            if (of.empty()) {
                const auto* u = ir::get<ir::Unary>(c->target);
                of = class_pointed_to(type_of(u != nullptr && u->op == "*" ? u->x : c->target));
            }
            if (const auto* md = of.empty() ? nullptr : declared_method(of, name, c->args.size())) {
                std::string typed;
                for (std::size_t i = 0; i < c->args.size(); ++i) {
                    const auto* pp = ir::get<ir::Param>(md->params[i]);
                    typed += (i ? ", " : "") + coerced(c->args[i], pp != nullptr ? pp->type : TypeP(), kAssign + 1);
                }
                a = typed;
            } else if (const auto* more = of.empty() ? nullptr : declared_method(of, name, kAnyArity); more != nullptr && more->params.size() > c->args.size()) {
                // (the program called it with fewer than its family declares -- the function it reaches reads none of the rest: each the type's nothing)
                std::string typed;
                for (std::size_t i = 0; i < more->params.size(); ++i) {
                    const auto* pp = ir::get<ir::Param>(more->params[i]);
                    typed += (i ? ", " : "") + (i < c->args.size() ? coerced(c->args[i], pp != nullptr ? pp->type : TypeP(), kAssign + 1) : std::string(old() ? "0 /* not given */" : "{} /* not given */"));
                }
                a = typed;
            }
        }
        if (c->target != nullptr) {
            if (ir::is<ir::This>(c->target)) return qualified + "(" + a + ")";
            const auto* u = ir::get<ir::Unary>(c->target);
            if (u != nullptr && u->op == "*") return expr(u->x, kPostfix) + "->" + qualified + "(" + a + ")";
            return expr(c->target, kPostfix) + "->" + qualified + "(" + a + ")";
        }
        return name + "(" + a + ")";
    }
    if (const auto* n = ir::get<ir::New>(e)) {
        prec = kUnary;
        const std::string cls = n->sym && n->sym->owner ? "::" + *n->sym->owner : std::string("void");
        const std::string a = n->sym && n->sym->owner && !c_mode_ ? ctor_args(*n->sym->owner, n->args) : args_text(n->args);
        if (n->sym && std::find(n->sym->flags.begin(), n->sym->flags.end(), "value") != n->sym->flags.end()) {   // (an object with no name: `Name(1)`)
            prec = kPostfix;
            return *n->sym->owner + "(" + a + ")";
        }
        // (Microsoft's compilers of the time let a constructor be called on a place, and `new (place)` tests the place for null there)
        if (n->outer != nullptr && old() && n->sym && n->sym->owner && n->sym->owner->find("::") == std::string::npos) {
            const std::string& own = *n->sym->owner;
            Node* place = n->outer;
            while (const auto* cs = ir::get<ir::Cast>(place)) place = cs->x;
            const std::string call = "((" + own + " *)(" + expr(place) + "))->" + own + "::" + own + "(" + a + ")";
            if (statement_call_ == e) return call;
            prec = kUnary;
            return "&" + call;
        }
        if (n->outer != nullptr) return "new (" + expr(n->outer) + ") " + cls + (a.empty() ? "" : "(" + a + ")");
        return "new " + cls + (a.empty() ? "" : "(" + a + ")");
    }
    if (const auto* s = ir::get<ir::SizeOf>(e)) {
        prec = kUnary;
        return "sizeof(" + type_text(s->of) + ")";
    }
    if (const auto* t = ir::get<ir::AddressOf>(e)) {
        prec = kUnary;
        return "&" + (t->sym ? t->sym->name : std::string("_"));
    }
    {   // (and the statement being written: its text so far)
        const std::size_t end = out_.size() > 0 && out_.back() == '\n' ? out_.size() - 1 : out_.size(), nl = out_.rfind('\n', end == 0 ? 0 : end - 1), from = nl == std::string::npos ? 0 : nl + 1;
        decline(std::string("expression ") + std::string(ir::kind_name(*e)) + " in a " + stmt_kind_ + " after `" + out_.substr(from).substr(0, 100) + "`");
    }
}

// The engine's own helpers for what a processor does that C does not say (LOCK, the carry of an add, the bytes of a wider value), and the externals.
void Writer::write_helpers() {
    std::set<std::string> names;
    for (Node* root : functions_)
        for (Node* x : ir::walk(root))
            if (const auto* call = ir::get<ir::Call>(x)) {
                const auto* t = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
                if (t != nullptr && t->sym) names.insert(t->sym->name);
            }
    for (Node* root : classes_)
        for (Node* x : ir::walk(root))
            if (const auto* call = ir::get<ir::Call>(x)) {
                const auto* t = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
                if (t != nullptr && t->sym) names.insert(t->sym->name);
            }
    bool any = false;
    const auto emit = [&](const std::string& text) { line(text); any = true; };
    bool bits = false;   // (a cast that reads the bytes of a float as a number, or a number's as a float)
    for (const auto* roots : {&functions_, &classes_})
        for (Node* root : *roots)
            for (Node* x : ir::walk(root))
                if (const auto* cs = ir::get<ir::Cast>(x); cs != nullptr && cs->conv && *cs->conv == ir::ConvKind::Bitcast) bits = true;
    if (bits && old()) emit("template <class To, class From> inline To cb_bits(To *, const From &from) { To to; memset(&to, 0, sizeof(To)); memcpy(&to, &from, sizeof(To) < sizeof(From) ? sizeof(To) : sizeof(From)); return to; }");
    else if (bits) emit("template <class To, class From> inline To cb_bits(const From& from) { To to{}; std::memcpy(&to, &from, sizeof(To) < sizeof(From) ? sizeof(To) : sizeof(From)); return to; }");
    if (names.contains("LOCK")) emit("inline void LOCK() {}");
    if (names.contains("UNLOCK")) emit("inline void UNLOCK() {}");
    if (names.contains("NAN")) {
        emit("#undef NAN");
        emit("template <class T> inline bool NAN(T x) { return x != x; }");
    }
    if (names.contains("ROUND") && old())   // (to the nearest, a half to the even one, as the processor does)
        emit("template <class T> inline T ROUND(T x) { double r = floor((double)x + 0.5); if (r - (double)x == 0.5 && fmod(r, 2.0) != 0.0) r -= 1.0; return (T)r; }");
    else if (names.contains("ROUND")) emit("template <class T> inline T ROUND(T x) { return std::round(x); }");
    if (names.contains("ABS")) emit("template <class T> inline T ABS(T x) { return x < 0 ? -x : x; }");
    if (names.contains("POPCOUNT")) emit("template <class T> inline int POPCOUNT(T x) { int n = 0; for (std::uint64_t v = static_cast<std::uint64_t>(x); v != 0; v &= v - 1) ++n; return n; }");
    for (const std::string& n : names) {
        std::string kind;
        int ha = 0, hb = 0;
        if (!c_mode_ && helper_sizes(n, kind, ha, hb) && (kind == "CONCAT" ? ha + hb > 8 : (ha > 8 || hb > 8))) {   // (a value of more than 8 bytes: its bytes)
            const std::string big = "cb_bytes<" + std::to_string(kind == "CONCAT" ? ha + hb : hb) + ">";
            if (kind == "SUB" && hb <= 8) emit("template <class T> inline std::uint64_t " + n + "(const T& x, unsigned offset) { std::uint64_t r = 0; std::memcpy(&r, reinterpret_cast<const unsigned char*>(&x) + offset, " + std::to_string(hb) + "); return r; }");
            else if (kind == "SUB") emit("template <class T> inline " + big + " " + n + "(const T& x, unsigned offset) { " + big + " r; std::memcpy(r.b, reinterpret_cast<const unsigned char*>(&x) + offset, " + std::to_string(hb) + "); return r; }");
            else if (kind == "ZEXT") emit("template <class T> inline " + big + " " + n + "(const T& x) { " + big + " r; std::memset(r.b, 0, " + std::to_string(hb) + "); std::memcpy(r.b, &x, sizeof(T) < " + std::to_string(ha) + " ? sizeof(T) : " + std::to_string(ha) + "); return r; }");
            else if (kind == "SEXT") emit("template <class T> inline " + big + " " + n + "(const T& x) { " + big + " r; std::memcpy(r.b, &x, sizeof(T) < " + std::to_string(ha) + " ? sizeof(T) : " + std::to_string(ha) + "); const bool negative = (reinterpret_cast<const unsigned char*>(&x)[(sizeof(T) < " + std::to_string(ha) + " ? sizeof(T) : " + std::to_string(ha) + ") - 1] & 0x80) != 0; std::memset(r.b + " + std::to_string(ha) + ", negative ? 0xff : 0, " + std::to_string(hb - ha) + "); return r; }");
            else emit("template <class H, class L> inline " + big + " " + n + "(const H& high, const L& low) { " + big + " r; std::memset(r.b, 0, sizeof(r.b)); std::memcpy(r.b, &low, sizeof(L) < " + std::to_string(hb) + " ? sizeof(L) : " + std::to_string(hb) + "); std::memcpy(r.b + " + std::to_string(hb) + ", &high, sizeof(H) < " + std::to_string(ha) + " ? sizeof(H) : " + std::to_string(ha) + "); return r; }");
            continue;
        }
        for (const std::string_view stem : {std::string_view("CARRY"), std::string_view("SCARRY"), std::string_view("SBORROW")}) {
            if (n.size() != stem.size() + 1 || !n.starts_with(stem) || (n.back() != '1' && n.back() != '2' && n.back() != '4' && n.back() != '8')) continue;
            const int bytes = n.back() - '0';
            const std::string u = "std::uint" + std::to_string(8 * bytes) + "_t", i = "std::int" + std::to_string(8 * bytes) + "_t";
            if (stem == "CARRY") emit("template <class A, class B> inline bool " + n + "(A a, B b) { return static_cast<" + u + ">(static_cast<" + u + ">(a) + static_cast<" + u + ">(b)) < static_cast<" + u + ">(a); }");
            else if (stem == "SCARRY") emit("template <class A, class B> inline bool " + n + "(A a, B b) { const " + i + " x = static_cast<" + i + ">(a), y = static_cast<" + i + ">(b); const " + i + " r = static_cast<" + i + ">(static_cast<" + u + ">(x) + static_cast<" + u + ">(y)); return ((x ^ r) & (y ^ r)) < 0; }");
            else emit("template <class A, class B> inline bool " + n + "(A a, B b) { const " + i + " x = static_cast<" + i + ">(a), y = static_cast<" + i + ">(b); const " + i + " r = static_cast<" + i + ">(static_cast<" + u + ">(x) - static_cast<" + u + ">(y)); return ((x ^ y) & (x ^ r)) < 0; }");
        }
        if (n.starts_with("SUB") || n.starts_with("ZEXT") || n.starts_with("SEXT")) {   // SUBnm: m bytes of an n-byte value from a byte; ZEXTnm: an n-byte value as an m-byte one
            const std::string rest = n.substr(n.starts_with("SUB") ? 3 : 4);
            int from = 0, to = 0;
            for (const int cand : {64, 32, 16, 10, 8, 4, 2, 1}) {
                const std::string head = std::to_string(cand);
                if (!rest.starts_with(head) || rest.size() == head.size() || rest.find_first_not_of("0123456789") != std::string::npos) continue;
                const int other = std::atoi(rest.c_str() + head.size());
                if ((other >= 1 && other <= 8) || other == 10 || other == 16 || other == 32 || other == 64) {
                    from = cand;
                    to = other;
                    break;
                }
            }
            if (n.starts_with("ZEXT") && from >= 1 && from <= 8 && (to == 16 || to == 32))   // (a number as a processor register's bytes: the rest zero)
                emit("template <class T> inline cb_bytes<" + std::to_string(to) + "> " + n + "(T x) { return cb_bytes<" + std::to_string(to) + ">(static_cast<std::uint64_t>(x) & " + (from >= 8 ? std::string("~0ull") : std::to_string((1ull << (8 * from)) - 1) + "ull") + "); }");
            if (n.starts_with("SUB") && to >= 1 && to <= 8)
                emit("template <class T> inline std::uint64_t " + n + "(const T& x, " + (old() ? "int" : "unsigned") + " offset) { std::uint64_t r = 0; std::memcpy(&r, reinterpret_cast<const unsigned char*>(&x) + offset, " + std::to_string(to) + "); return r; }");
            if (!n.starts_with("SUB") && from >= 1 && from <= 8 && to <= 8) {
                const std::string u = "std::uint" + std::to_string(8 * from) + "_t", i2 = "std::int" + std::to_string(8 * from) + "_t";
                if (n.starts_with("ZEXT")) emit("template <class T> inline std::uint64_t " + n + "(T x) { return static_cast<std::uint64_t>(static_cast<" + u + ">(static_cast<std::uint64_t>(x))); }");
                else emit("template <class T> inline std::int64_t " + n + "(T x) { return static_cast<std::int64_t>(static_cast<" + i2 + ">(static_cast<std::uint64_t>(x))); }");
            }
        }
    }
    if (!extern_functions_.empty() || !extern_variables_.empty()) {
        emit("// what the program names that is not in it: the library's functions (an import is called by its name) and the registers the engine kept as variables");
        if (!old()) emit("namespace cbx {");
        for (const std::string& f : extern_functions_) {
            if (pseudo_.contains(f)) continue;   // (no such function: a function that calls it is kept as the decompiler's C)
            if (f == "_CxxThrowException" && old()) {   // (the compiler has it declared)
                emit("extern \"C\" void __stdcall _CxxThrowException(void *, const struct _s__ThrowInfo *);");
                continue;
            }
            if (in_headers(f)) continue;
            if (stdcall_.contains(f)) {   // (a 32-bit import: the bytes of its arguments are in its name)
                std::string ps;
                for (std::size_t i = 0; i < extern_arity_[f]; ++i) ps += (i ? ", " : "") + std::string("std::uint32_t");
                emit("extern " + std::string(1, '"') + "C" + std::string(1, '"') + (old() && direct_.contains(f) ? " __declspec(dllimport)" : "") + " std::uint32_t __stdcall " + f + "(" + ps + ");");
            } else {
                emit("extern " + std::string(1, '"') + "C" + std::string(1, '"') + " std::uint64_t " + f + "(...);");
            }
        }
        for (const std::string& v : extern_variables_)
            emit(c_unit_ ? "extern " + std::string(1, '"') + "C" + std::string(1, '"') + " std::uint64_t " + v + ";" : (old() ? "static" : "inline") + std::string(" std::uint64_t ") + v + " = 0;");
        if (!old()) emit("}");
    }
    if (any || !extern_functions_.empty() || !extern_variables_.empty()) blank();
}

// ---------------------------------------------------------------------------------------------------------------- the companion C unit

// The structures the code names, as C declares them.
void Writer::write_c_records() {
    if (records_.empty()) return;
    for (const auto& [name, r] : records_) line(std::format("typedef struct {} {};", name, name));
    line("#pragma pack(push, 1)");
    for (const auto& [name, r] : records_) {
        line(std::format("struct {} {{", name));
        ++depth_;
        std::uint64_t at = 0;
        for (const ir::RecordField& f : r->fields) {
            if (f.offset > at) line(std::format("uint8_t _pad_{:x}[{}];", at, f.offset - at));
            line(decl(f.type, f.name) + ";");
            std::uint64_t size = 8;
            if (const auto* c = f.type ? std::get_if<ir::ClassType>(&f.type->body) : nullptr) {
                if (!c->name.empty() && c->name.back() >= '1' && c->name.back() <= '8') size = static_cast<std::uint64_t>(c->name.back() - '0');
                if (c->name == "float10") size = 10;
            } else if (const auto* pr = f.type ? std::get_if<ir::PrimType>(&f.type->body) : nullptr) {
                switch (pr->prim) {
                    case ir::Prim::Bool: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: size = 1; break;
                    case ir::Prim::I16: case ir::Prim::U16: size = 2; break;
                    case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: size = 4; break;
                    default: size = 8;
                }
            } else if (f.type && std::holds_alternative<ir::ArrayType>(f.type->body)) {
                size = 0;
            }
            at = f.offset + size;
        }
        if (r->size > at) line(std::format("uint8_t _pad_{:x}[{}];", at, r->size - at));
        --depth_;
        line("};");
    }
    line("#pragma pack(pop)");
    blank();
}

// The engine's helpers, as C has them.
void Writer::write_c_helpers() {
    std::set<std::string> names;
    for (Node* root : functions_)
        for (Node* x : ir::walk(root))
            if (const auto* call = ir::get<ir::Call>(x)) {
                const auto* t = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
                if (t != nullptr && t->sym) names.insert(t->sym->name);
            }
    line("static uint64_t get_part_(const void *p, int from, int bytes) { uint64_t r = 0; memcpy(&r, (const char *)p + from, bytes < 8 ? bytes : 8); return r; }");
    line("#define PUT_PART(x, from, bytes, v) do { uint64_t put_ = (uint64_t)(v); memcpy((char *)&(x) + (from), &put_, (bytes)); } while (0)");
    for (const std::string& n : names) {
        if (n == "LOCK" || n == "UNLOCK") line("static void " + n + "(void) {}");
        else if (n == "NAN") { line("#undef NAN"); line("static int NAN(double x) { return x != x; }"); }
        else if (n == "ROUND") line("static double ROUND(double x) { return (double)(long long)(x + (x < 0 ? -0.5 : 0.5)); }");
        else if (n == "ABS") line("static double ABS(double x) { return x < 0 ? -x : x; }");
        else if (n == "POPCOUNT") line("static int POPCOUNT(uint64_t x) { int n = 0; for (; x != 0; x &= x - 1) ++n; return n; }");
        else if (n.starts_with("CONCAT") && n.size() == 8 && n[6] >= '1' && n[6] <= '7' && n[7] >= '1' && n[7] <= '7') {
            const int low = n[7] - '0';
            line("static uint64_t " + n + "(uint64_t high, uint64_t low) { return (high << " + std::to_string(8 * low) + ") | (low & " + std::to_string((1ull << (8 * low)) - 1) + "ull); }");
        } else if ((n.starts_with("CARRY") || n.starts_with("SCARRY") || n.starts_with("SBORROW")) && (n.back() == '1' || n.back() == '2' || n.back() == '4' || n.back() == '8')) {
            const int bytes = n.back() - '0';
            const std::string u = "uint" + std::to_string(8 * bytes) + "_t", i2 = "int" + std::to_string(8 * bytes) + "_t";
            if (n.starts_with("CARRY")) line("static int " + n + "(uint64_t a, uint64_t b) { return (" + u + ")((" + u + ")a + (" + u + ")b) < (" + u + ")a; }");
            else if (n.starts_with("SCARRY")) line("static int " + n + "(uint64_t a, uint64_t b) { " + i2 + " x = (" + i2 + ")a, y = (" + i2 + ")b, r = (" + i2 + ")((" + u + ")x + (" + u + ")y); return ((x ^ r) & (y ^ r)) < 0; }");
            else line("static int " + n + "(uint64_t a, uint64_t b) { " + i2 + " x = (" + i2 + ")a, y = (" + i2 + ")b, r = (" + i2 + ")((" + u + ")x - (" + u + ")y); return ((x ^ y) & (x ^ r)) < 0; }");
        } else if (n.starts_with("SUB") || n.starts_with("ZEXT") || n.starts_with("SEXT")) {
            const std::string rest = n.substr(n.starts_with("SUB") ? 3 : 4);
            int from = 0, to = 0;
            for (const int cand : {64, 32, 16, 10, 8, 4, 2, 1}) {
                const std::string head = std::to_string(cand);
                if (!rest.starts_with(head) || rest.size() == head.size() || rest.find_first_not_of("0123456789") != std::string::npos) continue;
                const int other = std::atoi(rest.c_str() + head.size());
                if ((other >= 1 && other <= 8) || other == 10 || other == 16 || other == 32 || other == 64) {
                    from = cand;
                    to = other;
                    break;
                }
            }
            if (n.starts_with("SUB") && from >= 1 && from <= 8 && to >= 1 && to <= 8)
                line("static uint64_t " + n + "(uint64_t x, unsigned offset) { return (x >> (8 * offset)) & " + (to >= 8 ? std::string("~0ull") : std::to_string((1ull << (8 * to)) - 1) + "ull") + "; }");
            else if (n.starts_with("ZEXT") && from >= 1 && from <= 8 && to <= 8)
                line("static uint64_t " + n + "(uint64_t x) { return x & " + (from >= 8 ? std::string("~0ull") : std::to_string((1ull << (8 * from)) - 1) + "ull") + "; }");
            else if (n.starts_with("SEXT") && from >= 1 && from <= 8 && to <= 8)
                line("static int64_t " + n + "(uint64_t x) { return (int64_t)(int" + std::to_string(8 * from) + "_t)x; }");
        }
    }
    blank();
}

// What links: the functions kept as the decompiler's text and the processor's instructions, and every function of the libraries the program carries that the unit does not hold,
// resolve to a function that says so if one of them is ever reached (/ALTERNATENAME applies only to a symbol nothing defines).
void Writer::write_link_aliases() {
    if (old()) return;   // (no linker of the time resolves one name to another)
    std::set<std::string> runtime_;   // (the runtime's and the start-up code's own functions the program's code calls: the unit holds none of them)
    for (const std::string& n : extern_functions_)   // (what the linker finds in the libraries it is given stays what it finds; the rest -- library code the program carries and the unit does not hold -- resolves to the function)
        if (!stdcall_.contains(n) && !pseudo_.contains(n)) runtime_.insert(n);
    if (!raw_.empty() || !pseudo_.empty() || !runtime_.empty()) {   // (a program is linked whole: a function not built yet, and a processor instruction, resolve to a function that says so if it is ever reached)
        const std::string prefix = word_ == "uint32_t" || word_ == "std::uint32_t" ? "_" : "";
        line("// functions kept as the decompiler's C (not built until CB_RAW_C) and the processor's instructions: resolved to a function that says so, if one is reached");
        line("#include <cstdio>");
        line("extern " + std::string(1, '"') + "C" + std::string(1, '"') + " void cb_raw_missing() { std::fputs(" + std::string(1, '"') + "a function kept as the decompiler's C was called" + std::string(1, '"') + ", stderr); std::abort(); }");
        line("#if defined(_MSC_VER)");
        for (const std::string& n : raw_) line("#pragma comment(linker, " + std::string(1, '"') + "/ALTERNATENAME:" + prefix + n + "=" + prefix + "cb_raw_missing" + std::string(1, '"') + ")");
        for (const std::string& n : runtime_) line("#pragma comment(linker, " + std::string(1, '"') + "/ALTERNATENAME:" + prefix + n + "=" + prefix + "cb_raw_missing" + std::string(1, '"') + ")");
        for (const std::string& n : pseudo_) line("#pragma comment(linker, " + std::string(1, '"') + "/ALTERNATENAME:" + prefix + n + "=" + prefix + "cb_raw_missing" + std::string(1, '"') + ")");
        line("#endif");
    }
}

// The companion: every function the C++ leaves to it, written from the same tree as C (and, where C does not take the tree either, as the engine's own text).
// It shares the C++ unit's globals and externals, and declares every free function of the program.
void Writer::write_c_unit() {
    std::string cpp = std::move(out_);
    const int depth = depth_;
    const std::vector<Span> cpp_spans = std::move(spans_);
    out_.clear();
    depth_ = 0;
    counted_to_ = counted_lines_ = 0;
    c_mode_ = true;
    word_ = word_ == "std::uint32_t" ? "uint32_t" : "uint64_t";
    line("/* The companion of the C++ program: the functions that did not become C++, written as C from the same tree; the C++ calls them and they call it. */");
    // (no header: the headers of the library declare names the program's externals would clash with; what the code uses is declared here)
    line("typedef signed char int8_t;");
    line("typedef unsigned char uint8_t;");
    line("typedef short int16_t;");
    line("typedef unsigned short uint16_t;");
    line("typedef int int32_t;");
    line("typedef unsigned int uint32_t;");
    line("typedef long long int64_t;");
    line("typedef unsigned long long uint64_t;");
    line(word_ == "uint32_t" ? "typedef unsigned int uintptr_t, size_t;" : "typedef unsigned long long uintptr_t, size_t;");
    line("typedef unsigned char bool;");
    line("#define true 1");
    line("#define false 0");
    line("void *memcpy(void *, const void *, size_t);");
    line("void *memmove(void *, const void *, size_t);");
    line("void *memset(void *, int, size_t);");
    line("int memcmp(const void *, const void *, size_t);");
    line("size_t strlen(const char *);");
    line("int printf(const char *, ...);");
    line("int puts(const char *);");
    line("void abort(void);");
    line("void exit(int);");
    line("void *malloc(size_t);");
    line("void free(void *);");
    line("__declspec(noreturn) void __stdcall _CxxThrowException(void *, void *);");   // (what a throw is, in C)
    for (const char* f : {"double sin(double);", "double cos(double);", "double tan(double);", "double atan2(double, double);", "double pow(double, double);", "double ldexp(double, int);"}) line(f);   // (the x87 operations that are the library's functions)
    blank();
    write_c_records();
    for (Node* n : globals_) write_global(n);
    blank();
    for (Node* n : functions_) write_prototype(n);
    blank();
    if (!extern_functions_.empty() || !extern_variables_.empty()) {
        for (const std::string& f : extern_functions_) {
            bool intrinsic = false;   // (the compiler's own: declared by itself)
            for (const char* stem : {"__report", "__fastfail", "__debugbreak", "_Return", "__read", "__write", "_Interlocked", "__cpuid", "_mm_", "__ud2", "__nop", "_byteswap", "_rotl", "_rotr", "__shift", "__mul", "__emul", "_BitScan", "__popcnt", "__lzcnt", "_bittest", "_addcarry", "_subborrow", "__halt", "__int2c", "__security_check_cookie"})
                intrinsic = intrinsic || f.starts_with(stem);
            if (intrinsic || pseudo_.contains(f) || f == "_CxxThrowException") continue;   // (the throw's call is declared above)
            if (stdcall_.contains(f)) {
                std::string ps;
                for (std::size_t i = 0; i < extern_arity_[f]; ++i) ps += (i ? ", " : "") + std::string("uint32_t");
                line("uint32_t __stdcall " + f + "(" + ps + ");");
            } else {
                line("uint64_t " + f + "();");
            }
        }
        for (const std::string& v : extern_variables_) line("uint64_t " + v + " = 0;");
        blank();
    }
    write_c_helpers();
    // the first body: what comes before it is the header (the parts of a big program are compiled with it)
    for (Node* n : functions_) {
        const auto& m = *ir::get<ir::MethodDecl>(n);
        const std::string name = m.name.value_or("");
        if (!moved_.contains(name) || raw_.contains(name)) continue;
        where_ = name;
        const std::size_t first = line_now();
        if (write_function_body(n, true)) {
            c_spans_.push_back({name, first, line_now() - 1});
            in_c_.push_back(name);
            blank();
        } else {
            raw_.insert(name);   // (C does not take it either)
        }
    }
    for (Node* n : functions_) {
        const auto& m = *ir::get<ir::MethodDecl>(n);
        const std::string name = m.name.value_or("");
        if (!raw_.contains(name)) continue;
        as_text_.push_back(name);
        line("#ifdef CB_RAW_C   /* the decompiler's own C of " + name + ": not yet written as C (see the declined list); built when CB_RAW_C is defined */");
        std::string text = m.text.value_or("/* no text */");
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        out_ += text;
        if (text.empty() || text.back() != '\n') out_ += "\n";
        line("#endif");
        blank();
    }
    c_text_ = std::move(out_);
    out_ = std::move(cpp);

    depth_ = depth;
    c_mode_ = false;
    spans_ = cpp_spans;
    counted_to_ = counted_lines_ = 0;
}

// The engine's joins of two pieces of a value (CONCAT44(high, low): the high piece's bytes, then the low's).
void Writer::write_joins() {
    std::set<std::string> joins;
    const auto collect = [&](Node* root) {
        for (Node* x : ir::walk(root))
            if (const auto* call = ir::get<ir::Call>(x)) {
                const auto* t = call->target != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
                const std::string name = call->sym ? call->sym->name : (t != nullptr && t->sym ? t->sym->name : std::string());
                if (name.size() == 8 && name.starts_with("CONCAT") && name[6] >= '1' && name[6] <= '7' && name[7] >= '1' && name[7] <= '7') joins.insert(name);
            }
    };
    for (Node* n : functions_) collect(n);
    for (Node* n : classes_) collect(n);
    for (const std::string& name : joins) {
        const int low = name[7] - '0';
        line("inline std::uint64_t " + name + "(std::uint64_t high, std::uint64_t low = 0) { return (high << " + std::to_string(8 * low) + ") | (low & " + (low >= 8 ? std::string("~0ull") : std::to_string((1ull << (8 * low)) - 1) + "ull") + "); }");
    }
    if (!joins.empty()) blank();
}

// What the expressions are written with: conversions, and bytes of a value.
void Writer::write_support() {
    line("// a number from a pointer or from a number: the cast that fits the operand (reinterpret_cast refuses a number from a number)");
    line("template <class To, class From> To cb_cast(From value) {");
    line("    if constexpr (std::is_same_v<From, std::nullptr_t>) { (void)value; return To{}; }   // (the engine's null where a number is: its zero)");
    line("    else if constexpr (std::is_class_v<To> && !std::is_convertible_v<From, To>) { To r{}; std::memcpy(&r, &value, sizeof(To) < sizeof(From) ? sizeof(To) : sizeof(From)); return r; }   // (a structure the program kept a number as: its bytes)");
    line("    else if constexpr (std::is_class_v<From> && std::is_arithmetic_v<To>) { To r{}; std::memcpy(&r, &value, sizeof(To) < sizeof(From) ? sizeof(To) : sizeof(From)); return r; }   // (a number the program kept in a structure: its bytes)");
    line("    else if constexpr ((std::is_pointer_v<From> && std::is_floating_point_v<To>) || (std::is_floating_point_v<From> && std::is_pointer_v<To>)) return (To)(std::uintptr_t)(value);   // (the number the engine's word for it says: through the integer)");
    line("    else if constexpr (std::is_pointer_v<From> || std::is_pointer_v<To>) return (To)(value);");
    line("    else return static_cast<To>(value);");
    line("}");
    blank();
    write_joins();
    line("// bytes of a value (the engine's x._1_7_): `bytes` bytes of it from byte `from`");
    line("template <class T> std::uint64_t cb_part(T value, unsigned from, unsigned bytes) {");
    line("    if constexpr (std::is_pointer_v<T> || std::is_integral_v<T> || std::is_enum_v<T>) {");
    line("        std::uint64_t whole;");
    line("        if constexpr (std::is_pointer_v<T>) whole = reinterpret_cast<std::uintptr_t>(value); else whole = static_cast<std::uint64_t>(value);");
    line("        return (whole >> (8 * from)) & (bytes >= 8 ? ~0ull : ((1ull << (8 * bytes)) - 1));");
    line("    } else {   // (a floating-point number or a structure: its bytes)");
    line("        std::uint64_t r = 0;");
    line("        if (from < sizeof(T)) std::memcpy(&r, reinterpret_cast<const unsigned char*>(&value) + from, (bytes < 8 ? bytes : 8) < sizeof(T) - from ? (bytes < 8 ? bytes : 8) : sizeof(T) - from);");
    line("        return r;");
    line("    }");
    line("}");
    blank();
    line("// a store into bytes of a variable (the engine's x._0_1_ = v)");
    line("template <class T, class V> void cb_put(T& target, unsigned from, unsigned bytes, V value) {");
    line("    std::uint64_t piece = 0;");
    line("    if constexpr (std::is_pointer_v<V>) piece = reinterpret_cast<std::uintptr_t>(value);");
    line("    else if constexpr (std::is_integral_v<V> || std::is_enum_v<V>) piece = static_cast<std::uint64_t>(value);");
    line("    else std::memcpy(&piece, &value, sizeof(V) < 8 ? sizeof(V) : 8);   // (a floating-point number's bytes)");
    line("    if constexpr (std::is_pointer_v<T> || std::is_integral_v<T> || std::is_enum_v<T>) {");
    line("        std::uint64_t whole;");
    line("        if constexpr (std::is_pointer_v<T>) whole = reinterpret_cast<std::uintptr_t>(target); else whole = static_cast<std::uint64_t>(target);");
    line("        const std::uint64_t mask = (bytes >= 8 ? ~0ull : ((1ull << (8 * bytes)) - 1)) << (8 * from);");
    line("        whole = (whole & ~mask) | ((piece << (8 * from)) & mask);");
    line("        if constexpr (std::is_pointer_v<T>) target = reinterpret_cast<T>(static_cast<std::uintptr_t>(whole)); else target = static_cast<T>(whole);");
    line("    } else {   // (a floating-point number or a structure: its bytes)");
    line("        if (from < sizeof(T)) std::memcpy(reinterpret_cast<unsigned char*>(&target) + from, &piece, (bytes < 8 ? bytes : 8) < sizeof(T) - from ? (bytes < 8 ? bytes : 8) : sizeof(T) - from);");
    line("    }");
    line("}");
    blank();
    line("// a pointer as the number it is, for a comparison with a number");
    line("template <class T> auto cb_num(T value) { if constexpr (std::is_pointer_v<T>) return reinterpret_cast<std::uintptr_t>(value); else if constexpr (std::is_same_v<T, std::nullptr_t>) return std::uintptr_t{0}; else return value; }");
    blank();
    line("// an address given as a number or as a pointer of any type, for the library's functions of memory");
    line("struct cb_address {");
    line("    const void* where;");
    line("    template <class T> operator T*() const { return const_cast<T*>(static_cast<const T*>(where)); }");
    line("};");
    line("inline cb_address cb_ptr(std::uint64_t number) { return {reinterpret_cast<const void*>(static_cast<std::uintptr_t>(number))}; }");
    line("inline cb_address cb_ptr(const void* pointer) { return {pointer}; }");
    blank();
}

// The same in the C++ before 1998: a template's arguments come from the call's alone, and no type can be asked what it is.
void Writer::write_support_before_1998() {
    write_joins();
    line("// the value converted to what the place is");
    line("template <class T, class V> inline T &cb_set(T &place, V value) { place = (T)value; return place; }");
    line("// bytes of a value (the engine's x._1_7_): `bytes` bytes of it from byte `from`");
    line("template <class T> inline std::uint64_t cb_part(T value, int from, int bytes) { std::uint64_t r = 0; if (from < (int)sizeof(T)) memcpy(&r, (char *)&value + from, bytes < (int)sizeof(T) - from ? bytes : (int)sizeof(T) - from); return r; }");
    line("// a store into bytes of a variable (the engine's x._0_1_ = v)");
    line("template <class T, class V> inline void cb_put(T &target, int from, int bytes, V value) { std::uint64_t piece = 0; memcpy(&piece, &value, sizeof(V) < 8 ? sizeof(V) : 8); if (from < (int)sizeof(T)) memcpy((char *)&target + from, &piece, bytes < (int)sizeof(T) - from ? bytes : (int)sizeof(T) - from); }");
    line("// an object made where its memory is");
    line("inline void *operator new(size_t, void *place) { return place; }");
    line("// a pointer as the number it is, for a comparison with a number");
    line("inline unsigned int cb_num(const volatile void *value) { return (unsigned int)value; }");
    for (const char* type : {"char", "signed char", "unsigned char", "short", "unsigned short", "int", "unsigned int", "long", "unsigned long", "__int64", "unsigned __int64", "float", "double"})
        line(std::format("inline {0} cb_num({0} value) {{ return value; }}", type));
    line("// an inline function of the source ended here (what it did stands before)");
    line("inline void cb_inlined() {}");
    line("// a structure of eight bytes that is handed on by value (a POINT, a SIZE)");
    line("struct cb_pair { int first, second; };");
    line("inline cb_pair cb_pair_of(int first, int second) { cb_pair p; p.first = first; p.second = second; return p; }");
    line("// an address given as a number or as a pointer, for the library's functions of memory");
    line("inline void *cb_ptr(const volatile void *pointer) { return (void *)pointer; }");
    for (const char* type : {"int", "unsigned int", "unsigned long", "unsigned __int64"}) line(std::format("inline void *cb_ptr({} number) {{ return (void *)(unsigned int)number; }}", type));
    blank();
}

// A call through an object's table, for up to ten arguments: the function as a member of a class of nothing (the object goes in ECX, which no pointer to a function says).
void Writer::write_vcall_before_1998() {
    line("// a call through the object's table: slot `slot` of the table its first word points to (the class of the object is not known here)");
    line("class cb_object {};");
    for (int count = 0; count <= 10; ++count) {
        std::string kinds, words, takes, gives;
        for (int i = 0; i < count; ++i) {
            const std::string comma = i ? ", " : "", number = std::to_string(i);
            kinds += comma + "class A" + number;
            words += comma + "unsigned int";
            takes += ", A" + number + " a" + number;
            gives += comma + "(unsigned int)a" + number;
        }
        line("template <class O" + (count ? ", " + kinds : std::string()) + "> inline unsigned int cb_vcall(O object, int slot" + takes + ") { union { void *address; unsigned int (cb_object::*function)(" + words +
             "); } u; u.address = (*(void ***)object)[slot]; return (((cb_object *)object)->*u.function)(" + gives + "); }");
    }
    blank();
}

// The classes whose only purpose is a slot: `((cb_slot_5_2 *)object)->call(a, b)` calls the sixth virtual function with two arguments.
void Writer::write_slots_before_1998() {
    std::set<std::pair<std::int64_t, std::size_t>> used;
    const auto note = [&](Node* n) {
        for (Node* x : ir::walk(n))
            if (const auto* c = ir::get<ir::Call>(x); c != nullptr && c->sym && c->sym->name == "cb_vcall")
                if (const auto slot = slot_of(*c)) used.insert(*slot);
    };
    for (Node* n : functions_) note(n);
    for (Node* n : classes_) note(n);
    if (used.empty()) return;
    line("// an object of a class not known here, as one with so many virtual functions before the one that is called");
    line("class cb_slots_0 {};");
    for (std::int64_t k = 0; k < used.rbegin()->first; ++k) line(std::format("class cb_slots_{} : public cb_slots_{} {{ public: virtual void slot_{}() = 0; }};", k + 1, k, k));
    for (const auto& [slot, count] : used) {
        std::string words;
        for (std::size_t i = 0; i < count; ++i) words += i ? ", unsigned int" : "unsigned int";
        line(std::format("class cb_slot_{}_{} : public cb_slots_{} {{ public: virtual unsigned int call({}) = 0; }};", slot, count, slot, words));
    }
    blank();
}

Output Writer::run() {
    collect_units();
    // what the companion holds: what the options name, and what the writer cannot write (found by writing each body once where nothing is kept)
    for (Node* f : functions_) {
        const std::string name = ir::get<ir::MethodDecl>(f)->name.value_or("");
        if (options_.as_text.contains(name)) raw_.insert(name);
        else if (options_.as_c.contains(name)) moved_.insert(name);
    }
    {
        const std::string saved = std::move(out_);
        const int depth = depth_;
        const std::size_t declined = declined_.size();
        out_.clear();
        for (Node* f : functions_) {
            const std::string name = ir::get<ir::MethodDecl>(f)->name.value_or("");
            if (moved_.contains(name) || raw_.contains(name)) continue;
            const std::size_t before = declined_.size();
            if (!write_function_body(f, true)) {
                moved_.insert(name);
                if (declined_.size() > before) moved_why_.push_back(declined_[before]);   // (the first thing C++ would not write)
            }
            out_.clear();
            counted_to_ = counted_lines_ = 0;
        }
        declined_.resize(declined);   // (found, not yet an error: the companion takes them)
        out_ = saved;
        depth_ = depth;
        counted_to_ = counted_lines_ = 0;
    }
    c_unit_ = !moved_.empty() || !raw_.empty();
    line("// A C++ program recovered from its binary: the classes from its run-time type information, their members from the code.");
    if (old()) {
        for (const char* header : {"ctype", "math", "stddef", "stdio", "stdlib", "string"}) line(std::string("#include <") + header + ".h>");
    } else {
        line("#include <cctype>");   // (toupper, isdigit ...: the library functions the writer leaves undeclared, as it does printf)
        line("#include <cstddef>");
        line("#include <cstdint>");
        line("#include <cstdio>");
        line("#include <cstdlib>");
        line("#include <cstring>");
        line("#include <limits>");
        line("#include <new>");
        line("#include <type_traits>");
        line("#include <stdexcept>");   // (the program's catches name the library's exceptions)
    }
    bool library = false;
    const auto is_library_call = [](const Node* x) {
        const auto* c = ir::get<ir::Call>(x);
        return c != nullptr && c->sym && std::find(c->sym->flags.begin(), c->sym->flags.end(), "cpp-template") != c->sym->flags.end();
    };
    for (Node* n : functions_)
        for (Node* x : ir::walk(n)) library = library || is_library_call(x);
    for (Node* n : classes_)
        for (Node* x : ir::walk(n)) library = library || is_library_call(x);
    if (library) {
        line("#include <string>");
        line("#include <vector>");
    }
    {   // (the library's types the program throws and catches: the header that declares each)
        std::set<std::string> headers;
        const auto scan = [&](const TypeP& t) {
            if (!t) return;
            if (const auto* c = std::get_if<ir::ClassType>(&t->body)) {
                const std::size_t at = c->name.find("std::");
                if (at == std::string::npos) return;
                const std::string leaf = c->name.substr(at + 5);
                const auto starts = [&](const char* p) { return leaf.starts_with(p); };
                if (starts("ios_base") || starts("basic_ios") || starts("basic_streambuf")) headers.insert("ios");
                else if (starts("system_error") || starts("error_code") || starts("error_category") || starts("error_condition")) headers.insert("system_error");
                else if (starts("type_info") || starts("bad_cast") || starts("bad_typeid")) headers.insert("typeinfo");
                else if (starts("exception") || starts("bad_exception") || starts("nested_exception")) headers.insert("exception");
                else if (starts("bad_function_call")) headers.insert("functional");
                else if (starts("future_error")) headers.insert("future");
                else if (starts("regex_error")) headers.insert("regex");
                else if (starts("bad_variant_access")) headers.insert("variant");
                else if (starts("bad_optional_access")) headers.insert("optional");
            }
        };
        const auto each = [&](Node* root) {
            for (Node* x : ir::walk(root)) {
                scan(x->type);
                if (const auto* cs = ir::get<ir::Cast>(x)) scan(cs->x ? cs->x->type : TypeP());
                if (const auto* ca = ir::get<ir::Catch>(x))
                    for (const TypeP& ct : ca->types) scan(ct);
            }
        };
        for (Node* n : functions_) each(n);
        for (Node* n : classes_) each(n);
        for (const std::string& h : headers) line("#include <" + h + ">");
    }
    blank();
    if (old()) write_support_before_1998();
    else write_support();
    {   // (the processor's vector registers and instructions the code reaches)
        const auto vector_name = [](const std::string& n) {
            std::string kind;
            int a = 0, b = 0;
            return helper_sizes(n, kind, a, b) && (kind == "CONCAT" ? a + b > 8 : (a > 8 || b > 8));
        };
        const auto scan = [&](Node* root) {
            for (Node* x : ir::walk(root)) {
                vector_types_ = vector_types_ || is_vector_array(x->type);
                if (const auto* ct = x->type ? std::get_if<ir::ClassType>(&x->type->body) : nullptr) vector_types_ = vector_types_ || scalar_name(ct->name).starts_with("cb_bytes<");
                if (const auto* l = ir::get<ir::Local>(x); l != nullptr) vector_types_ = vector_types_ || is_vector_array(l->type) || (l->sym && is_vector_array(l->sym->type));
                if (const auto* p = ir::get<ir::Param>(x); p != nullptr) vector_types_ = vector_types_ || is_vector_array(p->type) || (p->sym && is_vector_array(p->sym->type));
                if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym) vector_types_ = vector_types_ || is_vector_array(nm->sym->type);
                if (const auto* c = ir::get<ir::Cast>(x); c != nullptr) vector_types_ = vector_types_ || is_vector_array(c->x ? c->x->type : TypeP());
                if (const auto* ca = ir::get<ir::Call>(x); ca != nullptr && ca->target != nullptr)
                    if (const auto* t = ir::get<ir::Name>(ca->target); t != nullptr && t->sym) vector_types_ = vector_types_ || vector_name(t->sym->name);
                if (const auto* pt = std::get_if<ir::PtrType>(x->type ? &x->type->body : nullptr)) vector_types_ = vector_types_ || is_vector_array(pt->to);
            }
        };
        for (Node* n : functions_) scan(n);
        for (Node* n : classes_) scan(n);
        for (const auto& [name, r] : records_)
            for (const ir::RecordField& f : r->fields) vector_types_ = vector_types_ || is_vector_array(f.type);
        for (Node* g : globals_)
            if (const auto* f = ir::get<ir::FieldDecl>(g); f != nullptr) vector_types_ = vector_types_ || is_vector_array(f->type);
        vector_types_ = vector_types_ || !wide_functions_.empty();
        if (old() && vector_types_) {
            line("// bytes that are one value");
            line("template <int N> struct cb_bytes { std::uint8_t b[N]; operator std::uint8_t *() { return b; } };");
            blank();
        } else if (!vector_used_.empty() || vector_types_) {
            line("// processor registers and instructions");
            const auto block = [&](const std::string& text) {
                for (std::size_t from = 0; from < text.size();) {
                    const std::size_t end = text.find(static_cast<char>(10), from);
                    line(text.substr(from, end == std::string::npos ? std::string::npos : end - from));
                    if (end == std::string::npos) break;
                    from = end + 1;
                }
            };
            block(vec::support());
            for (const std::string& n : vector_used_) block(vec::find(n)->text);
            vector_types_ = true;
            blank();
        }
    }
    bool vcall = false;
    for (Node* n : functions_) for (Node* x : ir::walk(n)) if (const auto* c = ir::get<ir::Call>(x)) vcall = vcall || (c->sym && c->sym->name == "cb_vcall");
    for (Node* n : classes_) for (Node* x : ir::walk(n)) if (const auto* c = ir::get<ir::Call>(x)) vcall = vcall || (c->sym && c->sym->name == "cb_vcall");
    if (vcall && old()) {
        write_vcall_before_1998();
        write_slots_before_1998();
    } else if (vcall) {
        line("// a call through the object's table: slot `slot` of the table its first word points to (the class of the object is not known here)");
        line("#if defined(_M_IX86)");
        line("#define CB_THISCALL __thiscall");
        line("#else");
        line("#define CB_THISCALL");
        line("#endif");
        line("template <class R, class... A> R cb_vcall(void* object, std::size_t slot, A... a) {");
        line("    using Function = R (CB_THISCALL*)(void*, A...);");
        line("    return reinterpret_cast<Function>((*static_cast<void***>(object))[slot])(object, a...);");
        line("}");
        blank();
    }
    write_helpers();
    write_records();
    const std::vector<Node*> ordered = classes_in_order();
    for (Node* n : ordered) {
        const auto& c = *ir::get<ir::ClassDecl>(n);
        const std::string qname = c.qname.value_or(c.name.value_or(""));
        const std::string scope = scope_of(qname);
        std::string open, close;
        for (std::size_t from = 0; !scope.empty() && from <= scope.size();) {
            const std::size_t at = scope.find("::", from);
            open += "namespace " + scope.substr(from, at == std::string::npos ? std::string::npos : at - from) + " { ";
            close += "} ";
            if (at == std::string::npos) break;
            from = at + 2;
        }
        line(open + (c.kind.value_or("class") == "struct" ? "struct " : "class ") + leaf_of(qname) + "; " + close);
    }
    blank();
    std::vector<Span> classes;
    for (Node* n : ordered) {
        const auto& c = *ir::get<ir::ClassDecl>(n);
        const std::size_t first = line_now();
        write_class(n);
        classes.push_back({c.qname.value_or(c.name.value_or("")), first, line_now() - 1});
        blank();
    }
    const std::size_t globals_first = line_now();
    for (Node* n : globals_) write_global(n);
    const std::size_t globals_last = line_now() - 1;
    blank();
    for (Node* n : functions_) write_prototype(n);
    blank();
    for (Node* n : ordered) {
        const auto& c = *ir::get<ir::ClassDecl>(n);
        for (Node* m : c.members)
            if (ir::is<ir::MethodDecl>(m)) {
                write_method_body(c, m);
                blank();
            }
    }
    for (Node* n : functions_) {
        write_function(n);
        blank();
    }
    write_objects();
    Output result;
    if (c_unit_) write_c_unit();
    write_link_aliases();
    result.text = std::move(out_);
    result.declined = std::move(declined_);
    result.spans = std::move(spans_);
    result.classes = std::move(classes);
    if (globals_last >= globals_first) {
        result.globals_first = globals_first;
        result.globals_last = globals_last;
    }
    result.c_text = std::move(c_text_);
    result.c_spans = std::move(c_spans_);
    result.in_c = std::move(in_c_);
    result.as_text = std::move(as_text_);
    result.moved_why = std::move(moved_why_);
    return result;
}

}  // namespace

// (on a large stack: the writer goes as deep as an expression is nested, and each step takes 10 KB of it)
Output write(std::span<Node* const> units, const Options& options) {
    return run_on_big_stack([&] { return Writer(units, options).run(); });
}

}  // namespace cb::translate::cpp17tree::native
