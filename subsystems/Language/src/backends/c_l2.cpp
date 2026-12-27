#include "translate/backends/c_l2.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <vector>

#include "core/error.hpp"

namespace cb::translate::backends::c_l2 {

namespace {

std::string_view prim_name(ir::Prim p) {
    switch (p) {
        case ir::Prim::Bool:
        case ir::Prim::U8: return "unsigned char";
        case ir::Prim::I8: return "signed char";
        case ir::Prim::I16: return "short";
        case ir::Prim::I32: return "int";
        case ir::Prim::I64: return "long long";
        case ir::Prim::U16: return "unsigned short";
        case ir::Prim::U32: return "unsigned int";
        case ir::Prim::U64: return "unsigned long long";
        case ir::Prim::F32: return "float";
        case ir::Prim::F64: return "double";
        case ir::Prim::F80: return "long double";
        case ir::Prim::Char: return "char";
    }
    return "int";
}

struct Writer {
    std::string out;
    int level = 0;

    [[noreturn]] static void refuse(const std::string& what) { throw Error("C has no words for this: " + what); }

    // A declaration of `name` (or, with none, the type alone): `void (*name)(int)`, `char name[4]`.
    std::string declare(const ir::TypeP& t, std::string name) {
        if (!t) refuse("a value without a type");
        const auto with = [&](std::string base) { return name.empty() ? base : base + (name.starts_with('*') ? " " : " ") + name; };
        if (const auto* p = std::get_if<ir::PrimType>(&t->body)) return with(std::string(prim_name(p->prim)));
        if (std::holds_alternative<ir::VoidType>(t->body)) return with("void");
        if (const auto* c = std::get_if<ir::ClassType>(&t->body)) return with(c->name);
        if (const auto* p = std::get_if<ir::PtrType>(&t->body)) {
            const bool array = std::holds_alternative<ir::ArrayType>(p->to->body);
            return declare(p->to, array ? "(*" + name + ")" : "*" + name);
        }
        if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) return declare(a->elem, name + "[" + (a->count ? std::to_string(*a->count) : "") + "]");
        if (const auto* f = std::get_if<ir::FnPtrType>(&t->body)) {
            const auto& fn = std::get<ir::FnType>(f->fn->body);
            return declare(fn.result.type, "(*" + name + ")(" + params(fn) + ")");
        }
        refuse("the type " + std::string(t->kind()));
    }
    std::string params(const ir::FnType& f) {
        std::string s;
        for (const ir::FnParam& p : f.params) s += (s.empty() ? "" : ", ") + declare(p.type, "");
        return s.empty() ? "void" : s;
    }

    static std::string text_of(const std::string& s) {
        std::string r = "\"";
        std::size_t width = 0;
        bool octal = false;
        for (const char ch : s) {
            const auto c = static_cast<unsigned char>(ch);
            if (width >= 400) {   // (a line of C has its limits)
                r += "\"\n    \"";
                width = 0;
            }
            std::string one;
            if (c == '"' || c == '\\') one = {'\\', ch};
            else if (c == '\n') one = "\\n";
            else if (c == '\t') one = "\\t";
            else if (c < 32 || c >= 127 || c == '?') one = c == '?' ? "\\?" : std::format("\\{:03o}", c);
            else one = ch;
            (void)octal;
            r += one;
            width += one.size();
        }
        return r + "\"";
    }
    std::string literal(const ir::Lit& l, const ir::TypeP& t) {
        if (const auto* s = std::get_if<std::string>(&l.value)) return text_of(*s);
        if (const auto* b = std::get_if<bool>(&l.value)) return *b ? "1" : "0";
        if (const auto* d = std::get_if<double>(&l.value)) {
            const bool single = t && t->is_prim() && std::get<ir::PrimType>(t->body).prim == ir::Prim::F32;
            char text[64];
            const auto end = std::to_chars(text, text + sizeof text, *d).ptr;
            std::string s(text, end);
            if (s.find_first_of(".en") == std::string::npos) s += ".0";
            if (single) s = "(float)" + s;
            return s.starts_with('-') || single ? "(" + s + ")" : s;
        }
        const ir::Prim p = t && t->is_prim() ? std::get<ir::PrimType>(t->body).prim : ir::Prim::I32;
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return std::to_string(*u) + "ULL";
        const std::int64_t v = std::get<std::int64_t>(l.value);
        if (p == ir::Prim::U64) return std::to_string(static_cast<std::uint64_t>(v)) + "ULL";
        if (p == ir::Prim::U32) return std::to_string(static_cast<std::uint32_t>(v)) + "U";
        const char* tail = p == ir::Prim::I64 ? "LL" : "";
        if (v == std::numeric_limits<std::int64_t>::min()) return "(-9223372036854775807LL - 1)";
        if (p == ir::Prim::I32 && v == std::numeric_limits<std::int32_t>::min()) return "(-2147483647 - 1)";
        return v < 0 ? "(" + std::to_string(v) + tail + ")" : std::to_string(v) + tail;
    }

    // Whether what is written for a node holds together without brackets, after `*` or before `.`
    static bool postfix(const ir::Node* n) {
        return ir::get<ir::Name>(n) != nullptr || ir::get<ir::Lit>(n) != nullptr || ir::get<ir::Select>(n) != nullptr || ir::get<ir::Index>(n) != nullptr || ir::get<ir::Call>(n) != nullptr || ir::get<ir::SizeOf>(n) != nullptr;
    }
    std::string tight(const ir::Node* n) {
        const std::string s = expression(n);
        return postfix(n) ? s : "(" + s + ")";
    }
    std::string operand(const ir::Node* n) {   // of a binary operator
        const std::string s = expression(n);
        return ir::get<ir::Binary>(n) != nullptr || ir::get<ir::Cond>(n) != nullptr || ir::get<ir::Assign>(n) != nullptr ? "(" + s + ")" : s;
    }
    std::string expression(const ir::Node* n) {
        if (n == nullptr) refuse("a missing value");
        if (const auto* x = ir::get<ir::Name>(n)) return x->sym->name;
        if (const auto* x = ir::get<ir::Lit>(n)) return literal(*x, n->type);
        if (const auto* x = ir::get<ir::Select>(n)) {
            if (const auto* u = ir::get<ir::Unary>(x->obj); u != nullptr && u->op == "*") return tight(u->x) + "->" + x->sym->name;
            return tight(x->obj) + "." + x->sym->name;
        }
        if (const auto* x = ir::get<ir::Index>(n)) {
            const auto* one = std::get_if<ir::Node*>(&x->index);
            if (one == nullptr) refuse("an index of several values");
            return tight(x->arr) + "[" + expression(*one) + "]";
        }
        if (const auto* x = ir::get<ir::Unary>(n)) {
            const std::string of = ir::get<ir::Unary>(x->x) != nullptr && x->op != "*" && x->op != "&" ? "(" + expression(x->x) + ")" : postfix(x->x) || ir::get<ir::Unary>(x->x) != nullptr ? expression(x->x) : "(" + expression(x->x) + ")";
            return x->op + of;
        }
        if (const auto* x = ir::get<ir::Binary>(n)) return operand(x->left) + " " + x->op + " " + operand(x->right);
        if (const auto* x = ir::get<ir::Assign>(n)) return expression(x->target) + " " + x->op.value_or("") + "= " + expression(x->value);
        if (const auto* x = ir::get<ir::Cast>(n)) return "(" + declare(n->type, "") + ")" + (postfix(x->x) || ir::get<ir::Cast>(x->x) != nullptr || ir::get<ir::Unary>(x->x) != nullptr ? expression(x->x) : "(" + expression(x->x) + ")");
        if (const auto* x = ir::get<ir::Cond>(n)) return operand(x->cond) + " ? " + operand(x->then) + " : " + operand(x->orelse);
        if (const auto* x = ir::get<ir::SizeOf>(n)) return "sizeof(" + declare(x->of, "") + ")";
        if (const auto* x = ir::get<ir::Call>(n)) {
            std::string s = x->form == ir::CallForm::Indirect ? tight(x->target) : x->sym->name;
            s += "(";
            for (std::size_t i = 0; i < x->args.size(); ++i) s += (i > 0 ? ", " : "") + expression(x->args[i]);
            return s + ")";
        }
        if (const auto* x = ir::get<ir::NewArray>(n)) {   // the values a variable begins with
            std::string s = "{";
            for (std::size_t i = 0; i < x->init.size(); ++i) s += (i > 0 ? ", " : "") + expression(x->init[i]);
            return s + "}";
        }
        refuse("an expression of its kind");
    }

    void line(const std::string& s) {
        out.append(static_cast<std::size_t>(level) * 4, ' ');
        out += s;
        out += '\n';
    }
    void suite(const ir::Suite& s) {
        ++level;
        if (const auto* one = std::get_if<ir::Node*>(&s)) {
            if (*one != nullptr) statement(*one);
        } else
            for (const ir::Node* n : std::get<std::vector<ir::Node*>>(s)) statement(n);
        --level;
    }
    static bool empty(const ir::Suite& s) {
        if (const auto* one = std::get_if<ir::Node*>(&s)) return *one == nullptr;
        return std::get<std::vector<ir::Node*>>(s).empty();
    }
    void statement(const ir::Node* n) {
        if (const auto* x = ir::get<ir::ExprStmt>(n)) return line(expression(x->expr) + ";");
        if (const auto* x = ir::get<ir::Local>(n)) return line(declare(x->type, x->sym->name) + (x->init != nullptr ? " = " + expression(x->init) : "") + ";");
        if (const auto* x = ir::get<ir::Return>(n)) return line(x->expr != nullptr ? "return " + expression(x->expr) + ";" : "return;");
        if (const auto* x = ir::get<ir::Goto>(n)) return line("goto " + x->label.value_or("") + ";");
        if (const auto* x = ir::get<ir::Labeled>(n)) {
            --level;
            line(x->label.value_or("") + ": ;");
            ++level;
            if (!empty(x->body)) {
                --level;
                suite(x->body);
                ++level;
            }
            return;
        }
        if (const auto* x = ir::get<ir::If>(n)) {
            line("if (" + expression(x->cond) + ") {");
            suite(x->then);
            if (!empty(x->orelse)) {
                line("} else {");
                suite(x->orelse);
            }
            return line("}");
        }
        if (const auto* x = ir::get<ir::While>(n)) {
            line("while (" + expression(x->cond) + ") {");
            suite(x->body);
            return line("}");
        }
        if (const auto* x = ir::get<ir::Block>(n)) {
            line("{");
            suite(ir::Suite{x->stmts});
            return line("}");
        }
        refuse("a statement of its kind");
    }

    static std::string words(const std::vector<std::string>& mods) {
        std::string s;
        for (const std::string& m : mods) s += m + " ";
        return s;
    }
    std::string head(const ir::MethodDecl& m) {
        std::string p;
        for (const ir::Node* n : m.params) {
            const auto& x = *ir::get<ir::Param>(n);
            p += (p.empty() ? "" : ", ") + declare(x.type, x.sym->name);
        }
        return words(m.mods) + declare(m.ret, m.name.value_or("") + "(" + (p.empty() ? "void" : p) + ")");
    }
    std::string unit(const ir::Unit& u) {
        for (const std::string& i : u.imports) line("#include \"" + i + "\"");
        line("");
        for (const ir::Node* n : u.types)
            if (const auto* c = ir::get<ir::ClassDecl>(n)) line("typedef " + *c->kind + " " + *c->name + " " + *c->name + ";");
        for (const ir::Node* n : u.types) {
            const auto* c = ir::get<ir::ClassDecl>(n);
            if (c == nullptr) continue;
            line(*c->kind + " " + *c->name + " {");
            ++level;
            for (const ir::Node* m : c->members) {
                const auto* f = ir::get<ir::FieldDecl>(m);
                line(declare(f->type, f->sym->name) + ";");
            }
            --level;
            line("};");
        }
        line("");
        for (const ir::Node* n : u.types)
            if (const auto* m = ir::get<ir::MethodDecl>(n)) line(head(*m) + ";");
        for (const ir::Node* n : u.types)
            if (const auto* f = ir::get<ir::FieldDecl>(n)) line(words(f->mods) + declare(f->type, f->sym->name) + ";");
        line("");
        for (const ir::Node* n : u.types)
            if (const auto* f = ir::get<ir::FieldDecl>(n); f != nullptr && f->init != nullptr) line(words(f->mods) + declare(f->type, f->sym->name) + " = " + expression(f->init) + ";");
        for (const ir::Node* n : u.types) {
            const auto* m = ir::get<ir::MethodDecl>(n);
            if (m == nullptr) continue;
            line("");
            line(head(*m) + " {");
            suite(m->body);
            line("}");
        }
        return std::move(out);
    }
};

}  // namespace

std::string write(const ir::Node& n) {
    const auto* u = ir::get<ir::Unit>(&n);
    if (u == nullptr) throw Error("a C file is written from a unit");
    return Writer{}.unit(*u);
}

}  // namespace cb::translate::backends::c_l2
