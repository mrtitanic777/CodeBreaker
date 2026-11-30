// translate/backends/cpp17_tree/native.cpp -- see native.hpp.
#include "translate/backends/cpp17_tree/native.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <variant>

namespace cb::translate::cpp17tree::native {

namespace {

using ir::Node;
using ir::TypeP;

// What this rule set cannot write: the construct and where it stands.
struct Declined {
    std::string what;
};

bool word_char(char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// A decompiler scalar's standard spelling: `int4` is std::int32_t, `xunknown8` std::uint64_t, `float8` double. Empty: not one.
std::string scalar_name(std::string_view n) {
    static const std::map<std::string_view, std::string_view, std::less<>> table = {
        {"int1", "std::int8_t"},        {"int2", "std::int16_t"},        {"int4", "std::int32_t"},       {"int8", "std::int64_t"},
        {"uint1", "std::uint8_t"},      {"uint2", "std::uint16_t"},      {"uint4", "std::uint32_t"},     {"uint8", "std::uint64_t"},
        {"xunknown1", "std::uint8_t"},  {"xunknown2", "std::uint16_t"},  {"xunknown4", "std::uint32_t"}, {"xunknown8", "std::uint64_t"},
        {"undefined", "std::uint8_t"},  {"undefined1", "std::uint8_t"},  {"undefined2", "std::uint16_t"}, {"undefined4", "std::uint32_t"},
        {"undefined8", "std::uint64_t"}, {"unkbyte1", "std::uint8_t"},   {"unkbyte2", "std::uint16_t"},  {"unkbyte4", "std::uint32_t"},
        {"unkbyte8", "std::uint64_t"},  {"float4", "float"},             {"float8", "double"},           {"float10", "long double"},
        {"bool", "bool"},               {"code", "void"},                {"void", "void"},               {"char", "char"}};
    const auto it = table.find(n);
    if (it != table.end()) return std::string(it->second);
    // (a scalar of an odd width, `unkuint5`: the next standard width holds it)
    for (const std::string_view stem : {std::string_view("unkbyte"), std::string_view("unkuint"), std::string_view("unkint"), std::string_view("xunknown"), std::string_view("uint"), std::string_view("int")})
        if (n.size() == stem.size() + 1 && n.starts_with(stem) && n.back() >= '3' && n.back() <= '7') {
            const bool sign = stem == "unkint" || stem == "int";
            const int width = n.back() <= '4' ? (n.back() == '3' ? 4 : 4) : 8;
            return std::string(sign ? (width == 4 ? "std::int32_t" : "std::int64_t") : (width == 4 ? "std::uint32_t" : "std::uint64_t"));
        }
    return std::string();
}

std::string prim_text(const ir::PrimType& p) {
    switch (p.prim) {
        case ir::Prim::Bool: return "bool";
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
    void stub_body(const ir::MethodDecl& m);
    std::vector<Node*> classes_, functions_, globals_;
    std::map<std::string, Node*> class_by_name_, function_by_name_;
    std::vector<std::string> declined_;
    std::set<std::string> records_written_;
    std::map<std::string, const ir::RecordType*> records_;
    std::string where_;
    const ir::ClassDecl* current_class_ = nullptr;
    std::map<std::string, TypeP> local_types_;   // the locals of the function being written

    // ---- text
    std::string out_;
    int depth_ = 0;
    void line(const std::string& s) { out_ += std::string(static_cast<std::size_t>(depth_) * 4, ' ') + s + "\n"; }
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
    void write_global(Node* node);
    void write_prototype(Node* node);

    // ---- statements and expressions
    void stmt(Node* s);
    void body(const ir::Suite& suite);
    void block_body(const std::vector<Node*>& stmts);
    std::string expr(Node* e, int min_prec = 0);
    std::string coerced(Node* value, const TypeP& want, int min_prec);   // the value, converted when it is a pointer and a number is wanted (or the other way round)
    TypeP type_of(Node* n);
    TypeP element_of(const ir::Index& ix);
    TypeP ret_type_;
    std::string expr_inner(Node* e, int& prec);
    std::string args_text(const std::vector<Node*>& args);
    std::string lit_text(Node* e);
    std::string cast_text(Node* e);
    std::string value_call(Node* e);
    static bool is_zero_lit(Node* e);

    void collect_units();
    void walk_types(Node* root);
};

// ---------------------------------------------------------------------------------------------------------------- types

std::string Writer::base_type(const TypeP& t) {
    if (!t) return "std::uint64_t";
    return std::visit(
        [&](const auto& b) -> std::string {
            using B = std::decay_t<decltype(b)>;
            if constexpr (std::is_same_v<B, ir::PrimType>) return prim_text(b);
            else if constexpr (std::is_same_v<B, ir::VoidType>) return "void";
            else if constexpr (std::is_same_v<B, ir::ClassType>) {
                const std::string s = scalar_name(b.name);
                return s.empty() ? "::" + b.name : s;
            } else if constexpr (std::is_same_v<B, ir::RecordType>) {
                return b.name ? *b.name : "std::uint8_t";
            } else if constexpr (std::is_same_v<B, ir::NullType>) return "std::nullptr_t";
            else return "std::uint64_t";
        },
        t->body);
}

std::string Writer::decl(const TypeP& t, const std::string& name) {
    if (!t) return "std::uint64_t " + name;
    if (const auto* p = std::get_if<ir::PtrType>(&t->body)) {
        const TypeP& to = p->to;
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
    if (!t) return "std::uint64_t";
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
    for (Node* u : units_) take(u);
    for (Node* c : classes_) {
        const auto* d = ir::get<ir::ClassDecl>(c);
        class_by_name_[d->qname.value_or(d->name.value_or(""))] = c;
    }
    for (Node* f : functions_) function_by_name_[ir::get<ir::MethodDecl>(f)->name.value_or("")] = f;
    for (Node* n : classes_) walk_types(n);
    for (Node* n : functions_) walk_types(n);
    for (Node* n : globals_) walk_types(n);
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

std::string Writer::params_text(const std::vector<Node*>& params, bool names) {
    std::string out;
    for (std::size_t i = 0; i < params.size(); ++i) {
        const auto* p = ir::get<ir::Param>(params[i]);
        if (i) out += ", ";
        out += names && p->sym ? decl(p->type, p->sym->name) : type_text(p->type);
    }
    return out;
}

std::string Writer::method_head(const ir::ClassDecl& c, const ir::MethodDecl& m, bool in_class) {
    const std::string leaf = leaf_of(c.qname.value_or(c.name.value_or("")));
    const std::string kind = m.kind.value_or("method");
    const auto has = [&](const char* mod) { return std::find(m.mods.begin(), m.mods.end(), mod) != m.mods.end(); };
    const std::string qual = in_class ? "" : leaf + "::";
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
    if (std::find(c.mods.begin(), c.mods.end(), "default_ctor") != c.mods.end()) line(leaf_of(qname) + "() = default;");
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
            std::string args;
            for (std::size_t i = 0; i < cc->args.size(); ++i) args += (i ? ", " : "") + expr(cc->args[i]);
            init += (init.empty() ? " : ::" : ", ::") + (cc->sym ? cc->sym->name : std::string("Base")) + "(" + args + ")";
        }
        stmts.erase(stmts.begin(), stmts.begin() + static_cast<std::ptrdiff_t>(used));
    }
    current_class_ = &c;
    local_types_.clear();
    ret_type_ = m.ret;
    for (Node* n : ir::walk(node))
        if (const auto* l = ir::get<ir::Local>(n)) local_types_[l->sym->name] = l->type;
    const std::size_t first = line_now();
    const bool stubbed = options_.stubs.contains(where_);
    line(method_head(c, m, false) + init + " {");
    ++depth_;
    const std::size_t mark = out_.size();   // (what a body that cannot be written leaves is taken back)
    const int mark_depth = depth_;
    bool declined = false;
    try {
        if (stubbed) stub_body(m);
        else if (std::find(m.mods.begin(), m.mods.end(), "stub") != m.mods.end()) line("std::abort();   // no source was recovered for this virtual function");
        if (!stubbed) block_body(stmts);
    } catch (const Declined& d) {
        out_.resize(mark);
        counted_to_ = counted_lines_ = 0;   // (the lines are counted again)
        depth_ = mark_depth;
        declined_.push_back(where_ + ": " + d.what);
        line("/* not recovered: " + d.what + " */");
        declined = true;
        if (m.text) stub_body(m);
        else if (kind != "ctor" && kind != "dtor" && m.ret && !std::holds_alternative<ir::VoidType>(m.ret->body)) line("std::abort();");
    }
    --depth_;
    line("}");
    spans_.push_back({c.qname.value_or("") + "::" + m.name.value_or(""), first, line_now() - 1, stubbed || declined});
    current_class_ = nullptr;
}

// The stub of a function: the decompiler's C of it, kept in a comment, and a body that stops.
void Writer::stub_body(const ir::MethodDecl& m) {
    line("// the typed tree of this function did not compile as C++; the decompiler's C of it:");
    std::string text = m.text.value_or("");
    for (std::size_t at = text.find("*/"); at != std::string::npos; at = text.find("*/", at + 3)) text.replace(at, 2, "* /");
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    line("/*");
    out_ += text;
    if (text.empty() || text.back() != '\n') out_ += "\n";
    line("*/");
    line("std::abort();");
}

void Writer::write_prototype(Node* node) {
    const auto& m = *ir::get<ir::MethodDecl>(node);
    line(decl(m.ret ? m.ret : ir::void_type(), m.name.value_or("f") + "(" + params_text(m.params, false) + ")") + ";");
}

void Writer::write_function(Node* node) {
    const auto& m = *ir::get<ir::MethodDecl>(node);
    where_ = m.name.value_or("");
    std::string comment;
    for (const std::string& c : m.comments) comment += "// " + c + "\n";
    if (!comment.empty()) out_ += comment;
    local_types_.clear();
    ret_type_ = m.ret;
    for (Node* n : ir::walk(node))
        if (const auto* l = ir::get<ir::Local>(n)) local_types_[l->sym->name] = l->type;
    const std::size_t first = line_now();
    const bool stubbed = options_.stubs.contains(where_);
    line(decl(m.ret ? m.ret : ir::void_type(), m.name.value_or("f") + "(" + params_text(m.params, true) + ")") + " {");
    ++depth_;
    const std::size_t mark = out_.size();   // (what a body that cannot be written leaves is taken back)
    const int mark_depth = depth_;
    bool declined = false;
    try {
        if (stubbed) stub_body(m);
        else block_body(ir::statements(m.body));
    } catch (const Declined& d) {
        out_.resize(mark);
        counted_to_ = counted_lines_ = 0;   // (the lines are counted again)
        depth_ = mark_depth;
        declined_.push_back(where_ + ": " + d.what);
        line("/* not recovered: " + d.what + " */");
        declined = true;
        if (m.text) stub_body(m);
        else if (m.ret && !std::holds_alternative<ir::VoidType>(m.ret->body)) line("std::abort();");
    }
    --depth_;
    line("}");
    spans_.push_back({where_, first, line_now() - 1, stubbed || declined});
}

void Writer::write_global(Node* node) {
    const auto& f = *ir::get<ir::FieldDecl>(node);
    std::string text = "static " + decl(f.type, f.sym ? f.sym->name : "g");
    if (f.init != nullptr) text += " = " + expr(f.init, kAssign + 1);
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
    if (const auto* b = ir::get<ir::Block>(s)) {
        line("{");
        ++depth_;
        block_body(b->stmts);
        --depth_;
        line("}");
    } else if (const auto* l = ir::get<ir::Local>(s)) {
        local_types_[l->sym->name] = l->type;
        std::string text = decl(l->type, l->sym->name);
        if (l->init != nullptr) text += " = " + coerced(l->init, l->type, kAssign + 1);
        line(text + ";");
    } else if (const auto* e = ir::get<ir::ExprStmt>(s)) {
        if (!ir::is<ir::Empty>(e->expr)) line(expr(e->expr) + ";");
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
        for (Node* n : f->init) init += (init.empty() ? "" : ", ") + expr(n);
        for (Node* n : f->update) upd += (upd.empty() ? "" : ", ") + expr(n);
        line("for (" + init + "; " + (f->cond ? expr(f->cond) : std::string()) + "; " + upd + ") {");
        body(f->body);
        line("}");
    } else if (const auto* sw = ir::get<ir::Switch>(s)) {
        line("switch (" + expr(sw->expr) + ") {");
        for (Node* c : sw->cases) {
            const auto* cs = ir::get<ir::Case>(c);
            if (cs == nullptr) decline("a switch member that is not a case");
            for (Node* label : cs->labels) line("case " + expr(label) + ":");
            for (const auto& [lo, hi] : cs->ranges) line(std::format("case {} ... {}:", lo, hi));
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
        line(r->expr != nullptr ? "return " + coerced(r->expr, ret_type_, 0) + ";" : std::string("return;"));
    } else if (ir::is<ir::Break>(s)) {
        line("break;");
    } else if (ir::is<ir::Continue>(s)) {
        line("continue;");
    } else if (const auto* g = ir::get<ir::Goto>(s)) {
        line("goto " + g->label.value_or("L") + ";");
    } else if (const auto* l2 = ir::get<ir::Labeled>(s)) {
        line(l2->label.value_or("L") + ":;");
        block_body(ir::statements(l2->body));
    } else if (const auto* c = ir::get<ir::Comment>(s)) {
        line("// " + c->text.value_or(""));
    } else if (const auto* em = ir::get<ir::Empty>(s)) {
        if (em->note) line("// " + *em->note);
    } else if (const auto* tr = ir::get<ir::Try>(s)) {
        line("try {");
        ++depth_;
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
        line("throw " + (t->expr ? expr(t->expr) : std::string()) + ";");
    } else if (const auto* mf = ir::get<ir::MachineFragment>(s)) {
        line("/* machine code: " + mf->name.value_or("") + " */");
    } else {
        decline(std::string("statement ") + std::string(ir::kind_name(*s)));
    }
}

// ---------------------------------------------------------------------------------------------------------------- expressions

bool Writer::is_zero_lit(Node* e) {
    const auto* l = ir::get<ir::Lit>(e);
    if (l == nullptr) return false;
    if (const auto* i = std::get_if<std::int64_t>(&l->value)) return *i == 0;
    if (const auto* u = std::get_if<std::uint64_t>(&l->value)) return *u == 0;
    return false;
}

std::string Writer::lit_text(Node* e) {
    const auto& l = *ir::get<ir::Lit>(e);
    if (const auto* s = std::get_if<std::string>(&l.value)) return string_literal(*s);
    if (std::holds_alternative<std::monostate>(l.value)) return "nullptr";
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
    for (std::size_t i = fn->params.size(); i < call->args.size(); ++i) ps += (i ? ", " : "") + std::string("std::uint64_t");
    return "reinterpret_cast<std::uint64_t (*)(" + ps + ")>(" + expr(target) + ")(" + args_text(call->args) + ")";
}

std::string Writer::cast_text(Node* e) {
    const auto& c = *ir::get<ir::Cast>(e);
    const TypeP& to = e->type;
    TypeP from = c.x ? c.x->type : TypeP();
    if (const auto* ix = ir::get<ir::Index>(c.x)) from = element_of(*ix);   // (an element: what the pointer or array holds)
    if (!from)
        if (const auto* nm = ir::get<ir::Name>(c.x)) {
            from = nm->sym ? nm->sym->type : TypeP();
            if (!from && nm->sym)
                if (const auto it = local_types_.find(nm->sym->name); it != local_types_.end()) from = it->second;
        }
    if (c.implicit) return expr(c.x, kUnary);
    const std::string t = type_text(to);
    if (const std::string vc = value_call(c.x); !vc.empty()) {
        if (to && (is_ptr(to) || is_fnptr(to))) return "reinterpret_cast<" + t + ">(" + vc + ")";
        return "static_cast<" + t + ">(" + vc + ")";
    }
    if (c.conv && *c.conv == ir::ConvKind::RefCast) return "static_cast<" + t + ">(" + expr(c.x) + ")";
    if (c.conv && *c.conv == ir::ConvKind::TryCast) return "dynamic_cast<" + t + ">(" + expr(c.x) + ")";
    if (to && is_ptr(to) && is_zero_lit(c.x)) return "nullptr";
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
        if (!ptrish_to) return "cb_cast<" + t + ">(" + expr(c.x) + ")";
        return "reinterpret_cast<" + t + ">(" + expr(c.x) + ")";
    }
    if (to && (is_prim(to) || is_scalar_class(to)) && (!from || is_prim(from) || is_scalar_class(from))) return "static_cast<" + t + ">(" + expr(c.x) + ")";
    return "(" + t + ")" + expr(c.x, kUnary);
}

TypeP Writer::element_of(const ir::Index& ix) {
    TypeP at = ix.arr ? ix.arr->type : TypeP();
    if (!at) at = type_of(ix.arr);
    if (at) {
        if (const auto* p = std::get_if<ir::PtrType>(&at->body)) return p->to;
        if (const auto* a = std::get_if<ir::ArrayType>(&at->body)) return a->elem;
    }
    return ix.elem;
}

TypeP Writer::type_of(Node* n) {
    if (n == nullptr) return TypeP();
    if (const auto* ix = ir::get<ir::Index>(n)) return element_of(*ix);   // (an Index's own type is the pointer's)
    if (const auto* sel = ir::get<ir::Select>(n); sel != nullptr && sel->sym && sel->obj != nullptr) {   // a member of a structure the program recovered: as the structure declares it
        Node* object = sel->obj;
        if (const auto* u = ir::get<ir::Unary>(object); u != nullptr && u->op == "*" && !u->postfix) object = u->x;
        TypeP of = type_of(object);
        if (of)
            if (const auto* p = std::get_if<ir::PtrType>(&of->body)) of = p->to;
        if (of)
            if (const auto* r = std::get_if<ir::RecordType>(&of->body))
                for (const ir::RecordField& f : r->fields)
                    if (!f.pad && f.name == sel->sym->name && f.type) return f.type;
    }
    if (const auto* call = ir::get<ir::Call>(n); call != nullptr && !call->sym && call->target != nullptr)   // (a call of a function the program has: what that function returns)
        if (const auto* tn = ir::get<ir::Name>(call->target); tn != nullptr && tn->sym)
            if (const auto fn = function_by_name_.find(tn->sym->name); fn != function_by_name_.end())
                if (const auto* decl = ir::get<ir::MethodDecl>(fn->second); decl != nullptr && decl->ret) return decl->ret;
    if (n->type) return n->type;
    if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) {
        if (nm->sym->type) return nm->sym->type;
        if (const auto it = local_types_.find(nm->sym->name); it != local_types_.end()) return it->second;
    }
    return TypeP();
}

std::string Writer::coerced(Node* value, const TypeP& want, int min_prec) {
    const TypeP have = type_of(value);
    if (!have && want && (is_ptr(want) || is_fnptr(want)) && ir::is<ir::Lit>(value) && !is_zero_lit(value)) return "reinterpret_cast<" + type_text(want) + ">(" + expr(value) + ")";   // (a number kept in a pointer)
    if (const std::string vc = value_call(value); !vc.empty()) return want && (is_ptr(want) || is_fnptr(want)) ? "reinterpret_cast<" + type_text(want) + ">(" + vc + ")" : vc;
    std::string text = expr(value, min_prec);
    if (!have || !want) return text;
    const auto addressy = [](const TypeP& t) { return is_ptr(t) || is_fnptr(t) || std::holds_alternative<ir::ArrayType>(t->body); };
    const bool a = addressy(have), b = addressy(want);
    if (a && b && is_ptr(have) && is_ptr(want) && !(*have == *want) && !std::holds_alternative<ir::VoidType>(want->body)) return "reinterpret_cast<" + type_text(want) + ">(" + text + ")";
    if (a == b || std::holds_alternative<ir::VoidType>(want->body)) return text;
    if (is_zero_lit(value)) return b ? "nullptr" : text;
    return "reinterpret_cast<" + type_text(want) + ">(" + expr(value) + ")";
}

std::string Writer::expr(Node* e, int min_prec) {
    int prec = kPrimary;
    std::string text = expr_inner(e, prec);
    return prec < min_prec ? "(" + text + ")" : text;
}

std::string Writer::expr_inner(Node* e, int& prec) {
    if (e == nullptr) return "";
    prec = kPrimary;
    if (const auto* n = ir::get<ir::Name>(e)) return n->sym ? n->sym->name : std::string("_");
    if (ir::is<ir::Lit>(e)) {
        const std::string t = lit_text(e);
        if (!t.empty() && t[0] == '-') prec = kUnary;
        return t;
    }
    if (ir::is<ir::This>(e)) return "this";
    if (const auto* es = ir::get<ir::ExprStmt>(e)) return expr(es->expr);
    if (const auto* te = ir::get<ir::ThrowExpr>(e)) {
        prec = kAssign;
        return te->x != nullptr ? "throw " + expr(te->x, kAssign) : std::string("throw");
    }
    if (const auto* p = ir::get<ir::Paren>(e)) return expr(p->x);
    if (const auto* s = ir::get<ir::Select>(e)) {
        prec = kPostfix;
        const std::string field = s->sym ? s->sym->name : std::string("field");
        if (field.size() >= 5 && field[0] == '_' && field.back() == '_' && s->obj != nullptr && field.find_first_not_of("0123456789_") == std::string::npos) {   // (the engine's `x._1_7_`: bytes 1 to 7 of x)
            const std::size_t mid = field.find('_', 1);
            if (mid != std::string::npos && mid + 1 < field.size() - 1) {
                prec = kPostfix;
                return "cb_part(" + expr(s->obj) + ", " + field.substr(1, mid - 1) + ", " + field.substr(mid + 1, field.size() - mid - 2) + ")";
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
                return "(*reinterpret_cast<" + (e->type ? type_text(e->type) : std::string("std::uint64_t")) + "*>(reinterpret_cast<std::uint8_t*>(" + base + ") + 0x" + field.substr(8) + "))";
            }
        }
        if (ir::is<ir::This>(s->obj)) return "this->" + field;
        if (const auto* u = ir::get<ir::Unary>(s->obj); u != nullptr && u->op == "*" && !u->postfix) return expr(u->x, kPostfix) + "->" + field;
        if (const auto* cs = ir::get<ir::Cast>(s->obj); cs != nullptr && cs->conv && *cs->conv == ir::ConvKind::RefCast) return expr(s->obj, kPostfix) + "->" + field;
        return expr(s->obj, kPostfix) + "." + field;
    }
    if (const auto* i = ir::get<ir::Index>(e)) {
        prec = kPostfix;
        std::vector<Node*> idx = ir::statements(i->index);
        std::string text = expr(i->arr, kPostfix);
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
        return op + expr(u->x, kUnary);
    }
    if (const auto* b = ir::get<ir::Binary>(e)) {
        prec = binary_precedence(b->op);
        if (b->op == "<" || b->op == "<=" || b->op == ">" || b->op == ">=") {   // (a pointer against a number: the pointer as the number it is)
            const auto addressy = [&](Node* x) { const TypeP t = type_of(x); return t && (is_ptr(t) || std::holds_alternative<ir::ArrayType>(t->body)); };
            const bool l = addressy(b->left), r = addressy(b->right);
            const auto number = [](Node* x) { while (const auto* c = ir::get<ir::Cast>(x)) x = c->x; while (const auto* p = ir::get<ir::Paren>(x)) x = p->x; return ir::is<ir::Lit>(x); };
            if (number(b->left) != number(b->right))   // (a number against a variable whose type is not known here: it may be a pointer)
                return (number(b->left) ? expr(b->left, prec) : "cb_num(" + expr(b->left) + ")") + " " + b->op + " " + (number(b->right) ? expr(b->right, prec + 1) : "cb_num(" + expr(b->right) + ")");
            if (l != r) {
                const std::string lt = l ? "reinterpret_cast<std::uintptr_t>(" + expr(b->left) + ")" : expr(b->left, prec);
                const std::string rt = r ? "reinterpret_cast<std::uintptr_t>(" + expr(b->right) + ")" : expr(b->right, prec + 1);
                return lt + " " + b->op + " " + rt;
            }
        }
        return expr(b->left, prec) + " " + b->op + " " + expr(b->right, prec + 1);
    }
    if (const auto* a = ir::get<ir::Assign>(e)) {
        prec = kAssign;
        if (const auto* part = ir::get<ir::Select>(a->target); part != nullptr && !a->op && part->sym && part->obj != nullptr) {   // (a store into bytes of a variable: `x._0_1_ = v`)
            const std::string& field = part->sym->name;
            const std::size_t mid = field.size() >= 5 && field[0] == '_' && field.back() == '_' && field.find_first_not_of("0123456789_") == std::string::npos ? field.find('_', 1) : std::string::npos;
            if (mid != std::string::npos && mid + 1 < field.size() - 1) {
                prec = kPostfix;
                return "cb_put(" + expr(part->obj) + ", " + field.substr(1, mid - 1) + ", " + field.substr(mid + 1, field.size() - mid - 2) + ", " + expr(a->value) + ")";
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
            if (address || (number && (!want || is_ptr(want)))) return expr(a->target, kUnary) + " = cb_cast<std::remove_reference_t<decltype(" + expr(a->target) + ")>>(" + expr(a->value) + ")";
        }
        return expr(a->target, kUnary) + " " + a->op.value_or("") + "= " + (a->op ? expr(a->value, kAssign) : coerced(a->value, type_of(a->target), kAssign));
    }
    if (const auto* c = ir::get<ir::Cond>(e)) {
        prec = kCond;
        return expr(c->cond, kCond + 1) + " ? " + expr(c->then, kAssign) + " : " + expr(c->orelse, kCond);
    }
    if (ir::is<ir::Cast>(e)) {
        std::string t = cast_text(e);
        prec = t.starts_with("static_cast<") || t.starts_with("reinterpret_cast<") ? kPostfix : kUnary;
        if (t == "nullptr") prec = kPrimary;
        return t;
    }
    if (const auto* c = ir::get<ir::Call>(e)) {
        prec = kPostfix;
        std::string a = args_text(c->args);
        if (!c->sym) {   // through an expression: a function by name (the decompiler's call of a function) or a pointer
            if (const auto* nm = ir::get<ir::Name>(c->target); nm != nullptr && nm->sym && nm->sym->kind == ir::SymKind::Function) {
                // (an argument of the other kind of word than the function takes -- a pointer for a number, a number for a pointer -- is converted)
                if (const auto fn = function_by_name_.find(nm->sym->name); fn != function_by_name_.end()) {
                    const auto& params = ir::get<ir::MethodDecl>(fn->second)->params;
                    std::string adapted;
                    // (arguments past the function's parameters: registers the engine took for arguments the function never reads)
                    for (std::size_t i = 0; i < c->args.size() && i < params.size(); ++i) {
                        std::string one = expr(c->args[i], kAssign + 1);
                        TypeP at = c->args[i]->type;
                        if (!at)
                            if (const auto* an = ir::get<ir::Name>(c->args[i]); an != nullptr && an->sym) at = an->sym->type ? an->sym->type : local_types_[an->sym->name];
                        if (i < params.size()) {
                            const TypeP pt = ir::get<ir::Param>(params[i])->type;
                            const bool arg_ptr = at && (is_ptr(at) || std::holds_alternative<ir::ArrayType>(at->body));
                            const bool param_ptr = pt && (is_ptr(pt) || is_fnptr(pt));
                            if (at && pt && (arg_ptr != param_ptr || (arg_ptr && param_ptr && !(*at == *pt))))
                                one = "reinterpret_cast<" + type_text(pt) + ">(" + one + ")";
                        }
                        adapted += (i ? ", " : "") + one;
                    }
                    for (std::size_t i = c->args.size(); i < params.size(); ++i) adapted += (i ? ", " : "") + std::string("0");   // (an argument the engine saw no register for)
                    return nm->sym->name + "(" + adapted + ")";
                }
                if ((nm->sym->name == "memcpy" || nm->sym->name == "memmove" || nm->sym->name == "memset") && !c->args.empty()) {
                    std::string adapted;
                    for (std::size_t i = 0; i < c->args.size(); ++i)
                        adapted += (i ? ", " : "") + (i == 0 || (i == 1 && nm->sym->name != "memset") ? "cb_ptr(" + expr(c->args[i]) + ")" : expr(c->args[i], kAssign + 1));
                    return nm->sym->name + "(" + adapted + ")";
                }
                return nm->sym->name + "(" + a + ")";
            }
            return expr(c->target, kPostfix) + "(" + a + ")";
        }
        const std::string name = c->sym->name;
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
        if (name == "cb_vcall") {
            std::string targs = c->typeargs.empty() ? "void" : (std::holds_alternative<TypeP>(c->typeargs[0]) ? type_text(std::get<TypeP>(c->typeargs[0])) : "void");
            return "cb_vcall<" + targs + ">(" + a + ")";
        }
        if ((name == "memcpy" || name == "memmove" || name == "memset") && !c->args.empty()) {   // (the places are numbers or pointers of any type: cb_ptr takes either)
            std::string adapted;
            for (std::size_t i = 0; i < c->args.size(); ++i)
                adapted += (i ? ", " : "") + (i == 0 || (i == 1 && name != "memset") ? "cb_ptr(" + expr(c->args[i]) + ")" : expr(c->args[i], kAssign + 1));
            prec = kPostfix;
            return name + "(" + adapted + ")";
        }
        const std::string qualified = c->form == ir::CallForm::Direct && c->sym->owner ? "::" + *c->sym->owner + "::" + name : name;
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
        const std::string a = args_text(n->args);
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
    decline(std::string("expression ") + std::string(ir::kind_name(*e)));
}

Output Writer::run() {
    collect_units();
    line("// A C++ program recovered from its binary: the classes from its run-time type information, their members from the code.");
    line("#include <cstddef>");
    line("#include <cstdint>");
    line("#include <cstdio>");
    line("#include <cstdlib>");
    line("#include <cstring>");
    line("#include <limits>");
    line("#include <new>");
    line("#include <type_traits>");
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
        line("#include <stdexcept>");
        line("#include <string>");
        line("#include <vector>");
    }
    blank();
    line("// a number from a pointer or from a number: the cast that fits the operand (reinterpret_cast refuses a number from a number)");
    line("template <class To, class From> To cb_cast(From value) {");
    line("    if constexpr (std::is_pointer_v<From> || std::is_pointer_v<To>) return reinterpret_cast<To>(value);");
    line("    else return static_cast<To>(value);");
    line("}");
    blank();
    {   // the engine's joins of two pieces of a value (CONCAT44(high, low): the high piece's bytes, then the low's)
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
    line("// bytes of a value (the engine's x._1_7_): `bytes` bytes of it from byte `from`");
    line("template <class T> std::uint64_t cb_part(T value, unsigned from, unsigned bytes) {");
    line("    std::uint64_t whole;");
    line("    if constexpr (std::is_pointer_v<T>) whole = reinterpret_cast<std::uintptr_t>(value); else whole = static_cast<std::uint64_t>(value);");
    line("    return (whole >> (8 * from)) & (bytes >= 8 ? ~0ull : ((1ull << (8 * bytes)) - 1));");
    line("}");
    blank();
    line("// a store into bytes of a variable (the engine's x._0_1_ = v)");
    line("template <class T, class V> void cb_put(T& target, unsigned from, unsigned bytes, V value) {");
    line("    std::uint64_t whole;");
    line("    if constexpr (std::is_pointer_v<T>) whole = reinterpret_cast<std::uintptr_t>(target); else whole = static_cast<std::uint64_t>(target);");
    line("    const std::uint64_t mask = (bytes >= 8 ? ~0ull : ((1ull << (8 * bytes)) - 1)) << (8 * from);");
    line("    std::uint64_t piece;");
    line("    if constexpr (std::is_pointer_v<V>) piece = reinterpret_cast<std::uintptr_t>(value); else piece = static_cast<std::uint64_t>(value);");
    line("    whole = (whole & ~mask) | ((piece << (8 * from)) & mask);");
    line("    if constexpr (std::is_pointer_v<T>) target = reinterpret_cast<T>(static_cast<std::uintptr_t>(whole)); else target = static_cast<T>(whole);");
    line("}");
    blank();
    line("// a pointer as the number it is, for a comparison with a number");
    line("template <class T> auto cb_num(T value) { if constexpr (std::is_pointer_v<T>) return reinterpret_cast<std::uintptr_t>(value); else return value; }");
    blank();
    line("// an address given as a number or as a pointer of any type, for the library's functions of memory");
    line("struct cb_address {");
    line("    const void* where;");
    line("    template <class T> operator T*() const { return const_cast<T*>(static_cast<const T*>(where)); }");
    line("};");
    line("inline cb_address cb_ptr(std::uint64_t number) { return {reinterpret_cast<const void*>(static_cast<std::uintptr_t>(number))}; }");
    line("inline cb_address cb_ptr(const void* pointer) { return {pointer}; }");
    blank();
    bool vcall = false;
    for (Node* n : functions_) for (Node* x : ir::walk(n)) if (const auto* c = ir::get<ir::Call>(x)) vcall = vcall || (c->sym && c->sym->name == "cb_vcall");
    for (Node* n : classes_) for (Node* x : ir::walk(n)) if (const auto* c = ir::get<ir::Call>(x)) vcall = vcall || (c->sym && c->sym->name == "cb_vcall");
    if (vcall) {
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
    for (Node* n : ordered) {
        write_class(n);
        blank();
    }
    for (Node* n : globals_) write_global(n);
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
    return {std::move(out_), std::move(declined_), std::move(spans_)};
}

}  // namespace

Output write(std::span<Node* const> units, const Options& options) { return Writer(units, options).run(); }

}  // namespace cb::translate::cpp17tree::native
