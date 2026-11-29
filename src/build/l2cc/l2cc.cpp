#include "build/l2cc/l2cc.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <set>
#include <stdexcept>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <string_view>
#include <variant>

#include "core/fs.hpp"
#include "decompile/period16.hpp"
#include "translate/l2.hpp"
#include "translate/native_l2.hpp"

namespace cb::build::l2cc {

namespace ir = translate::ir;
using x86cc::AssignOp;
using x86cc::BinaryOp;
using x86cc::BodyBuilder;
using x86cc::IntType;
using x86cc::Next;
using x86cc::Target;
using x86cc::UnaryOp;

namespace lower {   // (named: the unity batches put other files' helpers of the same names beside these)

const ir::MethodDecl* method_of(const ir::Node* function) { return ir::get<ir::MethodDecl>(function); }

std::string_view name_of(const ir::MethodDecl& m) {
    if (m.name) return *m.name;
    return m.sym ? std::string_view(m.sym->name) : std::string_view();
}

const ir::PrimType* prim_of(const ir::TypeP& type) {
    return type ? std::get_if<ir::PrimType>(&type->body) : nullptr;
}

// The C spelling of a scalar type on the target, for a head written here: its width decides (16-bit int and 32-bit long on wcc,
// 32-bit int on wcc386).
std::optional<std::string_view> c_type(const ir::TypeP& type, Target target) {
    if (type && std::holds_alternative<ir::VoidType>(type->body)) return "void";
    const ir::PrimType* p = prim_of(type);
    if (p == nullptr) return std::nullopt;
    const bool wide_int = target == Target::i386;
    switch (p->prim) {
        case ir::Prim::I8: return "signed char";
        case ir::Prim::U8: return "unsigned char";
        case ir::Prim::I16: return wide_int ? "short" : "int";
        case ir::Prim::U16: return wide_int ? "unsigned short" : "unsigned int";
        case ir::Prim::I32: return wide_int ? "int" : "long";
        case ir::Prim::U32: return wide_int ? "unsigned int" : "unsigned long";
        case ir::Prim::I64: return "long long";
        case ir::Prim::U64: return "unsigned long long";
        default: return std::nullopt;
    }
}

// ---- literals

// A literal as C reads its text: the digits' value, whether a `-` comes first (C's unary minus on the literal), and the type
// the scanner gives it (front/scan/cscan.cpp: decimal int, long, long long; hexadecimal and octal also the unsigned ones; the
// suffixes).
struct Literal {
    bool negative = false;
    std::uint64_t value = 0;
    IntType type = IntType::Int;
};

// The text the C back end writes for a literal: its own spelling (every literal of a decompiler's document has one).
std::optional<std::string> literal_text(const ir::Lit& lit) {
    if (lit.text) return *lit.text;
    if (const auto* b = std::get_if<bool>(&lit.value)) return std::string(*b ? "true" : "false");
    std::uint64_t m = 0;
    bool neg = false;
    if (const auto* i = std::get_if<std::int64_t>(&lit.value)) {
        neg = *i < 0;
        m = neg ? static_cast<std::uint64_t>(-(*i + 1)) + 1 : static_cast<std::uint64_t>(*i);
    } else if (const auto* u = std::get_if<std::uint64_t>(&lit.value)) {
        m = *u;
    } else {
        return std::nullopt;
    }
    return std::string(neg ? "-" : "") + std::to_string(m);   // (a tree made by hand: decimal, as its C is written)
}

// A number as the scanner reads its spelling (a `-` first: C's unary minus on it).
std::optional<Literal> number(std::string_view t, Target target) {
    Literal out;
    if (!t.empty() && t.front() == '-') {
        out.negative = true;
        t.remove_prefix(1);
    }
    bool unsigned_suffix = false;
    int longs = 0;
    while (!t.empty()) {
        const char c = t.back();
        if (c == 'u' || c == 'U') {
            unsigned_suffix = true;
        } else if (c == 'l' || c == 'L') {
            ++longs;
        } else {
            break;
        }
        t.remove_suffix(1);
    }
    if (t.empty()) return std::nullopt;
    int base = 10;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        base = 16;
        t.remove_prefix(2);
    } else if (t.size() > 1 && t[0] == '0') {
        base = 8;
        t.remove_prefix(1);
    }
    std::uint64_t v = 0;
    for (const char c : t) {
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return std::nullopt;
        if (d >= base) return std::nullopt;
        if (v > (std::numeric_limits<std::uint64_t>::max() - static_cast<std::uint64_t>(d)) / static_cast<std::uint64_t>(base)) return std::nullopt;
        v = v * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(d);
    }
    out.value = v;
    const std::uint64_t int_max = target == Target::i386 ? 0x7FFFFFFF : 0x7FFF;
    const std::uint64_t uint_max = target == Target::i386 ? 0xFFFFFFFF : 0xFFFF;
    const bool may_signed = !unsigned_suffix;
    const bool may_unsigned = unsigned_suffix || base != 10;
    // (the scanner's ladder: int and unsigned only without an L, long and unsigned long without LL, then the long longs)
    auto typed = [&](IntType type) {
        out.type = type;
        return out;
    };
    if (longs == 0) {
        if (may_signed && v <= int_max) return typed(IntType::Int);
        if (may_unsigned && v <= uint_max) return typed(IntType::UInt);
    }
    if (longs <= 1) {
        if (may_signed && v <= 0x7FFFFFFF) return typed(IntType::Long);
        if (may_unsigned && v <= 0xFFFFFFFF) return typed(IntType::ULong);
    }
    if (may_signed && v <= 0x7FFFFFFFFFFFFFFF) return typed(IntType::LongLong);
    return typed(IntType::ULongLong);
}

std::optional<Literal> literal(const ir::Lit& lit, Target target) {
    const auto text = literal_text(lit);
    if (!text) return std::nullopt;
    const std::string_view t = *text;
    Literal out;
    if (t == "true" || t == "false") {   // (the unit's macros: 1 and 0)
        out.value = t == "true" ? 1 : 0;
        return out;
    }
    if (t.size() >= 3 && t.front() == '\'' && t.back() == '\'') {   // a character: an int of its code (ConstLeaf's TYP_CHAR)
        const auto* code = std::get_if<std::int64_t>(&lit.value);
        if (code == nullptr || *code < 0 || *code > 0x7F) return std::nullopt;
        out.value = static_cast<std::uint64_t>(*code);
        return out;
    }
    return number(t, target);
}

// ---- operators

std::optional<BinaryOp> binary_op(std::string_view op) {
    static constexpr std::pair<std::string_view, BinaryOp> ops[] = {
        {"+", BinaryOp::Add}, {"-", BinaryOp::Sub}, {"*", BinaryOp::Mul}, {"/", BinaryOp::Div}, {"%", BinaryOp::Rem},
        {"<<", BinaryOp::Shl}, {">>", BinaryOp::Shr}, {"&", BinaryOp::And}, {"|", BinaryOp::Or}, {"^", BinaryOp::Xor},
        {"==", BinaryOp::Eq}, {"!=", BinaryOp::Ne}, {"<", BinaryOp::Lt}, {"<=", BinaryOp::Le}, {">", BinaryOp::Gt},
        {">=", BinaryOp::Ge},
    };
    for (const auto& [text, value] : ops)
        if (text == op) return value;
    return std::nullopt;
}

std::optional<AssignOp> assign_op(const std::optional<std::string>& op) {
    if (!op || op->empty() || *op == "=") return AssignOp::Set;
    std::string_view o = *op;
    if (o.size() > 1 && o.back() == '=') o.remove_suffix(1);
    static constexpr std::pair<std::string_view, AssignOp> ops[] = {
        {"+", AssignOp::Add}, {"-", AssignOp::Sub}, {"*", AssignOp::Mul}, {"/", AssignOp::Div}, {"%", AssignOp::Rem},
        {"<<", AssignOp::Shl}, {">>", AssignOp::Shr}, {"&", AssignOp::And}, {"|", AssignOp::Or}, {"^", AssignOp::Xor},
    };
    for (const auto& [text, value] : ops)
        if (text == o) return value;
    return std::nullopt;
}

std::optional<UnaryOp> unary_op(const ir::Unary& u) {
    if (u.postfix) {
        if (u.op == "++") return UnaryOp::PostInc;
        if (u.op == "--") return UnaryOp::PostDec;
        return std::nullopt;
    }
    static constexpr std::pair<std::string_view, UnaryOp> ops[] = {
        {"*", UnaryOp::Deref}, {"&", UnaryOp::Address}, {"!", UnaryOp::Not}, {"-", UnaryOp::Neg}, {"~", UnaryOp::Complement},
        {"+", UnaryOp::Plus}, {"++", UnaryOp::PreInc}, {"--", UnaryOp::PreDec},
    };
    for (const auto& [text, value] : ops)
        if (text == u.op) return value;
    return std::nullopt;
}

// ---- the statements as the C back end lays them out

// The statements of a body, in order: the list, or the statements of its one Block.
std::vector<const ir::Node*> body_statements(const ir::Suite& suite) {
    const std::vector<ir::Node*> top = ir::statements(suite);
    if (top.size() == 1) {
        if (const auto* b = ir::get<ir::Block>(top.front())) return {b->stmts.begin(), b->stmts.end()};
    }
    return {top.begin(), top.end()};
}

// What of a list the text holds: a Block's statements in its place (the writer writes a Block without braces), and nothing for
// a Local (declared at the function's top), a Comment or an Empty.
void flatten(const std::vector<const ir::Node*>& in, std::vector<const ir::Node*>& out) {
    for (const ir::Node* s : in) {
        if (s == nullptr || ir::get<ir::Local>(s) || ir::get<ir::Comment>(s) || ir::get<ir::Empty>(s)) continue;
        if (const auto* b = ir::get<ir::Block>(s)) {
            flatten({b->stmts.begin(), b->stmts.end()}, out);
            continue;
        }
        out.push_back(s);
    }
}

std::vector<const ir::Node*> shown(const ir::Suite& suite) {
    std::vector<const ir::Node*> out;
    const std::vector<ir::Node*> all = ir::statements(suite);
    flatten({all.begin(), all.end()}, out);
    return out;
}

bool is_jump(const ir::Node* n) { return ir::get<ir::Goto>(n) || ir::get<ir::Break>(n) || ir::get<ir::Continue>(n); }

// An If whose then-branch the writer writes bare: a single jump (the writer then writes no else).
const ir::Node* bare_then(const ir::If& s) {
    if (const auto* one = std::get_if<ir::Node*>(&s.then); one != nullptr && *one != nullptr && is_jump(*one)) return *one;
    return nullptr;
}

const ir::Node* stmt_expr(const ir::Node* p) {
    const auto* e = ir::get<ir::ExprStmt>(p);
    return e != nullptr ? e->expr : p;
}

// ---- what the C back end's passes wrote otherwise than the tree spells it (Unit::handed), by node: an expression written as other
// text, a cast's type, a statement left out, the lines written before or after a statement

struct Hand {
    std::unordered_map<const ir::Node*, std::string> text, cast;
    std::unordered_set<const ir::Node*> gone;
    std::unordered_map<const ir::Node*, std::vector<std::string>> before, after;
    std::size_t entries = 0, placed = 0;   // the gone statements and the lines: how many, and how many the lowering placed
    std::string wrong;                     // a place that is not the tree's node: the function is declined

    const std::string* text_of(const ir::Node* n) const {
        const auto it = text.find(n);
        return it == text.end() ? nullptr : &it->second;
    }
    const std::string* cast_of(const ir::Node* n) const {
        const auto it = cast.find(n);
        return it == cast.end() ? nullptr : &it->second;
    }
    std::size_t size() const { return text.size() + cast.size() + entries; }
};

Hand hand_of(const ir::Node* function, const std::vector<translate::native_l2::Handed>& handed, bool period16) {
    Hand h;
    if (handed.empty()) return h;
    const std::vector<ir::Node*> order = translate::native_l2::handed_order(const_cast<ir::Node*>(function));
    for (const translate::native_l2::Handed& e : handed) {
        if (e.at >= order.size() || ir::kind_name(*order[e.at]) != e.node) {
            h.wrong = "a node the C back end's passes marked that is not the tree's";
            return h;
        }
        const ir::Node* n = order[e.at];
        std::string t = period16 ? decompile::period16::text(e.text) : e.text;
        if (e.what == "text") {
            h.text[n] = std::move(t);
        } else if (e.what == "cast") {
            h.cast[n] = std::move(t);
        } else if (e.what == "gone") {
            h.gone.insert(n);
            ++h.entries;
        } else if (e.what == "before" || e.what == "after") {
            (e.what == "before" ? h.before : h.after)[n].push_back(std::move(t));
            ++h.entries;
        } else {
            h.wrong = "a mark of the C back end's passes not known here: " + e.what;
            return h;
        }
    }
    return h;
}

// A literal the decompiler spelled by a name the header defines (calls16: the SDK's constants, `GMEM_MOVEABLE | GMEM_ZEROINIT`): its
// text is read as C, as the text path's preprocessor and parser read it.
bool named_constant(const ir::Lit& lit) {
    if (!lit.text || lit.text->empty()) return false;
    const char c = lit.text->front();
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// A text of C as tokens (white space left out), as the scanner splits it; none for what is not read here (a string ...).
std::optional<std::vector<x86cc::MacroToken>> c_tokens(std::string_view s) {
    static constexpr std::string_view three[] = {"<<=", ">>="};
    static constexpr std::string_view two[] = {"->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
                                               "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^="};
    auto word_char = [](char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    std::vector<x86cc::MacroToken> out;
    std::size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ++i;
            continue;
        }
        std::size_t n = 0;
        if (word_char(c)) {   // a word or a number (with its suffixes)
            n = 1;
            while (i + n < s.size() && word_char(s[i + n])) ++n;
        } else if (c == '\'') {   // a character: 'x' or '\x'
            n = 1;
            while (i + n < s.size() && s[i + n] != '\'') n += s[i + n] == '\\' ? 2 : 1;
            if (i + n >= s.size()) return std::nullopt;
            ++n;
        } else if (c == '"' || c == '#') {
            return std::nullopt;
        } else {
            for (const std::string_view t : three)
                if (n == 0 && s.substr(i, 3) == t) n = 3;
            for (const std::string_view t : two)
                if (n == 0 && s.substr(i, 2) == t) n = 2;
            if (n == 0) n = 1;
        }
        out.push_back(x86cc::MacroToken{std::string(s.substr(i, n))});
        i += n;
    }
    return out;
}

// ---- what the lowering takes

class Check {
public:
    explicit Check(Target target, const Hand* hand = nullptr) : target_(target), hand_(hand) {}

    std::string expr(const ir::Node* n) {
        if (n == nullptr) return "an absent expression";
        if (hand_ != nullptr && hand_->text_of(n) != nullptr) return "";   // (built from the text the passes gave it)
        if (const auto* name = ir::get<ir::Name>(n)) return name->sym ? "" : "a name with no symbol";
        if (const auto* lit = ir::get<ir::Lit>(n)) {
            if (literal(*lit, target_)) return "";
            return named_constant(*lit) ? "" : "a literal that is not an integer the text spells";
        }
        if (const auto* p = ir::get<ir::Paren>(n)) return expr(p->x);
        if (const auto* b = ir::get<ir::Binary>(n)) {
            if (b->op != "&&" && b->op != "||" && b->op != "," && !binary_op(b->op)) return "the operator " + b->op;
            if (std::string why = expr(b->left); !why.empty()) return why;
            return expr(b->right);
        }
        if (const auto* u = ir::get<ir::Unary>(n)) return unary_op(*u) ? expr(u->x) : "the unary operator " + u->op;
        if (const auto* a = ir::get<ir::Assign>(n)) {
            if (!assign_op(a->op)) return "the assignment " + a->op.value_or("?");
            if (std::string why = expr(a->target); !why.empty()) return why;
            return expr(a->value);
        }
        if (const auto* c = ir::get<ir::Cast>(n)) return n->type ? expr(c->x) : "a cast without a type";
        if (const auto* c = ir::get<ir::Call>(n)) {
            if (c->target == nullptr) return "a call without a target";
            if (std::string why = expr(c->target); !why.empty()) return why;
            for (const ir::Node* a : c->args)
                if (std::string why = expr(a); !why.empty()) return why;
            return "";
        }
        if (const auto* i = ir::get<ir::Index>(n)) {
            const auto idx = ir::statements(i->index);
            if (idx.size() != 1) return "an index of several parts";
            if (std::string why = expr(i->arr); !why.empty()) return why;
            return expr(idx.front());
        }
        if (const auto* s = ir::get<ir::Select>(n)) return s->sym ? expr(s->obj) : "a field with no symbol";
        return std::string("an expression ") + std::string(ir::kind_name(*n));
    }

    std::string stmts(const ir::Suite& suite) {
        for (const ir::Node* s : ir::statements(suite))
            if (std::string why = listed(s); !why.empty()) return why;
        return "";
    }

    // a statement as a list holds it: a Block's statements, a Local without an initial value (declared at the top), a Comment
    std::string listed(const ir::Node* s) {
        if (s == nullptr || ir::get<ir::Comment>(s) || ir::get<ir::Empty>(s)) return "";
        if (hand_ != nullptr && hand_->gone.contains(s)) return "";
        if (const auto* l = ir::get<ir::Local>(s)) return l->init != nullptr ? "a local with an initial value" : "";
        if (const auto* b = ir::get<ir::Block>(s)) {
            for (const ir::Node* inner : b->stmts)
                if (std::string why = listed(inner); !why.empty()) return why;
            return "";
        }
        return stmt(s);
    }

    std::string stmt(const ir::Node* n) {
        if (const auto* r = ir::get<ir::Return>(n)) return r->expr ? expr(r->expr) : "";
        if (const auto* e = ir::get<ir::ExprStmt>(n)) return expr(e->expr);
        if (const auto* s = ir::get<ir::If>(n)) {
            if (std::string why = expr(s->cond); !why.empty()) return why;
            if (bare_then(*s)) return "";
            if (std::string why = stmts(s->then); !why.empty()) return why;
            return stmts(s->orelse);
        }
        if (const auto* s = ir::get<ir::While>(n)) {
            if (std::string why = expr(s->cond); !why.empty()) return why;
            return stmts(s->body);
        }
        if (const auto* s = ir::get<ir::DoWhile>(n)) {
            if (std::string why = expr(s->cond); !why.empty()) return why;
            return stmts(s->body);
        }
        if (const auto* s = ir::get<ir::For>(n)) {
            if (s->init.size() > 1) return "a for with several first parts";
            for (const ir::Node* p : s->init)
                if (std::string why = expr(stmt_expr(p)); !why.empty()) return why;
            if (s->cond != nullptr)
                if (std::string why = expr(s->cond); !why.empty()) return why;
            for (const ir::Node* p : s->update)
                if (std::string why = expr(stmt_expr(p)); !why.empty()) return why;
            return stmts(s->body);
        }
        if (const auto* s = ir::get<ir::Switch>(n)) {
            if (std::string why = expr(s->expr); !why.empty()) return why;
            for (const ir::Node* c : s->cases) {
                const auto* cs = ir::get<ir::Case>(c);
                if (cs == nullptr || !cs->ranges.empty()) return "a case of ranges";
                for (const ir::Node* l : cs->labels)
                    if (!case_value(l)) return "a case label that is not an integer literal";
                if (std::string why = stmts(ir::Suite(cs->body)); !why.empty()) return why;
            }
            return "";
        }
        if (const auto* s = ir::get<ir::Labeled>(n)) return s->label ? stmts(s->body) : "a label without a name";
        if (const auto* g = ir::get<ir::Goto>(n)) return g->label ? "" : "a goto without a label";
        if (ir::get<ir::Break>(n) || ir::get<ir::Continue>(n)) return "";
        return std::string("a statement ") + (n ? std::string(ir::kind_name(*n)) : std::string("null"));
    }

    std::optional<std::int64_t> case_value(const ir::Node* n) {
        bool neg = false;
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "-" && !u->postfix) {
            neg = true;
            n = u->x;
        }
        const auto* lit = ir::get<ir::Lit>(n);
        if (lit == nullptr) return std::nullopt;
        const auto l = literal(*lit, target_);
        if (!l) return std::nullopt;
        const auto v = static_cast<std::int64_t>(l->value);
        return (neg != l->negative) ? -v : v;
    }

private:
    Target target_;
    const Hand* hand_;
};

// ---- macros: a call of one the unit defines (the decompiler's CONCAT22, CARRY2 ..., the period's MAKELONG, a global written as
// a macro) is its replacement list read as C, with each parameter the argument's expression built where the list names it -- the
// calls the parser makes for the text the preprocessor puts in front of it. What the list holds that is not read here (`?:`,
// `sizeof`, strings ...) is an error: the function is declined, never built otherwise.

using Thunk = std::function<BodyBuilder::Value()>;
// Each argument's words as the text gave them, where it was text (a macro called from a list or a handed text): what a parameter
// in a cast's type stands for (`SEG_PTR(T, s)`'s `(T __far *)`); none for an argument built from the tree.
using ArgWords = std::vector<std::optional<std::vector<std::string>>>;

// A cast's type made by the front end from its parts, not read from text: its base (the words `unsigned char`, `void`, a typedef
// name) and the `*`s over it. When the front end cannot make the base without reading it (a macro, a tag ...), the whole text is
// read as before (counted in `read`).
struct TypeCounts {
    std::size_t made = 0, read = 0;
};

BodyBuilder::Type made_type(BodyBuilder& b, std::string_view base, std::size_t stars, std::string_view text, TypeCounts& counts) {
    const bool words = !base.empty() && std::all_of(base.begin(), base.end(), [](char c) {
        return c == ' ' || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    });
    if (words) {
        if (std::optional<BodyBuilder::Type> t = b.base_type(base)) {
            for (std::size_t i = 0; i < stars; ++i) *t = b.pointer_to(*t);
            ++counts.made;
            return *t;
        }
    }
    ++counts.read;
    return b.type(text);
}   // an argument, built each time the list names its parameter

class Macros {
public:
    explicit Macros(BodyBuilder& b) : b_(b) {}

    // The macro of that name, or nothing (asked once of the builder for each name). While one expands, its own name is not one.
    const x86cc::Macro* find(const std::string& name) {
        if (expanding_.contains(name)) return nullptr;
        auto it = known_.find(name);
        if (it == known_.end()) it = known_.emplace(name, b_.macro(name)).first;
        return it->second ? &*it->second : nullptr;
    }

    BodyBuilder::Value expand(const std::string& name, const x86cc::Macro& m, std::vector<Thunk> args, Target target,
                              const ArgWords& words = {});

    BodyBuilder& builder() { return b_; }
    TypeCounts types;   // the casts' types made from their parts, and read from their text

private:
    BodyBuilder& b_;
    std::map<std::string, std::optional<x86cc::Macro>, std::less<>> known_;
    std::set<std::string, std::less<>> expanding_;
};

// One replacement list read as an expression (C's precedence: the operators the builder has).
class MacroParser {
public:
    MacroParser(Macros& macros, const std::vector<x86cc::MacroToken>& tokens, std::size_t from, std::size_t to,
                const std::vector<Thunk>& args, Target target, const ArgWords* words = nullptr)
        : m_(macros), b_(macros.builder()), t_(tokens), at_(from), end_(to), args_(args), target_(target), words_(words) {}

    BodyBuilder::Value whole() {
        BodyBuilder::Value v = comma();
        if (at_ != end_) throw std::runtime_error("a macro's list read only in part");
        return v;
    }

private:
    bool word(std::size_t i, std::string_view w) const { return i < end_ && t_[i].param < 0 && t_[i].text == w; }
    bool next_is(std::string_view w) const { return word(at_, w); }
    void expect(std::string_view w) {
        if (!next_is(w)) throw std::runtime_error("a macro's list without its " + std::string(w));
        ++at_;
    }

    BodyBuilder::Value comma() {
        BodyBuilder::Value v = assignment();
        while (next_is(",")) {
            ++at_;
            v = b_.comma(v, assignment());
        }
        return v;
    }

    // `x = y`, `x += y` ... (right to left)
    BodyBuilder::Value assignment() {
        BodyBuilder::Value left = binary(0);
        if (at_ == end_ || t_[at_].param >= 0) return left;
        const std::string& t = t_[at_].text;
        if (t.empty() || t.back() != '=' || t == "==" || t == "!=" || t == "<=" || t == ">=") return left;
        const std::optional<AssignOp> op = assign_op(t);
        if (!op) return left;
        ++at_;
        const BodyBuilder::Value right = assignment();
        return b_.assign(*op, left, right);
    }

    static int precedence(std::string_view op) {
        static constexpr std::pair<std::string_view, int> ops[] = {
            {"||", 1}, {"&&", 2}, {"|", 3}, {"^", 4}, {"&", 5}, {"==", 6}, {"!=", 6}, {"<", 7}, {">", 7}, {"<=", 7}, {">=", 7},
            {"<<", 8}, {">>", 8}, {"+", 9}, {"-", 9}, {"*", 10}, {"/", 10}, {"%", 10},
        };
        for (const auto& [text, p] : ops)
            if (text == op) return p;
        return -1;
    }

    // the binary operators of at least `least`'s precedence, left to right, each reduced when one of no higher precedence follows
    BodyBuilder::Value binary(int least) {
        BodyBuilder::Value left = unary();
        for (;;) {
            if (at_ == end_ || t_[at_].param >= 0) return left;
            const std::string op = t_[at_].text;
            const int p = precedence(op);
            if (p < 0 || p < least) return left;
            ++at_;
            if (op == "&&" || op == "||") {
                const BodyBuilder::Logic l = b_.logical_left(op == "&&", left);
                left = b_.logical(l, binary(p + 1));
            } else {
                const BodyBuilder::Value right = binary(p + 1);
                left = b_.binary(*binary_op(op), left, right);
            }
        }
    }

    static bool type_word(std::string_view t) {
        if (t.empty()) return false;
        if (t == "*") return true;
        const char c = t.front();
        return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    // The words a token stands for: its own, or a parameter's argument as the text gave it; none when that argument is no text.
    std::optional<std::vector<std::string>> words_of(const x86cc::MacroToken& t) const {
        if (t.param < 0) return std::vector<std::string>{t.text};
        if (words_ == nullptr || static_cast<std::size_t>(t.param) >= words_->size()) return std::nullopt;
        return (*words_)[static_cast<std::size_t>(t.param)];
    }

    bool type_word(const x86cc::MacroToken& t) const {
        const auto w = words_of(t);
        return w && !w->empty() && std::all_of(w->begin(), w->end(), [](const std::string& x) { return type_word(std::string_view(x)); });
    }

    // `(` at at_: a cast's type when what it holds is words (and `*`) and an operand follows its `)`; its `)` then, else none
    std::optional<std::size_t> cast_close() const {
        std::size_t i = at_ + 1;
        // (a parameter only in the base, beside a word of the list's own: `(T *)` is a type, `(a)` and `(a * b)` are operands)
        bool own = false, star = false;
        while (i < end_ && type_word(t_[i])) {
            if (t_[i].param >= 0 && star) return std::nullopt;
            star |= t_[i].param < 0 && t_[i].text == "*";
            own |= t_[i++].param < 0;
        }
        if (!own) return std::nullopt;
        if (i == at_ + 1 || !word(i, ")") || t_[at_ + 1].text == "*") return std::nullopt;
        const std::size_t after = i + 1;
        if (after >= end_) return std::nullopt;
        const x86cc::MacroToken& n = t_[after];
        if (n.param >= 0) return i;
        if (n.text == "(" || n.text == "-" || n.text == "~" || n.text == "!" || n.text == "*" || n.text == "&" || n.text == "+") return i;
        const char c = n.text.front();
        if (c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return i;
        return std::nullopt;
    }

    BodyBuilder::Value unary() {
        if (at_ == end_) throw std::runtime_error("a macro's list ends in an operator");
        const x86cc::MacroToken& t = t_[at_];
        if (t.param < 0) {
            static constexpr std::pair<std::string_view, UnaryOp> ops[] = {
                {"*", UnaryOp::Deref}, {"&", UnaryOp::Address}, {"!", UnaryOp::Not}, {"-", UnaryOp::Neg},
                {"~", UnaryOp::Complement}, {"+", UnaryOp::Plus}, {"++", UnaryOp::PreInc}, {"--", UnaryOp::PreDec},
            };
            for (const auto& [text, op] : ops) {
                if (t.text == text) {
                    ++at_;
                    return b_.unary(op, unary());
                }
            }
            if (t.text == "(") {
                if (const auto close = cast_close()) {
                    std::string type, base;
                    std::size_t stars = 0;
                    for (std::size_t i = at_ + 1; i < *close; ++i) {
                        const std::optional<std::vector<std::string>> given = words_of(t_[i]);   // (a parameter: its argument's words)
                        for (const std::string& w : *given) {
                            type += (type.empty() ? "" : " ") + w;
                            if (w == "*") ++stars;
                            else if (stars == 0) base += (base.empty() ? "" : " ") + w;
                            else base = "*";   // (a word after a `*`: read as text)
                        }
                    }
                    at_ = *close + 1;
                    const BodyBuilder::Type ty = made_type(b_, base, stars, type, m_.types);   // (the type is made first)
                    return b_.cast(ty, unary());
                }
            }
        }
        return postfix(primary());
    }

    BodyBuilder::Value postfix(BodyBuilder::Value v) {
        for (;;) {
            if (next_is("[")) {
                ++at_;
                v = b_.index(v, comma());
                expect("]");
            } else if (next_is(".") || next_is("->")) {
                const bool arrow = t_[at_].text == "->";
                ++at_;
                if (at_ == end_ || t_[at_].param >= 0) throw std::runtime_error("a macro's field without a name");
                v = b_.member(v, t_[at_++].text, arrow);
            } else if (next_is("++") || next_is("--")) {
                v = b_.unary(t_[at_++].text == "++" ? UnaryOp::PostInc : UnaryOp::PostDec, v);
            } else {
                return v;
            }
        }
    }

    // The arguments of a call in the list, from its `(` (at_ past it) to its `)`: each a range of tokens.
    std::vector<std::pair<std::size_t, std::size_t>> arguments() {
        std::vector<std::pair<std::size_t, std::size_t>> out;
        std::size_t from = at_;
        int depth = 0;
        for (; at_ < end_; ++at_) {
            const x86cc::MacroToken& t = t_[at_];
            if (t.param >= 0) continue;
            if (t.text == "(" || t.text == "[") ++depth;
            else if ((t.text == ")" || t.text == "]") && depth > 0) --depth;
            else if (t.text == ")") break;
            else if (t.text == "," && depth == 0) {
                out.emplace_back(from, at_);
                from = at_ + 1;
            }
        }
        if (at_ == end_) throw std::runtime_error("a macro's call without its )");
        if (at_ > from || !out.empty()) out.emplace_back(from, at_);
        ++at_;
        return out;
    }

    BodyBuilder::Value primary() {
        const x86cc::MacroToken& t = t_[at_];
        if (t.param >= 0) {
            ++at_;
            if (static_cast<std::size_t>(t.param) >= args_.size()) throw std::runtime_error("a macro's parameter not given");
            return args_[static_cast<std::size_t>(t.param)]();
        }
        if (t.text == "(") {
            ++at_;
            const BodyBuilder::Value v = comma();
            expect(")");
            return v;
        }
        const char c = t.text.front();
        if (c == '\'') {   // a character: an int of its code, as the scanner gives it
            const std::string_view q = std::string_view(t.text).substr(1, t.text.size() - 2);
            if (q.size() != 1 || static_cast<unsigned char>(q[0]) > 0x7F) throw std::runtime_error("a character " + t.text);
            ++at_;
            return b_.integer(static_cast<std::uint64_t>(q[0]), IntType::Int);
        }
        if (c >= '0' && c <= '9') {
            const auto l = number(t.text, target_);
            if (!l) throw std::runtime_error("a macro's number " + t.text);
            ++at_;
            return b_.integer(l->value, l->type);
        }
        if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) throw std::runtime_error("a macro's token " + t.text);
        const std::string id = t.text;
        ++at_;
        const bool called = next_is("(");
        if (const x86cc::Macro* inner = m_.find(id); inner != nullptr && (inner->params < 0 || called)) {
            std::vector<Thunk> args;
            ArgWords words;
            if (inner->params >= 0) {
                ++at_;
                for (const auto& [from, to] : arguments()) {
                    args.push_back([this, from, to] { return MacroParser(m_, t_, from, to, args_, target_, words_).whole(); });
                    std::optional<std::vector<std::string>> given = std::vector<std::string>{};
                    for (std::size_t k = from; k < to && given; ++k) {
                        const auto w = words_of(t_[k]);
                        if (w) given->insert(given->end(), w->begin(), w->end());
                        else given.reset();
                    }
                    words.push_back(std::move(given));
                }
            }
            return m_.expand(id, *inner, std::move(args), target_, words);
        }
        const BodyBuilder::Value fn = b_.name(id, called);
        if (!called) return fn;
        ++at_;
        const auto ranges = arguments();
        const BodyBuilder::Value call = b_.call_start(fn, !ranges.empty());
        if (ranges.empty()) return call;
        for (std::size_t i = 0; i + 1 < ranges.size(); ++i) b_.call_arg(MacroParser(m_, t_, ranges[i].first, ranges[i].second, args_, target_, words_).whole());
        return b_.call_end(MacroParser(m_, t_, ranges.back().first, ranges.back().second, args_, target_, words_).whole());
    }

    Macros& m_;
    BodyBuilder& b_;
    const std::vector<x86cc::MacroToken>& t_;
    std::size_t at_, end_;
    const std::vector<Thunk>& args_;
    Target target_;
    const ArgWords* words_;
};

BodyBuilder::Value Macros::expand(const std::string& name, const x86cc::Macro& m, std::vector<Thunk> args, Target target,
                                  const ArgWords& words) {
    const std::size_t want = m.params < 0 ? 0 : static_cast<std::size_t>(m.params);
    if (args.size() != want) throw std::runtime_error(name + " called with " + std::to_string(args.size()) + " arguments");
    if (m.body.empty()) throw std::runtime_error(name + " stands for nothing");
    // An argument is the caller's text: the macros it names are those the call site could name (MK_FP(MK_FP(s, o), 2)), not hidden by
    // the list that expands around it.
    for (Thunk& arg : args) {
        arg = [this, outer = expanding_, inner = std::move(arg)] {
            std::set<std::string, std::less<>> held = outer;
            struct Back {
                std::set<std::string, std::less<>>& set;
                std::set<std::string, std::less<>> saved;
                ~Back() { set = std::move(saved); }
            } back{expanding_, std::move(expanding_)};
            expanding_ = std::move(held);
            return inner();
        };
    }
    expanding_.insert(name);
    struct Done {
        std::set<std::string, std::less<>>& set;
        const std::string& name;
        ~Done() { set.erase(name); }
    } done{expanding_, name};
    return MacroParser(*this, m.body, 0, m.body.size(), args, target, &words).whole();
}

// ---- the lowering: the builder's calls in the order of the text the C back end writes

class Lowering {
public:
    Lowering(BodyBuilder& b, Target target, const translate::native_l2::Library& lib, bool period16, Hand* hand, const Words* words)
        : b_(b), target_(target), lib_(lib), period16_(period16), hand_(hand), words_(words != nullptr && !words->empty() ? words : nullptr),
          macros_(b) {}

    void body(const ir::MethodDecl& m) {
        list(shown(m.body), Next::CloseBrace);
        if (hand_ != nullptr && hand_->placed != hand_->entries)   // (a statement the passes left out or wrote beside, not reached here)
            throw std::runtime_error("a statement the C back end's passes marked where the lowering does not place it");
    }
    const TypeCounts& types() const { return macros_.types; }

private:
    // The statements of a list as written: those the passes left out are not, the lines they wrote before or after one are.
    void list(const std::vector<const ir::Node*>& stmts, Next after) {
        if (hand_ == nullptr) {
            for (std::size_t i = 0; i < stmts.size(); ++i) stmt(stmts[i], i + 1 == stmts.size() ? after : Next::Statement);
            return;
        }
        struct Item {
            const ir::Node* node = nullptr;
            const std::string* line = nullptr;
        };
        std::vector<Item> items;
        for (const ir::Node* s : stmts) {
            if (hand_->gone.contains(s)) {
                ++hand_->placed;
                continue;
            }
            if (const auto it = hand_->before.find(s); it != hand_->before.end())
                for (const std::string& l : it->second) items.push_back({nullptr, &l});
            items.push_back({s, nullptr});
            if (const auto it = hand_->after.find(s); it != hand_->after.end() && ir::get<ir::ExprStmt>(s) != nullptr)   // (the writer's)
                for (const std::string& l : it->second) items.push_back({nullptr, &l});
        }
        for (std::size_t i = 0; i < items.size(); ++i) {
            const Next next = i + 1 == items.size() ? after : Next::Statement;
            if (items[i].line != nullptr) line(*items[i].line, next);
            else stmt(items[i].node, next);
        }
    }

    // A line the passes wrote: an expression's statement (`x = y;`).
    void line(std::string_view text, Next next) {
        while (!text.empty() && (text.back() == ' ' || text.back() == '\n' || text.back() == '\r')) text.remove_suffix(1);
        if (text.empty() || text.back() != ';') throw std::runtime_error("a line the C back end's passes wrote that is not an expression's");
        text.remove_suffix(1);
        b_.statement();
        b_.expression_start();
        b_.expression(from_text(text), next);
        ++hand_->placed;
    }

    // An expression from its text, read as C as a macro's list is; the words the build's text passes wrote otherwise (Unit::words)
    // as they wrote them, unless the text is already theirs (`as_written`).
    BodyBuilder::Value from_text(std::string_view text, bool as_written = false) {
        std::optional<std::vector<x86cc::MacroToken>> tokens = c_tokens(text);
        if (!tokens || tokens->empty()) throw std::runtime_error("a text of the C back end's passes not read here: " + std::string(text));
        if (words_ != nullptr && !as_written) {
            std::vector<x86cc::MacroToken> out;
            out.reserve(tokens->size());
            for (x86cc::MacroToken& t : *tokens) {
                const std::string* w = word(t.text);
                const std::optional<std::vector<x86cc::MacroToken>> by = w != nullptr ? c_tokens(*w) : std::nullopt;
                if (w != nullptr && (!by || by->empty())) throw std::runtime_error("a text of the build's passes not read here: " + *w);
                if (by) out.insert(out.end(), by->begin(), by->end());
                else out.push_back(std::move(t));
            }
            *tokens = std::move(out);
        }
        static const std::vector<Thunk> none;
        return MacroParser(macros_, *tokens, 0, tokens->size(), none, target_).whole();
    }

    // What the build's text passes wrote in place of a word of the tree's text, if anything.
    const std::string* word(std::string_view w) const {
        if (words_ == nullptr) return nullptr;
        const auto it = words_->find(w);
        return it == words_->end() ? nullptr : &it->second;
    }

    // A cast's type from the text the passes wrote it as: made from its words and `*`s where it is only those, read otherwise.
    BodyBuilder::Type type_from_text(const std::string& text) {
        const std::optional<std::vector<x86cc::MacroToken>> tokens = c_tokens(text);
        std::string base;
        std::size_t stars = 0;
        bool words = tokens.has_value() && !tokens->empty();
        if (tokens) {
            for (const x86cc::MacroToken& t : *tokens) {
                const char c = t.text.front();
                if (t.text == "*") ++stars;
                else if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) words = false;
                else if (stars == 0) base += (base.empty() ? "" : " ") + t.text;
                else base = "*";   // (a word after a `*`: read as text)
            }
        }
        if (!words) base.clear();
        return made_type(b_, base, stars, text, macros_.types);
    }

    // `{ ... }` and what follows it
    void braced(const ir::Suite& suite, Next after) {
        b_.statement();
        b_.open();
        list(shown(suite), Next::CloseBrace);
        b_.statement();
        b_.close(after);
    }

    BodyBuilder::Value full(const ir::Node* e) {
        b_.expression_start();
        return expr(e);
    }

    void stmt(const ir::Node* n, Next next) {
        if (const auto* s = ir::get<ir::Labeled>(n)) {
            b_.statement();
            b_.label(*s->label);
            const auto inner = shown(s->body);
            if (inner.empty()) {
                if (next != Next::Statement) {   // (the writer's `;` after a label that ends its list)
                    b_.statement();
                    b_.empty(next);
                }
                return;
            }
            list(inner, next);
            return;
        }
        b_.statement();
        if (const auto* r = ir::get<ir::Return>(n)) {
            if (r->expr != nullptr) {
                b_.return_value(full(r->expr), next);
            } else {
                b_.return_void(next);
            }
        } else if (const auto* e = ir::get<ir::ExprStmt>(n)) {
            b_.expression(full(e->expr), next);
        } else if (const auto* i_ = ir::get<ir::If>(n)) {
            if_stmt(*i_, next);
        } else if (const auto* w_ = ir::get<ir::While>(n)) {
            b_.while_();
            b_.while_cond(full(w_->cond));
            braced(w_->body, next);
        } else if (const auto* d_ = ir::get<ir::DoWhile>(n)) {
            b_.do_();
            braced(d_->body, Next::While);
            b_.do_while(full(d_->cond), next);
        } else if (const auto* f_ = ir::get<ir::For>(n)) {
            b_.for_();
            for (const ir::Node* p : f_->init) b_.for_init(full(stmt_expr(p)));
            b_.for_loop();
            if (f_->cond != nullptr) b_.for_cond(full(f_->cond));
            if (!f_->update.empty()) {
                b_.expression_start();
                BodyBuilder::Value step{};
                for (std::size_t i = 0; i < f_->update.size(); ++i) {
                    const BodyBuilder::Value v = expr(stmt_expr(f_->update[i]));
                    step = i == 0 ? v : b_.comma(step, v);
                }
                b_.for_step(step);
            }
            braced(f_->body, next);
        } else if (const auto* sw = ir::get<ir::Switch>(n)) {
            b_.switch_(full(sw->expr));
            b_.statement();
            b_.open();
            Check check(target_);
            for (std::size_t k = 0; k < sw->cases.size(); ++k) {
                const auto& c = *ir::get<ir::Case>(sw->cases[k]);
                if (c.is_default) {
                    b_.statement();
                    b_.default_();
                } else {
                    for (const ir::Node* l : c.labels) {
                        b_.statement();
                        b_.case_(*check.case_value(l));
                    }
                }
                list(shown(ir::Suite(c.body)), k + 1 == sw->cases.size() ? Next::CloseBrace : Next::Statement);
            }
            b_.statement();
            b_.close(next);
        } else if (const auto* g = ir::get<ir::Goto>(n)) {
            b_.goto_(*g->label, next);
        } else if (ir::get<ir::Break>(n)) {
            b_.break_(next);
        } else if (ir::get<ir::Continue>(n)) {
            b_.continue_(next);
        }
    }

    // `if (c) jump;`, `if (c) { } else if ...`, `if (c) { } else { }`
    void if_stmt(const ir::If& s, Next next) {
        b_.if_(full(s.cond));
        if (const ir::Node* jump = bare_then(s)) {
            stmt(jump, next);
            return;
        }
        const bool has_else = ir::present(s.orelse);
        b_.statement();
        b_.open();
        list(shown(s.then), Next::CloseBrace);
        b_.statement();
        b_.close(has_else ? Next::Else : next);
        if (!has_else) return;
        const auto all = ir::statements(s.orelse);
        if (all.size() == 1) {
            if (const auto* inner = ir::get<ir::If>(all.front())) {   // `else if`
                b_.statement();
                if_stmt(*inner, next);
                return;
            }
        }
        braced(s.orelse, next);
    }

    BodyBuilder::Value expr(const ir::Node* n) {
        if (hand_ != nullptr)
            if (const std::string* text = hand_->text_of(n)) return from_text(*text);   // (as the passes wrote it)
        if (const auto* name = ir::get<ir::Name>(n)) {
            if (const std::string* w = word(name->sym->name)) return from_text(*w, true);   // (as the build's passes wrote it)
            if (const x86cc::Macro* m = macros_.find(name->sym->name); m != nullptr && m->params < 0)   // (a global written as a macro)
                return macros_.expand(name->sym->name, *m, {}, target_);
            return b_.name(name->sym->name);
        }
        if (const auto* lit = ir::get<ir::Lit>(n)) {
            if (words_ != nullptr)
                if (const auto spelled = literal_text(*lit))
                    if (const std::string* w = word(*spelled)) return from_text(*w, true);
            if (!literal(*lit, target_)) return from_text(*lit->text);   // (a constant the header names: LZERROR_BADINHANDLE ...)
            const Literal l = *literal(*lit, target_);
            const BodyBuilder::Value v = b_.integer(l.value, l.type);
            return l.negative ? b_.unary(UnaryOp::Neg, v) : v;
        }
        if (const auto* p = ir::get<ir::Paren>(n)) return expr(p->x);
        if (const auto* bin = ir::get<ir::Binary>(n)) {
            const BodyBuilder::Value left = expr(bin->left);
            if (bin->op == "&&" || bin->op == "||") {
                const BodyBuilder::Logic l = b_.logical_left(bin->op == "&&", left);
                return b_.logical(l, expr(bin->right));
            }
            const BodyBuilder::Value right = expr(bin->right);
            if (bin->op == ",") return b_.comma(left, right);
            return b_.binary(*binary_op(bin->op), left, right);
        }
        if (const auto* u = ir::get<ir::Unary>(n)) return b_.unary(*unary_op(*u), expr(u->x));
        if (const auto* a = ir::get<ir::Assign>(n)) {
            const BodyBuilder::Value target = expr(a->target);
            const BodyBuilder::Value value = expr(a->value);
            return b_.assign(*assign_op(a->op), target, value);
        }
        if (const auto* c = ir::get<ir::Cast>(n)) {
            const std::string* written = hand_ != nullptr ? hand_->cast_of(n) : nullptr;
            const BodyBuilder::Type type = written != nullptr ? type_from_text(*written) : cast_type(n->type);   // (the type is made first)
            return b_.cast(type, expr(c->x));
        }
        if (const auto* c = ir::get<ir::Call>(n)) {
            const auto* callee = ir::get<ir::Name>(c->target);
            std::string function = callee != nullptr ? callee->sym->name : std::string();
            if (const std::string* w = callee != nullptr ? word(function) : nullptr) {   // (a call the build's passes named: `sub_11_1234`)
                if (w->empty() || !std::all_of(w->begin(), w->end(), [](char ch) {
                        return ch == '_' || (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
                    }))
                    throw std::runtime_error("a call the build's passes wrote as other than a name: " + *w);
                function = *w;
            }
            if (callee != nullptr) {
                // (the period's spelling: CONCAT22(hi, lo) is MAKELONG(lo, hi), CONCAT11 MAKEWORD -- decompile/period16)
                std::string called = function;
                std::vector<const ir::Node*> given(c->args.begin(), c->args.end());
                if (period16_ && given.size() == 2 && (called == "CONCAT22" || called == "CONCAT11")) {
                    called = called == "CONCAT22" ? "MAKELONG" : "MAKEWORD";
                    std::swap(given[0], given[1]);
                }
                if (const x86cc::Macro* m = macros_.find(called); m != nullptr && m->params >= 0) {
                    std::vector<Thunk> args;
                    for (const ir::Node* a : given) args.push_back([this, a] { return expr(a); });
                    return macros_.expand(called, *m, std::move(args), target_);
                }
            }
            const BodyBuilder::Value fn = callee != nullptr ? b_.name(function, true) : expr(c->target);
            const BodyBuilder::Value call = b_.call_start(fn, !c->args.empty());
            if (c->args.empty()) return call;
            for (std::size_t i = 0; i + 1 < c->args.size(); ++i) b_.call_arg(expr(c->args[i]));
            return b_.call_end(expr(c->args.back()));
        }
        if (const auto* i = ir::get<ir::Index>(n)) {
            const BodyBuilder::Value arr = expr(i->arr);
            return b_.index(arr, expr(ir::statements(i->index).front()));
        }
        const auto* s = ir::get<ir::Select>(n);
        const auto* through = ir::get<ir::Unary>(s->obj);
        const bool arrow = through != nullptr && through->op == "*" && !through->postfix;
        return b_.member(expr(arrow ? through->x : s->obj), s->sym->name, arrow);
    }

    // A cast's type from the tree: its pointers (each `*` the C back end writes for a PtrType, one for a function pointer: `code *`)
    // over the base the back end names; read from the text where the text is not that (an array, a function's type spelled out).
    BodyBuilder::Type cast_type(const ir::TypeP& type) {
        std::size_t stars = 0;
        for (const ir::Type* t = type.get(); t != nullptr;) {
            if (const auto* p = std::get_if<ir::PtrType>(&t->body)) {
                ++stars;
                t = p->to.get();
            } else {
                if (std::holds_alternative<ir::FnPtrType>(t->body)) ++stars;
                break;
            }
        }
        const std::string text = period16_ ? decompile::period16::text(type_text(type)) : type_text(type);
        std::string_view base = text;
        for (std::size_t i = 0; i < stars; ++i) {
            while (!base.empty() && base.back() == ' ') base.remove_suffix(1);
            if (base.empty() || base.back() != '*') {
                base = {};
                break;
            }
            base.remove_suffix(1);
        }
        while (!base.empty() && base.back() == ' ') base.remove_suffix(1);
        return made_type(b_, base, stars, text, macros_.types);
    }

    // A cast's type as the C back end writes it (asked once for each type: the answer goes through its JSON entry)
    std::string type_text(const ir::TypeP& type) {
        struct Hash {
            std::size_t operator()(const ir::TypeP& t) const { return t ? t->hash() : 0; }
        };
        static std::mutex lock;
        static std::unordered_map<ir::TypeP, std::string, Hash> known;   // (TypeP's == compares what the types say)
        {
            std::lock_guard hold(lock);
            if (const auto it = known.find(type); it != known.end()) return it->second;
        }
        std::string text = lib_.type_text(translate::l2::type_to_json(type));
        std::lock_guard hold(lock);
        return known.emplace(type, std::move(text)).first->second;
    }

    BodyBuilder& b_;
    Target target_;
    const translate::native_l2::Library& lib_;
    bool period16_;
    Hand* hand_;
    const Words* words_;
    Macros macros_;
};

// The unit's functions, given to the front end by name.
class Bodies final : public x86cc::BodySource {
public:
    Bodies(const Unit& unit, Target target)
        : target_(target), period16_(unit.period16), lib_(translate::native_l2::Library::builtin()) {
        for (const ir::Node* f : unit.functions) {
            const std::string name(name_of(*method_of(f)));
            by_name_.emplace(name, method_of(f));
            if (const auto it = unit.handed.find(name); it != unit.handed.end() && !it->second.empty())
                hands_.emplace(name, hand_of(f, it->second, period16_));
            if (const auto it = unit.words.find(name); it != unit.words.end() && !it->second.empty()) words_.emplace(name, &it->second);
        }
    }

    bool gives(std::string_view function) const override { return by_name_.find(std::string(function)) != by_name_.end(); }

    void build(std::string_view function, BodyBuilder& builder) override {
        const ir::MethodDecl& m = *by_name_.at(std::string(function));
        Hand* hand = nullptr;
        if (const auto it = hands_.find(std::string(function)); it != hands_.end()) {
            hand = &it->second;
            handed_ += hand->size();
        }
        try {
            const auto words = words_.find(function);
            Lowering lowering(builder, target_, lib_, period16_, hand, words != words_.end() ? words->second : nullptr);
            try {
                lowering.body(m);
            } catch (...) {
                types_made_ += lowering.types().made;
                types_read_ += lowering.types().read;
                throw;
            }
            types_made_ += lowering.types().made;
            types_read_ += lowering.types().read;
        } catch (const std::exception& e) {   // (the type of a cast the C back end does not write)
            if (failed_.empty()) failed_ = std::string(function) + ": " + e.what();
        }
        if (builder.failed() && failed_.empty()) failed_ = std::string(function) + ": " + builder.why();
    }

    const std::string& failed() const { return failed_; }
    std::size_t types_made() const { return types_made_; }
    std::size_t types_read() const { return types_read_; }
    std::size_t handed() const { return handed_; }

private:
    Target target_;
    bool period16_;
    translate::native_l2::Library lib_;
    std::map<std::string, const ir::MethodDecl*, std::less<>> by_name_;
    std::map<std::string, Hand, std::less<>> hands_;
    std::map<std::string, const Words*, std::less<>> words_;
    std::string failed_;
    std::size_t types_made_ = 0, types_read_ = 0, handed_ = 0;
};

}  // namespace lower

using lower::method_of;
using lower::name_of;

std::string declines(const ir::Node* function, Target target, const std::vector<translate::native_l2::Handed>* handed) {
    const ir::MethodDecl* m = method_of(function);
    if (m == nullptr) return "not a function";
    if (handed == nullptr || handed->empty()) return lower::Check(target).stmts(m->body);
    const lower::Hand hand = lower::hand_of(function, *handed, false);
    if (!hand.wrong.empty()) return hand.wrong;
    return lower::Check(target, &hand).stmts(m->body);
}

std::string head(const ir::Node* function, Target target) {
    const ir::MethodDecl* m = method_of(function);
    if (m == nullptr) return "";
    const auto ret = lower::c_type(m->ret, target);
    if (!ret) return "";
    std::string out = std::string(*ret) + " " + std::string(name_of(*m)) + "(";
    if (m->params.empty()) out += "void";
    for (std::size_t i = 0; i < m->params.size(); ++i) {
        const auto* p = ir::get<ir::Param>(m->params[i]);
        if (p == nullptr || !p->sym) return "";
        const auto type = lower::c_type(p->type ? p->type : p->sym->type, target);
        if (!type || *type == "void") return "";
        if (i > 0) out += ", ";
        out += std::string(*type) + " " + p->sym->name;
    }
    return out + ")";
}

Result compile(Target target, const Unit& unit, const std::string& file, const std::vector<std::string>& args,
               const std::filesystem::path& folder, const std::map<std::string, std::string>& environment) {
    Result result;
    for (const ir::Node* f : unit.functions) {
        const auto given = unit.handed.find(name_of(*method_of(f)));
        std::string why = declines(f, target, given != unit.handed.end() ? &given->second : nullptr);
        if (why.empty() && !unit.definitions.contains(name_of(*method_of(f))) && head(f, target).empty()) why = "a type in its signature";
        if (!why.empty()) {
            const ir::MethodDecl* m = method_of(f);
            result.declined.push_back((m ? std::string(name_of(*m)) : std::string("?")) + ": " + why);
        }
    }
    if (!result.declined.empty()) return result;
    result.text = unit.header;
    for (const ir::Node* f : unit.functions) {
        const auto given = unit.definitions.find(name_of(*method_of(f)));
        result.text += given != unit.definitions.end() ? given->second : head(f, target) + " {}\n";
    }
    fs::write_text(folder / file, result.text);
    lower::Bodies bodies(unit, target);
    std::vector<std::string> all = args;
    all.push_back(file);
    result.run = x86cc::compile(target, all, folder, environment, &bodies);
    result.failed = bodies.failed();
    result.types_made = bodies.types_made();
    result.types_read = bodies.types_read();
    result.handed = bodies.handed();
    return result;
}

}  // namespace cb::build::l2cc
