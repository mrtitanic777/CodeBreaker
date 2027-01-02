// translate/backends/rust_native.cpp -- Rust from the decompiler's trees (see rust_native.hpp).

#include "translate/backends/rust_native.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <set>

#include "translate/backends/rust_c_internal.hpp"

namespace cb::translate::backends::rust_native {

namespace {

using rust_c::detail::Code, rust_c::detail::Lines, rust_c::detail::Program, rust_c::detail::Writer;
using rust_c::detail::kAdd, rust_c::detail::kAnd, rust_c::detail::kAtom, rust_c::detail::kBitAnd, rust_c::detail::kBitOr, rust_c::detail::kBitXor,
    rust_c::detail::kCast, rust_c::detail::kCmp, rust_c::detail::kLow, rust_c::detail::kMul, rust_c::detail::kOr, rust_c::detail::kShift, rust_c::detail::kUnary;
using rust_c::detail::strip_paren;
using rust_emit::Decline;
using ir::TypeP;

// ---- types -------------------------------------------------------------------------------------------------------------------

const TypeP& rn_byte() {
    static const TypeP t = ir::prim_type(ir::Prim::U8);
    return t;
}

TypeP rn_int(unsigned bits, bool is_signed) {
    switch (bits) {
        case 8: return ir::prim_type(is_signed ? ir::Prim::I8 : ir::Prim::U8);
        case 16: return ir::prim_type(is_signed ? ir::Prim::I16 : ir::Prim::U16);
        case 32: return ir::prim_type(is_signed ? ir::Prim::I32 : ir::Prim::U32);
        case 64: return ir::prim_type(is_signed ? ir::Prim::I64 : ir::Prim::U64);
        default: return ir::class_type(is_signed ? "i128" : "u128");
    }
}

// The integer that holds `bytes` bytes (3: 32 bits).
TypeP rn_holding(std::size_t bytes, bool is_signed) {
    return rn_int(bytes <= 1 ? 8 : bytes <= 2 ? 16 : bytes <= 4 ? 32 : bytes <= 8 ? 64 : 128, is_signed);
}

TypeP rn_bytes(std::size_t count) { return ir::make_type(ir::ArrayType{.elem = rn_byte(), .count = count}); }

const ir::PtrType* rn_ptr(const TypeP& t) { return t ? std::get_if<ir::PtrType>(&t->body) : nullptr; }
const ir::ArrayType* rn_array(const TypeP& t) { return t ? std::get_if<ir::ArrayType>(&t->body) : nullptr; }
const ir::RecordType* rn_record(const TypeP& t) { return t ? std::get_if<ir::RecordType>(&t->body) : nullptr; }
bool rn_void(const TypeP& t) { return !t || std::holds_alternative<ir::VoidType>(t->body); }
bool rn_prim(const TypeP& t, ir::Prim p) {
    const auto* x = t ? std::get_if<ir::PrimType>(&t->body) : nullptr;
    return x != nullptr && x->prim == p;
}
bool rn_bool(const TypeP& t) { return rn_prim(t, ir::Prim::Bool); }
bool rn_float(const TypeP& t) { return rn_prim(t, ir::Prim::F32) || rn_prim(t, ir::Prim::F64); }

// An integer's bits; 0: not one.
unsigned rn_bits(const TypeP& t) {
    if (!t) return 0;
    if (const auto* c = std::get_if<ir::ClassType>(&t->body)) return c->name == "u128" || c->name == "i128" ? 128 : 0;
    const auto* p = std::get_if<ir::PrimType>(&t->body);
    if (p == nullptr) return 0;
    switch (p->prim) {
        case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: return 8;
        case ir::Prim::I16: case ir::Prim::U16: return 16;
        case ir::Prim::I32: case ir::Prim::U32: return 32;
        case ir::Prim::I64: case ir::Prim::U64: return 64;
        default: return 0;
    }
}
bool rn_signed(const TypeP& t) {
    if (const auto* c = std::get_if<ir::ClassType>(&t->body)) return c->name == "i128";
    const auto* p = std::get_if<ir::PrimType>(&t->body);
    if (p == nullptr) return false;
    if (p->prim == ir::Prim::Char) return p->is_signed.value_or(true);
    return p->prim == ir::Prim::I8 || p->prim == ir::Prim::I16 || p->prim == ir::Prim::I32 || p->prim == ir::Prim::I64;
}

// A type as this rule set keeps it: the decompiler's own names (`xunknown8`, `unkuint9`, `code`) as the types they are.
TypeP rn_type(const TypeP& t) {
    if (!t) return t;
    if (const auto* c = std::get_if<ir::ClassType>(&t->body)) {
        const std::string& n = c->name;
        if (n == "u128" || n == "i128") return t;
        if (n == "void") return ir::void_type();
        if (n == "bool") return ir::bool_type();
        if (n == "code" || n == "undefined") return rn_byte();
        if (n == "char") return rn_int(8, true);
        if (n == "float4") return ir::prim_type(ir::Prim::F32);
        if (n == "float8") return ir::prim_type(ir::Prim::F64);
        for (const auto& [stem, is_signed] : {std::pair<std::string_view, bool>{"unkbyte", false}, {"unkuint", false}, {"unkint", true}, {"xunknown", false}, {"undefined", false}, {"uint", false}, {"int", true}}) {
            if (!n.starts_with(stem)) continue;
            std::size_t size = 0;
            const auto read = std::from_chars(n.data() + stem.size(), n.data() + n.size(), size);
            if (read.ec != std::errc() || read.ptr != n.data() + n.size() || size == 0 || size > 4096) break;
            return size <= 16 ? rn_holding(size, is_signed) : rn_bytes(size);
        }
        throw Decline("the type " + n);
    }
    if (const auto* p = std::get_if<ir::PtrType>(&t->body)) return ir::pointer_to(rn_void(p->to) ? rn_byte() : rn_type(p->to));
    if (std::holds_alternative<ir::FnPtrType>(t->body) || std::holds_alternative<ir::FnType>(t->body)) return ir::pointer_to(rn_byte());
    if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) return ir::make_type(ir::ArrayType{.elem = rn_type(a->elem), .count = a->count});
    if (rn_prim(t, ir::Prim::F80)) throw Decline("an 80-bit floating point number");
    return t;
}

// What the tree says an expression is, where it is a type: what its parts are says it better, so one it has no word for is no matter.
TypeP rn_known(const TypeP& t) {
    try {
        return rn_type(t);
    } catch (const Decline&) {
        return TypeP();
    }
}

std::string rn_digits(std::uint64_t v, const ir::Lit* l) {
    if (l != nullptr && l->text && (l->text->starts_with("0x") || l->text->starts_with("0X"))) return std::format("0x{:x}", v);
    return std::to_string(v);
}

// A literal's 64 bits, where it is an integer's.
std::optional<std::int64_t> rn_integer(const ir::Node* e) {
    const auto* l = ir::get<ir::Lit>(strip_paren(e));
    if (l == nullptr) return std::nullopt;
    if (const auto* i = std::get_if<std::int64_t>(&l->value)) return *i;
    if (const auto* u = std::get_if<std::uint64_t>(&l->value)) return static_cast<std::int64_t>(*u);
    if (const auto* b = std::get_if<bool>(&l->value)) return *b ? 1 : 0;
    return std::nullopt;
}

// The characters of a text literal as bytes: the tree holds a byte past 7F as the UTF-8 of its number.
std::string rn_text_bytes(const std::string& s) {
    std::string out;
    for (std::size_t k = 0; k < s.size(); ++k) {
        const auto c = static_cast<unsigned char>(s[k]);
        if ((c == 0xC2 || c == 0xC3) && k + 1 < s.size()) out += static_cast<char>(((c & 3) << 6) | (static_cast<unsigned char>(s[++k]) & 0x3F));
        else out += s[k];
    }
    return out;
}

// The sizes in a helper's name: `SUB84`, `CONCAT115`. Where the digits can be cut in several places, the cut that makes sense of the operation.
bool rn_sizes(std::string_view name, std::string_view stem, std::size_t& a, std::size_t& b) {
    if (!name.starts_with(stem) || name.size() < stem.size() + 2) return false;
    const std::string_view d = name.substr(stem.size());
    if (d.find_first_not_of("0123456789") != std::string_view::npos || d.size() > 4) return false;
    for (std::size_t cut = 1; cut < d.size(); ++cut) {
        if (d[cut] == '0') continue;
        std::from_chars(d.data(), d.data() + cut, a);
        std::from_chars(d.data() + cut, d.data() + d.size(), b);
        if (a > 64 || b > 64) continue;
        if (stem == "SUB" ? b <= a : stem == "CONCAT" ? true : b >= a) return true;
    }
    return false;
}

// ---- what the functions of a program share -----------------------------------------------------------------------------------

struct Signature {
    std::vector<TypeP> params;
    TypeP result;
};

class Shared {
public:
    explicit Shared(const Options& options) : options_(options) {}

    std::string type(const TypeP& t) {
        if (rn_void(t)) return "()";
        if (rn_bool(t)) return "bool";
        if (const unsigned n = rn_bits(t)) return (rn_signed(t) ? "i" : "u") + std::to_string(n);
        if (rn_float(t)) return rn_prim(t, ir::Prim::F32) ? "f32" : "f64";
        if (const auto* p = rn_ptr(t)) return "*mut " + type(p->to);
        if (const auto* a = rn_array(t)) {
            if (!a->count) throw Decline("an array whose length is not known");
            return "[" + type(a->elem) + "; " + std::to_string(*a->count) + "]";
        }
        if (const auto* r = rn_record(t)) return record(*r);
        throw Decline("the type " + ir::to_text(*t));
    }
    std::size_t size(const TypeP& t) {
        if (rn_bool(t)) return 1;
        if (const unsigned n = rn_bits(t)) return n / 8;
        if (rn_float(t)) return rn_prim(t, ir::Prim::F32) ? 4 : 8;
        if (rn_ptr(t) != nullptr) return 8;
        if (const auto* a = rn_array(t)) return a->count.value_or(0) * size(a->elem);
        if (const auto* r = rn_record(t)) return r->size;
        return 0;
    }

    std::string record(const ir::RecordType& r) {
        const std::string name = rust_emit::member_ident(r.name.value_or("record"));
        for (std::size_t k = 0;; ++k) {
            const std::string as = k == 0 ? name : name + "_" + std::to_string(k + 1);
            const auto it = records_.find(as);
            if (it != records_.end() && it->second.type == r) return as;
            if (it != records_.end()) continue;
            records_.emplace(as, Record{r, {}, {}});   // (known before its fields are written: one may point to it)
            std::string text = "#[repr(C, packed)]\n#[derive(Clone, Copy)]\npub struct " + as + " {\n";
            std::uint64_t at = 0;
            for (const ir::RecordField& f : r.fields) {
                if (f.pad) continue;
                const TypeP ft = rn_type(f.type);
                std::string written;
                try {
                    written = type(ft);
                } catch (const Decline&) {   // (only what reads the field is not written)
                }
                // (read by its place where it is used: a field over another, one past the structure's end)
                if (written.empty() || f.offset < at || (r.size != 0 && f.offset + size(ft) > r.size)) {
                    records_.at(as).apart.insert(f.name);
                    continue;
                }
                if (f.offset > at) text += std::format("    pub gap_{:x}: [u8; {}],\n", at, f.offset - at);
                text += "    pub " + rust_emit::member_ident(f.name) + ": " + written + ",\n";
                at = f.offset + size(ft);
            }
            if (at < r.size) text += std::format("    pub gap_{:x}: [u8; {}],\n", at, r.size - at);
            records_.at(as).text = text + "}\n";
            return as;
        }
    }
    // Whether a field of a structure could not be declared as one.
    bool apart(const ir::RecordType& r, const std::string& field) { return records_.at(record(r)).apart.contains(field); }

    // A global's type: as the first function that names it has it.
    TypeP global(const std::string& name, const TypeP& t) {
        const auto [it, made] = globals_.try_emplace(name, t);
        return it->second;
    }
    // A function that is not among the program's: as its first call has it.
    const Signature& outside(const std::string& name, const Signature& s) { return outside_.try_emplace(name, s).first->second; }

    std::string signature(const Signature& s) {
        std::vector<std::string> ps;
        for (const TypeP& p : s.params) ps.push_back(type(p));
        return "unsafe extern \"C\" fn(" + rust_emit::join(ps) + ")" + (rn_void(s.result) ? "" : " -> " + type(s.result));
    }

    std::string text() {
        std::string globals, out;
        for (const auto& [name, t] : globals_) globals += "pub static mut " + rust_emit::member_ident(name) + ": " + type(t) + " = " + first_value(name, t) + ";\n";
        for (const auto& [name, r] : records_)
            if (!r.text.empty()) out += r.text + "\n";
        out += globals + (globals.empty() ? "" : "\n");
        if (!outside_.empty()) {
            out += "extern \"C\" {\n";
            for (const auto& [name, s] : outside_) {
                std::vector<std::string> ps;
                for (std::size_t i = 0; i < s.params.size(); ++i) ps.push_back("a" + std::to_string(i + 1) + ": " + type(s.params[i]));
                out += "    pub fn " + rust_emit::member_ident(name) + "(" + rust_emit::join(ps) + ")" + (rn_void(s.result) ? "" : " -> " + type(s.result)) + ";\n";
            }
            out += "}\n\n";
        }
        out += "/// The bytes of a value as another type.\n"
               "pub unsafe fn bits<A: Copy, B: Copy>(a: A) -> B {\n"
               "    let mut b: B = std::mem::zeroed();\n"
               "    let n = std::cmp::min(std::mem::size_of::<A>(), std::mem::size_of::<B>());\n"
               "    std::ptr::copy_nonoverlapping(std::ptr::addr_of!(a) as *const u8, std::ptr::addr_of_mut!(b) as *mut u8, n);\n"
               "    b\n"
               "}\n";
        return out;
    }

    std::string note(std::uint64_t address) const { return options_.note ? options_.note(address) : std::string(); }

    std::map<std::string, Signature> own;   // the program's functions

private:
    // A global's first value: the program's bytes at the address its name ends in.
    std::string first_value(const std::string& name, const TypeP& t) {
        const std::string zero = "unsafe { std::mem::zeroed() }";
        std::size_t at = name.size();
        while (at > 0 && std::isxdigit(static_cast<unsigned char>(name[at - 1])) != 0) --at;
        std::uint64_t address = 0;
        const std::size_t n = size(t);
        if (!options_.data || name.size() - at < 8 || n == 0 || n > 4096) return zero;
        // (the letters before the digits may be hexadecimal ones too: the address is its last 16 digits or 8)
        const std::size_t digits = name.size() - at >= 16 ? 16 : 8;
        std::from_chars(name.data() + name.size() - digits, name.data() + name.size(), address, 16);
        const std::optional<std::string> bytes = options_.data(address, n);
        if (!bytes || bytes->size() != n || bytes->find_first_not_of('\0') == std::string::npos) return zero;
        std::uint64_t v = 0;
        for (std::size_t k = std::min<std::size_t>(n, 8); k-- > 0;) v = v << 8 | static_cast<unsigned char>((*bytes)[k]);
        if (rn_bits(t) != 0 && rn_bits(t) <= 64) return std::format("0x{:x}{}", v, rn_signed(t) ? "u" + std::to_string(rn_bits(t)) + " as " + type(t) : "");
        if (rn_ptr(t) != nullptr) return std::format("0x{:x}usize as {}", v, type(t));
        std::vector<std::string> items;
        for (const char c : *bytes) items.push_back(std::to_string(static_cast<unsigned char>(c)));
        return std::format("unsafe {{ std::mem::transmute::<[u8; {}], {}>([{}]) }}", n, type(t), rust_emit::join(items));
    }

    const Options& options_;
    struct Record {
        ir::RecordType type;
        std::string text;
        std::set<std::string> apart;   // the fields its text does not have
    };
    std::map<std::string, Record> records_;
    std::map<std::string, TypeP> globals_;
    std::map<std::string, Signature> outside_;
};

// ---- one function -----------------------------------------------------------------------------------------------------------

class NativeWriter final : public Writer {
public:
    NativeWriter(Program& program, const ir::MethodDecl* fn, Shared& shared) : Writer(program, fn), s_(shared) {
        for (const ir::Node* pn : fn->params)
            if (const auto* p = ir::get<ir::Param>(pn); p != nullptr && p->sym) types_[p->sym->name] = rn_type(p->type ? p->type : p->sym->type);
        for (const ir::Node* st : ir::statements(fn->body))
            for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(st)))
                if (const auto* l = ir::get<ir::Local>(x); l != nullptr && l->sym) types_[l->sym->name] = rn_type(l->type ? l->type : l->sym->type);
    }

    Lines function() override {
        try {
            return Writer::function();
        } catch (const Decline&) {
            bool jumps = false;
            for (const ir::Node* st : ir::statements(fn_->body))
                for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(st))) jumps = jumps || ir::is<ir::Goto>(x);
            if (!jumps) throw;
        }
        targets_.clear();
        gotos_.clear();
        labels_ = 0;
        return blocks();
    }
    bool by_blocks() const { return by_blocks_; }

protected:
    std::string head() const override { return "pub unsafe extern \"C\" fn "; }
    std::string type_text(const TypeP& t) const override { return s_.type(rn_type(t)); }

    void local(const ir::Local& k, Lines& out, std::size_t depth) override {
        const TypeP t = types_.at(k.sym->name);
        const std::string first = k.init != nullptr ? as_type(k.init, t) : rn_bits(t) != 0 ? "0" : rn_bool(t) ? "false" : rn_float(t) ? "0.0" : rn_ptr(t) != nullptr ? "std::ptr::null_mut()" : "std::mem::zeroed()";
        out.push_back(rust_emit::indent_of(depth) + "let mut " + local_name(*k.sym) + ": " + s_.type(t) + " = " + first + ";");
    }

    void return_stmt(const ir::Return& k, Lines& out, std::size_t depth) override {
        const std::string in = rust_emit::indent_of(depth);
        if (rn_void(fn_->ret)) {
            if (k.expr != nullptr && !pure(k.expr)) out.push_back(in + simple(k.expr));
            out.push_back(in + "return;");
        } else {
            out.push_back(in + "return " + (k.expr != nullptr ? as_type(k.expr, rn_type(fn_->ret)) : "std::mem::zeroed()") + ";");
        }
    }

    // The instruction that stops a program (`ud2`, after a call that does not come back) is an assignment and a call through it to the decompiler.
    void expr_stmt(const ir::Node* e, Lines& out, std::size_t depth) override {
        const ir::Node* x = strip_paren(e);
        if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && !a->op) {
            const ir::Node* v = strip_paren(a->value);
            while (const auto* c = ir::get<ir::Cast>(v)) v = strip_paren(c->x);
            const auto* call = ir::get<ir::Call>(v);
            const auto* kept = ir::get<ir::Name>(strip_paren(a->target));
            if (call != nullptr && kept != nullptr && kept->sym && callee(*call) == "invalidInstructionException") {
                stops_ = kept->sym->name;
                out.push_back(rust_emit::indent_of(depth) + "unreachable!();");
                return;
            }
        }
        if (const auto* call = ir::get<ir::Call>(x); call != nullptr && !stops_.empty() && call->args.empty() && call->target != nullptr) {
            const ir::Node* at = strip_paren(call->target);
            if (const auto* d = ir::get<ir::Unary>(at); d != nullptr && d->op == "*") at = strip_paren(d->x);
            while (const auto* c = ir::get<ir::Cast>(at)) at = strip_paren(c->x);
            const auto* n = ir::get<ir::Name>(at);
            const bool same = n != nullptr && n->sym && n->sym->name == stops_;
            stops_.clear();
            if (same) return;
        }
        stops_.clear();
        Writer::expr_stmt(e, out, depth);
    }

    std::string unless(const ir::Node* test) override {
        const auto* b = ir::get<ir::Binary>(strip_paren(test));
        if (b != nullptr && (b->op == "==" || b->op == "!=")) return operation(b->op == "==" ? "!=" : "==", b->left, b->right).text;
        return Writer::unless(test);
    }

    // A switch none of whose cases runs on into the next is a match; any other is the C rule set's.
    void switch_stmt(const ir::Switch& k, Lines& out, std::size_t depth) override {
        std::vector<std::vector<ir::Node*>> bodies;
        bool other = false;
        for (std::size_t i = 0; i < k.cases.size(); ++i) {
            const auto* c = ir::get<ir::Case>(k.cases[i]);
            std::vector<ir::Node*> body = c->body;
            while (body.size() == 1 && ir::is<ir::Block>(body[0])) body = ir::get<ir::Block>(body[0])->stmts;
            const ir::Node* last = body.empty() ? nullptr : body.back();
            if (last != nullptr && ir::is<ir::Break>(last)) body.pop_back();
            else if (i + 1 < k.cases.size() && (last == nullptr || !(ir::is<ir::Return>(last) || ir::is<ir::Goto>(last) || ir::is<ir::Continue>(last)))) return Writer::switch_stmt(k, out, depth);
            if (c->is_default && (!c->labels.empty() || !c->ranges.empty()) && i + 1 < k.cases.size()) return Writer::switch_stmt(k, out, depth);
            other = other || c->is_default;
            bodies.push_back(std::move(body));
        }
        const std::string in = rust_emit::indent_of(depth);
        Target t;
        t.label = "'s" + std::to_string(++labels_);
        targets_.push_back(t);
        Lines arms, rest;
        for (std::size_t i = 0; i < k.cases.size(); ++i) {
            const auto* c = ir::get<ir::Case>(k.cases[i]);
            std::vector<std::string> labels;
            if (!c->is_default) {
                for (const ir::Node* l : c->labels) labels.push_back(case_label(l, k));
                for (const auto& [low, high] : c->ranges) labels.push_back(std::to_string(low) + "..=" + std::to_string(high));
                if (labels.empty()) continue;
            }
            Lines& to = c->is_default ? rest : arms;   // (`_` is the last arm, wherever the default stood)
            to.push_back(in + "    " + (c->is_default ? "_" : rust_emit::join(labels, " | ")) + " => {");
            list_range(bodies[i], 0, bodies[i].size(), to, depth + 2);
            to.push_back(in + "    }");
        }
        if (!other) rest.push_back(in + "    _ => {}");
        const bool named = targets_.back().label_used;
        targets_.pop_back();
        out.push_back(in + (named ? t.label + ": { " : "") + "match " + selector(k) + " {");
        for (std::string& line : arms) out.push_back(std::move(line));
        for (std::string& line : rest) out.push_back(std::move(line));
        out.push_back(in + (named ? "} }" : "}"));
    }

    std::string selector(const ir::Switch& k) override {
        const Code c = decay(value(k.expr));
        return rn_bits(c.type) != 0 ? c.text : convert(c, rn_int(64, false)).text;
    }
    std::string case_label(const ir::Node* label, const ir::Switch& k) override {
        const ir::Node* x = strip_paren(label);
        while (const auto* c = ir::get<ir::Cast>(x)) x = strip_paren(c->x);
        const auto v = rn_integer(x);
        if (!v) throw Decline("a case that is not a number");
        const TypeP t = value(k.expr).type;
        return number(*v, rn_bits(t) != 0 ? t : rn_int(64, false), ir::get<ir::Lit>(x)).text;
    }

    std::string simple(const ir::Node* e) override {
        if (const auto* x = ir::get<ir::ExprStmt>(e)) e = x->expr;
        e = strip_paren(e);
        if (const auto* a = ir::get<ir::Assign>(e)) return assign(*a) + ";";
        if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) return step(*u) + ";";
        if (const auto* b = ir::get<ir::Binary>(e); b != nullptr && b->op == ",") return simple(b->left) + " " + simple(b->right);
        if (const auto* c = ir::get<ir::Cast>(e)) return simple(c->x);
        if (const auto* c = ir::get<ir::Call>(e)) {
            const std::string name = callee(*c);
            if (name == "LOCK" || name == "UNLOCK") return "/* " + name + " */";
            return call_of(*c, *e, false).text + ";";
        }
        return "let _ = " + value(e).text + ";";
    }

    Code cond(const ir::Node* e) override {
        const ir::Node* x = strip_paren(e);
        if (const auto v = rn_integer(x)) return Code{*v != 0 ? "true" : "false", ir::bool_type()};
        return truth(value(x));
    }

    Code value(const ir::Node* e) override {
        if (e == nullptr) throw Decline("an expression that is missing");
        e = strip_paren(e);
        if (const auto* l = ir::get<ir::Lit>(e)) return literal_of(*l, rn_known(e->type));
        if (const auto* n = ir::get<ir::Name>(e)) return name_of(*n, rn_known(e->type));
        if (const auto* s = ir::get<ir::Select>(e)) return field(*s, rn_known(e->type));
        if (const auto* i = ir::get<ir::Index>(e)) return element(*i, rn_known(e->type));
        if (const auto* u = ir::get<ir::Unary>(e)) return prefix(*u, rn_known(e->type));
        if (const auto* b = ir::get<ir::Binary>(e)) return operation(b->op, b->left, b->right);
        if (const auto* c = ir::get<ir::Cast>(e)) return cast_of(*c, rn_type(e->type));
        if (const auto* c = ir::get<ir::Call>(e)) return call_of(*c, *e, true);
        if (const auto* a = ir::get<ir::Assign>(e)) {
            const Code lv = value(a->target);
            return Code{"{ " + assign(*a) + "; " + lv.text + " }", lv.type, kLow};
        }
        if (const auto* k = ir::get<ir::Cond>(e)) {
            const Code then = value(k->then), orelse = value(k->orelse), a = decay(then), b = decay(orelse);
            const TypeP t = rn_ptr(a.type) != nullptr ? a.type : rn_ptr(b.type) != nullptr ? b.type : s_.type(a.type) == s_.type(b.type) ? a.type : common(a.type, b.type);
            return Code{"(if " + cond(k->cond).text + " { " + typed(k->then, t, then).text + " } else { " + typed(k->orelse, t, orelse).text + " })", t};
        }
        throw Decline(std::string("a ") + std::string(ir::kind_name(*e)) + " expression");
    }

private:
    // What stands before a `<` or `<<`: Rust reads `x as u32 < y` as the start of a type's arguments.
    std::string before_angle(const Code& c) const {
        const std::size_t as = c.text.rfind(" as ");
        const bool open = c.prec < kUnary && as != std::string::npos && c.text.find_first_of(")]}", as) == std::string::npos;
        return open ? "(" + c.text + ")" : wrap(c, kShift);
    }

    // -- conversions
    static constexpr std::string_view kNull = "std::ptr::null_mut()";
    // A null pointer that is used where it stands has to say what it points to.
    Code said(Code p) {
        if (p.text == kNull && rn_ptr(p.type) != nullptr) p.text = "std::ptr::null_mut::<" + s_.type(rn_ptr(p.type)->to) + ">()";
        return p;
    }
    Code truth(const Code& given) {
        const Code c = said(decay(given));
        if (rn_bool(c.type)) return c;
        if (rn_ptr(c.type) != nullptr) return Code{"!" + wrap(c, kAtom) + ".is_null()", ir::bool_type(), kUnary};
        if (rn_float(c.type)) return Code{wrap(c, kCmp + 1) + " != 0.0", ir::bool_type(), kCmp};
        if (rn_bits(c.type) == 0) throw Decline("a structure tested for truth");
        return Code{wrap(c, kCmp + 1) + " != 0", ir::bool_type(), kCmp};
    }
    // An array used as a value is its address.
    Code decay(const Code& c) {
        const auto* a = rn_array(c.type);
        if (a == nullptr) return c;
        const TypeP to = ir::pointer_to(a->elem);
        // (what a call gives has no place of its own: it is kept until the statement ends)
        if (c.text.ends_with(')') && !c.text.starts_with('*') && !c.text.starts_with("(*")) return Code{"&mut " + c.text + " as *mut " + s_.type(c.type) + " as " + s_.type(to), to, kCast};
        return Code{"std::ptr::addr_of_mut!(" + c.text + ") as " + s_.type(to), to, kCast};
    }
    Code as(const Code& c, const TypeP& to) { return Code{wrap(c, kCast) + " as " + s_.type(to), to, kCast}; }
    Code bits_as(const Code& c, const TypeP& to) { return Code{"bits::<" + s_.type(c.type) + ", " + s_.type(to) + ">(" + c.text + ")", to}; }

    Code convert(const Code& given, const TypeP& to) {
        if (rn_void(to)) return given;
        if (rn_void(given.type)) throw Decline("the value of a call that gives none");
        if (given.text == kNull) {   // (it says nothing of what it points to: of the type it is wanted as)
            if (rn_bits(to) != 0) return number(0, to, nullptr);
            if (rn_ptr(to) != nullptr) return Code{given.text, to};
        }
        if (s_.type(given.type) == s_.type(to)) return Code{given.text, to, given.prec};
        const bool whole = rn_array(to) != nullptr || rn_record(to) != nullptr || rn_record(given.type) != nullptr;
        if (whole || (rn_array(given.type) != nullptr && rn_bits(to) == 128)) return bits_as(given, to);
        const Code c = decay(given);
        if (s_.type(c.type) == s_.type(to)) return c;
        if (rn_bool(to)) return truth(c);
        if (rn_ptr(to) != nullptr) {
            if (rn_ptr(c.type) != nullptr) return as(c, to);
            if (rn_float(c.type)) return convert(bits_of_float(c), to);
            return Code{wrap(rn_bool(c.type) ? as(c, rn_byte()) : c, kCast) + " as usize as " + s_.type(to), to, kCast};
        }
        if (rn_float(to)) {
            if (rn_float(c.type)) return as(c, to);
            if (rn_ptr(c.type) != nullptr) return as(as(c, rn_int(64, false)), to);
            return rn_bool(c.type) ? as(as(c, rn_byte()), to) : as(c, to);
        }
        return as(c, to);
    }
    Code bits_of_float(const Code& c) {
        const bool digits = !c.text.empty() && c.text.find_first_not_of("0123456789.") == std::string::npos;   // (a number alone does not say its type)
        return Code{(digits ? c.text + s_.type(c.type) : wrap(c, kAtom)) + ".to_bits()", rn_int(rn_prim(c.type, ir::Prim::F32) ? 32 : 64, false)};
    }

    Code number(std::int64_t v, const TypeP& t, const ir::Lit* l) {
        const unsigned bits = rn_bits(t);
        std::uint64_t u = static_cast<std::uint64_t>(v);
        if (bits < 64) u &= (std::uint64_t{1} << bits) - 1;
        if (!rn_signed(t)) return Code{rn_digits(u, l), t};
        const bool low = bits >= 64 ? v < 0 : (u >> (bits - 1)) != 0;
        if (!low) return Code{rn_digits(u, l), t};
        const std::uint64_t size = bits >= 64 ? 0 - u : (std::uint64_t{1} << bits) - u;
        return Code{"-" + rn_digits(size, l), t, kUnary};
    }

    // A value where a type is wanted: a number is written as one of that type.
    std::string as_type(const ir::Node* e, const TypeP& to) { return typed(e, to).text; }
    Code typed(const ir::Node* e, const TypeP& to) { return typed(e, to, nullptr); }
    // (`written`: the value as it was written to learn its type. Written again, each level of an expression would double the work: 30 levels, a billion times)
    Code typed(const ir::Node* e, const TypeP& to, const Code& written) { return typed(e, to, &written); }
    Code typed(const ir::Node* e, const TypeP& to, const Code* written) {
        if (const auto v = rn_integer(e)) {
            const auto* l = ir::get<ir::Lit>(strip_paren(e));
            if (rn_bits(to) != 0) return number(*v, to, l);
            if (rn_bool(to)) return Code{*v != 0 ? "true" : "false", to};
            if (rn_ptr(to) != nullptr) {
                if (*v == 0) return Code{std::string(kNull), to};
                return Code{rn_digits(static_cast<std::uint64_t>(*v), l) + "usize as " + s_.type(to), to, kCast};
            }
            if (rn_float(to)) return *v == 0 ? Code{"0.0", to} : Code{std::to_string(*v) + " as " + s_.type(to), to, kCast};
        }
        return convert(written != nullptr ? *written : value(e), to);
    }

    // -- leaves
    Code literal_of(const ir::Lit& l, TypeP t) {
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (!rn_float(t)) t = ir::prim_type(ir::Prim::F64);
            return Code{rust_emit::float_text(*d, rn_prim(t, ir::Prim::F32)), t, *d < 0 ? kUnary : kAtom};
        }
        if (const auto* s = std::get_if<std::string>(&l.value)) {
            if (rn_float(t)) {
                const std::string f = s_.type(t);
                const bool minus = s->starts_with("-");
                const std::string name = minus ? s->substr(1) : *s;
                if (name == "NAN" || name == "INFINITY") return Code{(minus ? "-" : "") + f + "::" + name, t, minus ? kUnary : kAtom};
                double v = 0;
                const auto read = std::from_chars(s->data(), s->data() + s->size(), v);
                if (read.ec != std::errc() || read.ptr != s->data() + s->size()) throw Decline("the number " + *s);
                return Code{rust_emit::float_text(v, rn_prim(t, ir::Prim::F32)), t, v < 0 ? kUnary : kAtom};
            }
            if (rn_ptr(t) == nullptr && rn_array(t) == nullptr && t) throw Decline("the constant " + *s);
            return Code{rust_emit::rs_bytes(rn_text_bytes(*s) + std::string(1, '\0')) + ".as_ptr() as *mut i8", ir::pointer_to(rn_int(8, true)), kCast};
        }
        if (std::holds_alternative<std::monostate>(l.value)) return Code{"std::ptr::null_mut::<u8>()", ir::pointer_to(rn_byte())};
        const std::int64_t v = std::holds_alternative<bool>(l.value) ? std::get<bool>(l.value) : std::holds_alternative<std::int64_t>(l.value) ? std::get<std::int64_t>(l.value) : static_cast<std::int64_t>(std::get<std::uint64_t>(l.value));
        if (rn_bool(t)) return Code{v != 0 ? "true" : "false", t};
        if (rn_ptr(t) != nullptr) return v == 0 ? Code{"std::ptr::null_mut::<" + s_.type(rn_ptr(t)->to) + ">()", t} : Code{rn_digits(static_cast<std::uint64_t>(v), &l) + "usize as " + s_.type(t), t, kCast};
        if (rn_bits(t) == 0) t = v >= INT32_MIN && v <= INT32_MAX ? ir::i32_type() : rn_int(64, std::holds_alternative<std::int64_t>(l.value));
        Code c = number(v, t, &l);
        c.text += s_.type(t);
        return c;
    }

    Code name_of(const ir::Name& n, const TypeP& t) {
        if (!n.sym) throw Decline("a name that means nothing");
        const std::string& name = n.sym->name;
        if (const auto it = types_.find(name); it != types_.end()) return Code{local_name(*n.sym), it->second};
        if (n.sym->kind == ir::SymKind::Function || (n.sym->kind != ir::SymKind::Global && s_.own.contains(name))) {
            if (!s_.own.contains(name)) s_.outside(name, {});
            return Code{p_.function_name(name) + " as *const () as *mut u8", ir::pointer_to(rn_byte()), kCast};
        }
        // (an element of a table: the tree calls the table a local, and its name says where it is)
        const std::size_t ram = name.find("Ram");
        const bool table = ram != std::string::npos && name.size() - ram >= 11 && name.find_first_not_of("0123456789abcdef", ram + 3) == std::string::npos;
        if (n.sym->kind != ir::SymKind::Global && !table) throw Decline("the variable " + name + ", which is not declared");
        if (rn_void(t)) throw Decline("the global " + name + ", whose type is not known");
        const TypeP kept = s_.global(name, t);
        const std::string as = rust_emit::member_ident(name);
        if (s_.type(kept) == s_.type(t)) return Code{as, kept};
        return Code{"*(std::ptr::addr_of_mut!(" + as + ") as *mut " + s_.type(t) + ")", t, kUnary};
    }

    // -- places
    std::string address_of(const ir::Node* place, const Code* written = nullptr) {   // a place's address, as a pointer of whatever type it has
        place = strip_paren(place);
        if (const auto* d = ir::get<ir::Unary>(place); d != nullptr && d->op == "*") return wrap(said(decay(value(d->x))), kCast);
        if (!ir::is<ir::Name>(place) && !ir::is<ir::Select>(place) && !ir::is<ir::Index>(place)) throw Decline("the address of a value that has none");
        return "std::ptr::addr_of_mut!(" + (written != nullptr ? *written : value(place)).text + ")";
    }

    Code field(const ir::Select& s, const TypeP& t) {
        const std::string& name = s.sym->name;
        const ir::Node* object = strip_paren(s.obj);
        // `._4_2_`: two bytes of the object, from its fourth
        std::size_t at = 0, count = 0;
        if (name.size() > 4 && name[0] == '_' && name.back() == '_') {
            const std::size_t mid = name.find('_', 1);
            if (mid != std::string::npos && mid + 1 < name.size()) {
                const char* end = name.data() + name.size() - 1;
                const auto a = std::from_chars(name.data() + 1, name.data() + mid, at), b = std::from_chars(name.data() + mid + 1, end, count);
                if (a.ec != std::errc() || b.ec != std::errc() || b.ptr != end) count = 0;
            }
        }
        // `field_0x8`: bytes no field of the structure covers
        std::optional<Code> written;   // (the object, where it has been written)
        if (name.starts_with("field_0x")) {
            const auto read = std::from_chars(name.data() + 8, name.data() + name.size(), at, 16);
            if (read.ec == std::errc() && read.ptr == name.data() + name.size()) {
                written = value(object);
                bool known = false;
                if (const auto* r = rn_record(written->type))
                    for (const ir::RecordField& f : r->fields) known = known || (!f.pad && f.name == name);
                if (!known) count = rn_void(t) ? 1 : s_.size(t);
            }
        }
        if (count != 0) {
            const TypeP pt = !rn_void(t) && s_.size(t) == count ? t : count == 1 || count == 2 || count == 4 || count == 8 || count == 16 ? rn_holding(count, false) : rn_bytes(count);
            return Code{"*((" + address_of(object, written ? &*written : nullptr) + " as *mut u8).add(" + std::to_string(at) + ") as *mut " + s_.type(pt) + ")", pt, kUnary};
        }
        Code o;
        if (const auto* d = ir::get<ir::Unary>(object); d != nullptr && d->op == "*") {
            const Code p = said(decay(value(d->x)));
            o = Code{"(*" + wrap(p, kUnary) + ")", rn_ptr(p.type) != nullptr ? rn_ptr(p.type)->to : TypeP()};
        } else {
            o = written ? *written : value(object);
        }
        const auto* r = rn_record(o.type);
        if (r == nullptr) throw Decline("the field " + name + " of a value that is no structure");
        for (const ir::RecordField& f : r->fields)
            if (!f.pad && f.name == name) {
                const TypeP ft = rn_type(f.type);
                if (!s_.apart(*r, name)) return Code{wrap(o, kAtom) + "." + rust_emit::member_ident(name), ft};
                return Code{"*((std::ptr::addr_of_mut!(" + o.text + ") as *mut u8).add(" + std::to_string(f.offset) + ") as *mut " + s_.type(ft) + ")", ft, kUnary};
            }
        throw Decline("the field " + name + ", which its structure does not have");
    }

    Code element(const ir::Index& i, const TypeP& t) {
        const auto ix = ir::statements(i.index);
        if (ix.size() != 1) throw Decline("an index with several arguments");
        const Code held = value(i.arr);
        const auto v = rn_integer(ix[0]);
        if (const auto* a = rn_array(held.type)) {
            if (v && *v >= 0 && static_cast<std::uint64_t>(*v) < a->count.value_or(0)) return Code{wrap(held, kAtom) + "[" + std::to_string(*v) + "]", a->elem};
            if (!v) return Code{wrap(held, kAtom) + "[" + wrap(convert(value(ix[0]), rn_int(64, false)), kCast) + " as usize]", a->elem};
        }
        Code from = decay(held);
        if (rn_ptr(from.type) == nullptr) {   // (an address kept as a number: of what the element is)
            if (rn_void(t) || (rn_bits(from.type) == 0 && !rn_float(from.type))) throw Decline("an index into a number");
            from = convert(from, ir::pointer_to(t));
        }
        const Code p = moved(from, ix[0], std::nullopt, false);
        return Code{"*" + wrap(p, kUnary), rn_ptr(p.type)->to, kUnary};
    }

    Code moved(const Code& p, const ir::Node* count, const std::optional<Code>& written, bool back) {   // (`written`: the count, where it has been)
        if (p.text == kNull) return moved(said(p), count, written, back);
        if (const auto v = rn_integer(count)) {
            const std::int64_t n = back ? -*v : *v;
            if (n == 0) return p;
            return Code{wrap(p, kAtom) + (n < 0 ? ".sub(" : ".add(") + rn_digits(static_cast<std::uint64_t>(n < 0 ? -n : n), ir::get<ir::Lit>(strip_paren(count))) + ")", p.type};
        }
        const Code n = written ? *written : decay(value(count));
        const Code by = rn_ptr(n.type) != nullptr || rn_bits(n.type) != 0 ? n : convert(n, rn_int(64, true));
        return Code{wrap(p, kAtom) + ".offset(" + (back ? "-(" : "") + wrap(by, kCast) + " as isize" + (back ? ")" : "") + ")", p.type};
    }

    // -- operators
    TypeP promoted(const TypeP& t) const { return rn_bits(t) >= 32 ? t : ir::i32_type(); }
    TypeP common(const TypeP& a, const TypeP& b) const {
        if (rn_float(a) || rn_float(b)) return ir::prim_type(rn_prim(a, ir::Prim::F64) || rn_prim(b, ir::Prim::F64) || !rn_float(a) || !rn_float(b) ? (rn_float(a) && !rn_float(b) ? std::get<ir::PrimType>(a->body).prim : rn_float(b) && !rn_float(a) ? std::get<ir::PrimType>(b->body).prim : ir::Prim::F64) : ir::Prim::F32);
        const TypeP x = promoted(a), y = promoted(b);
        if (rn_bits(x) != rn_bits(y)) return rn_bits(x) > rn_bits(y) ? x : y;
        return rn_signed(x) ? y : x;
    }

    Code prefix(const ir::Unary& u, const TypeP& t) {
        const std::string& op = u.op;
        if (op == "*") {
            const Code p = said(decay(value(u.x)));
            if (rn_ptr(p.type) != nullptr) return Code{"*" + wrap(p, kUnary), rn_ptr(p.type)->to, kUnary};
            if (rn_void(t)) throw Decline("what a number points to");
            return Code{"*(" + convert(p, ir::pointer_to(t)).text + ")", t, kUnary};
        }
        if (op == "&") {
            const ir::Node* x = strip_paren(u.x);
            if (const auto* n = ir::get<ir::Name>(x); n != nullptr && n->sym && !types_.contains(n->sym->name) && (n->sym->kind == ir::SymKind::Function || s_.own.contains(n->sym->name))) return value(x);
            if (const auto* d = ir::get<ir::Unary>(x); d != nullptr && d->op == "*") return decay(value(d->x));
            const Code place = value(x);
            return Code{address_of(x, &place), ir::pointer_to(place.type)};
        }
        if (op == "!") {
            const Code c = cond(u.x);
            return Code{"!" + wrap(c, kUnary), ir::bool_type(), kUnary};
        }
        if (op == "++" || op == "--") {
            const Code lv = value(u.x);
            return Code{u.postfix ? "{ let was = " + lv.text + "; " + step(u) + "; was }" : "{ " + step(u) + "; " + lv.text + " }", lv.type, kLow};
        }
        Code c = decay(value(u.x));
        if (rn_float(c.type) && op == "-") return Code{"-" + wrap(c, kUnary), c.type, kUnary};
        if (rn_ptr(c.type) != nullptr) c = convert(c, rn_int(64, false));
        if (!rn_bool(c.type) && rn_bits(c.type) == 0) throw Decline("the operator " + op + " on a value that is no number");
        c = convert(c, promoted(c.type));
        if (op == "-") return Code{wrap(c, kAtom) + ".wrapping_neg()", c.type};
        if (op == "~") return Code{"!" + wrap(c, kUnary), c.type, kUnary};
        if (op == "+") return c;
        throw Decline("the operator " + op);
    }

    Code operation(const std::string& op, const ir::Node* left, const ir::Node* right) {
        if (op == ",") {
            const Code r = value(right);
            return Code{"{ " + simple(left) + " " + r.text + " }", r.type, kLow};
        }
        if (op == "&&" || op == "||") {
            const int prec = op == "&&" ? kAnd : kOr;
            return Code{wrap(cond(left), prec) + " " + op + " " + wrap(cond(right), prec + 1), ir::bool_type(), prec};
        }
        const Code left_written = value(left), right_written = value(right);
        Code l = decay(left_written), r = decay(right_written);
        const auto lv = rn_integer(left), rv = rn_integer(right);
        const bool compares = op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
        const bool lp = rn_ptr(l.type) != nullptr, rp = rn_ptr(r.type) != nullptr;
        if (compares) {
            const auto null = [](const ir::Node* e) {
                e = strip_paren(e);
                while (const auto* c = ir::get<ir::Cast>(e)) e = strip_paren(c->x);
                return rn_integer(e) == std::optional<std::int64_t>(0);
            };
            if ((lp || rp) && (op == "==" || op == "!=") && (null(left) || null(right))) {
                const Code p = said(null(left) ? r : l);
                if (rn_ptr(p.type) != nullptr) return Code{(op == "==" ? "" : "!") + wrap(p, kAtom) + ".is_null()", ir::bool_type(), op == "==" ? kAtom : kUnary};
            }
            if (lp || rp) {
                const TypeP t = lp ? l.type : r.type;
                l = typed(left, t, left_written);
                r = typed(right, t, right_written);
            } else if (rn_bool(l.type) && rn_bool(r.type)) {
            } else {
                // (a number beside a narrow value is compared in the value's own type where it fits)
                TypeP t = common(l.type, r.type);
                if (rv && !lv && fits(*rv, l.type)) t = l.type;
                else if (lv && !rv && fits(*lv, r.type)) t = r.type;
                l = typed(left, t, left_written);
                r = typed(right, t, right_written);
            }
            return Code{(op[0] == '<' ? before_angle(l) : wrap(l, kShift)) + " " + op + " " + wrap(r, kShift), ir::bool_type(), kCmp};
        }
        if ((op == "+" || op == "-") && (lp || rp)) {
            if (lp && rp) {
                if (op == "+") return arithmetic(op, convert(l, rn_int(64, true)), convert(r, rn_int(64, true)), rn_int(64, true), std::nullopt);
                return Code{wrap(said(l), kAtom) + ".offset_from(" + convert(r, l.type).text + ") as i64", rn_int(64, true), kCast};
            }
            if (lp) return moved(l, right, r, op == "-");
            if (op == "+") return moved(r, left, l, false);
        }
        if (rn_record(l.type) != nullptr || rn_record(r.type) != nullptr) throw Decline("arithmetic on a structure");
        if ((op == "&" || op == "|" || op == "^") && rn_bool(l.type) && rn_bool(r.type)) return arithmetic(op, l, r, l.type, std::nullopt);
        const TypeP word = rn_int(64, false);
        const TypeP lt = lp ? word : l.type, rt = rp ? word : r.type;
        if (op == "<<" || op == ">>") {
            const TypeP t = promoted(lt);
            return arithmetic(op, typed(left, t, left_written), r, t, rv);
        }
        TypeP t = common(lt, rt);
        if (!rn_float(t)) {
            if (rv && !lv && rn_bits(promoted(lt)) >= rn_bits(rt)) t = promoted(lt);
            else if (lv && !rv && rn_bits(promoted(rt)) >= rn_bits(lt)) t = promoted(rt);
        }
        return arithmetic(op, typed(left, t, left_written), typed(right, t, right_written), t, rv);
    }

    bool fits(std::int64_t v, const TypeP& t) const {
        const unsigned bits = rn_bits(t);
        if (bits == 0) return false;
        if (bits >= 64) return true;
        if (rn_signed(t)) return v >= -(std::int64_t{1} << (bits - 1)) && v < (std::int64_t{1} << (bits - 1));
        return v >= 0 && v < (std::int64_t{1} << bits);
    }

    Code arithmetic(const std::string& op, const Code& l, const Code& r, const TypeP& t, const std::optional<std::int64_t>& constant) {
        const auto plain = [&](int prec) { return Code{wrap(l, prec) + " " + op + " " + wrap(r, prec + 1), t, prec}; };
        if (rn_float(t)) return plain(op == "+" || op == "-" ? kAdd : kMul);
        if (op == "&") return plain(kBitAnd);
        if (op == "|") return plain(kBitOr);
        if (op == "^") return plain(kBitXor);
        if (op == "<<" || op == ">>") {
            const std::string from = op == "<<" ? before_angle(numbered(l, t)) : wrap(numbered(l, t), kShift);
            if (constant && *constant >= 0 && *constant < static_cast<std::int64_t>(rn_bits(t))) return Code{from + " " + op + " " + std::to_string(*constant), t, kShift};
            return Code{wrap(numbered(l, t), kAtom) + (op == "<<" ? ".wrapping_shl(" : ".wrapping_shr(") + convert(r, rn_int(32, false)).text + ")", t};
        }
        if (op == "/" || op == "%") return plain(kMul);
        const char* method = op == "+" ? "wrapping_add" : op == "-" ? "wrapping_sub" : op == "*" ? "wrapping_mul" : nullptr;
        if (method == nullptr) throw Decline("the operator " + op);
        return Code{wrap(numbered(l, t), kAtom) + "." + method + "(" + r.text + ")", t};
    }
    // A number a method is called on needs its type said.
    Code numbered(const Code& c, const TypeP& t) {
        if (c.text.empty() || c.text.find_first_not_of("-0123456789abcdefx") != std::string::npos || (std::isdigit(static_cast<unsigned char>(c.text[0])) == 0 && c.text[0] != '-')) return c;
        return Code{c.text + (c.text.find('x') != std::string::npos ? "_" : "") + s_.type(t), t, c.prec};
    }

    Code cast_of(const ir::Cast& c, const TypeP& to) {
        if (rn_void(to)) return value(c.x);
        if (c.conv && *c.conv == ir::ConvKind::Bitcast) {
            const Code written = value(c.x), x = decay(written);
            if (rn_float(x.type) && !rn_float(to)) return convert(bits_of_float(x), to);
            if (rn_float(to) && !rn_float(x.type)) {
                const TypeP word = rn_int(rn_prim(to, ir::Prim::F32) ? 32 : 64, false);
                return Code{s_.type(to) + "::from_bits(" + (rn_record(x.type) != nullptr ? bits_as(x, word) : typed(c.x, word, written)).text + ")", to};
            }
            return typed(c.x, to, written);
        }
        return typed(c.x, to);
    }

    std::string assign(const ir::Assign& a) {
        const Code lv = value(a.target);
        if (!a.op) return lv.text + " = " + as_type(a.value, lv.type);
        return lv.text + " = " + convert(operation(*a.op, a.target, a.value), lv.type).text;
    }
    std::string step(const ir::Unary& u) {
        const Code lv = value(u.x);
        const bool up = u.op == "++";
        if (rn_ptr(lv.type) != nullptr) return lv.text + " = " + wrap(lv, kAtom) + (up ? ".add(1)" : ".sub(1)");
        if (rn_float(lv.type)) return lv.text + (up ? " += 1.0" : " -= 1.0");
        if (rn_bits(lv.type) == 0) throw Decline("a step of a value that is no number");
        return lv.text + " = " + wrap(lv, kAtom) + (up ? ".wrapping_add(1)" : ".wrapping_sub(1)");
    }

    // -- calls
    static std::string callee(const ir::Call& c) {
        if (c.sym) return c.sym->name;
        const auto* n = c.target != nullptr ? ir::get<ir::Name>(strip_paren(c.target)) : nullptr;
        return n != nullptr && n->sym ? n->sym->name : std::string();
    }

    std::optional<Code> helper(const std::string& name, const ir::Call& c) {
        const auto arg = [&](std::size_t i) -> const ir::Node* {
            if (i >= c.args.size()) throw Decline("the helper " + name + " without an argument");
            return c.args[i];
        };
        std::size_t a = 0, b = 0;
        if (rn_sizes(name, "CONCAT", a, b)) {
            if (a + b > 16) throw Decline("a value of " + std::to_string(a + b) + " bytes");
            const TypeP whole = rn_holding(a + b, false);
            // (a constant is written as one of the whole's type: its own width's bits)
            const auto part = [&](std::size_t i, std::size_t size) {
                const auto v = rn_integer(arg(i));
                if (v && size <= 8) return number(size == 8 ? *v : *v & ((std::int64_t{1} << (size * 8)) - 1), whole, ir::get<ir::Lit>(strip_paren(arg(i))));
                return convert(typed(arg(i), rn_holding(size, false)), whole);
            };
            const Code high = part(0, a), low = part(1, b);
            return Code{before_angle(numbered(high, whole)) + " << " + std::to_string(b * 8) + " | " + wrap(low, kBitOr + 1), whole, kBitOr};
        }
        if (rn_sizes(name, "SUB", a, b)) {
            if (a > 16) throw Decline("a value of " + std::to_string(a) + " bytes");
            const auto at = rn_integer(arg(1));
            if (!at) throw Decline("a piece at a place that is no number");
            const Code whole = typed(arg(0), rn_holding(a, false));
            return convert(*at == 0 ? whole : Code{wrap(numbered(whole, whole.type), kShift) + " >> " + std::to_string(*at * 8), whole.type, kShift}, rn_holding(b, false));
        }
        for (const bool is_signed : {false, true})
            if (rn_sizes(name, is_signed ? "SEXT" : "ZEXT", a, b)) {
                if (b > 16) throw Decline("a value of " + std::to_string(b) + " bytes");
                return convert(typed(arg(0), rn_holding(a, is_signed)), rn_holding(b, is_signed));
            }
        for (const auto& [stem, method, is_signed] : {std::tuple<std::string_view, const char*, bool>{"SCARRY", "checked_add", true}, {"SBORROW", "checked_sub", true}, {"CARRY", "checked_add", false}})
            if (name.starts_with(stem) && name.size() == stem.size() + 1 && name.back() >= '1' && name.back() <= '8') {
                const TypeP t = rn_holding(static_cast<std::size_t>(name.back() - '0'), is_signed);
                return Code{wrap(numbered(typed(arg(0), t), t), kAtom) + "." + method + "(" + as_type(arg(1), t) + ").is_none()", ir::bool_type()};
            }
        if (name == "POPCOUNT") {
            const Code x = value(arg(0));
            return Code{wrap(x, kAtom) + ".count_ones() as i32", ir::i32_type(), kCast};
        }
        static const std::map<std::string_view, const char*> floats = {{"ABS", "abs"}, {"SQRT", "sqrt"}, {"ROUND", "round_ties_even"}, {"FLOOR", "floor"}, {"CEIL", "ceil"}, {"TRUNC", "trunc"}, {"NAN", "is_nan"}};
        if (const auto it = floats.find(name); it != floats.end()) {
            const Code x = value(arg(0));
            if (!rn_float(x.type)) throw Decline(name + " of a value that is no floating point number");
            return Code{wrap(x, kAtom) + "." + it->second + "()", name == "NAN" ? ir::bool_type() : x.type};
        }
        if (name == "builtin_strncpy" || name == "builtin_memcpy") {
            const TypeP p = ir::pointer_to(rn_byte());
            return Code{"std::ptr::copy_nonoverlapping(" + as_type(arg(1), p) + ", " + as_type(arg(0), p) + ", " + as_type(arg(2), rn_int(64, false)) + (rn_integer(arg(2)) ? "" : " as usize") + ")", ir::void_type()};
        }
        return std::nullopt;
    }

    std::string noted(const ir::Node* argument) const {
        const ir::Node* x = strip_paren(argument);
        while (const auto* c = ir::get<ir::Cast>(x)) x = strip_paren(c->x);
        const auto v = rn_integer(x);
        const std::string note = v ? s_.note(static_cast<std::uint64_t>(*v)) : std::string();
        return note.empty() ? note : " /* " + note + " */";
    }

    Code call_of(const ir::Call& c, const ir::Node& n, bool used) {
        const std::string name = callee(c);
        const bool local = types_.contains(name);
        if (!name.empty() && !local && !s_.own.contains(name))
            if (const auto made = helper(name, c)) return *made;
        Signature here;
        std::vector<std::string> given;
        std::vector<Code> written;   // (the arguments, once own_types has written them)
        const TypeP said = rn_known(n.type);
        here.result = used ? (rn_void(said) ? rn_int(64, false) : said) : ir::void_type();
        const auto own_types = [&] {
            for (const ir::Node* a : c.args) {
                written.push_back(value(a));
                const Code v = decay(written.back());
                here.params.push_back(v.type);
                given.push_back(v.text + noted(a));
            }
        };
        if (name.empty() || local) {   // through a pointer
            const ir::Node* at = strip_paren(c.target);
            if (at == nullptr) throw Decline("a call of nothing");
            if (const auto* d = ir::get<ir::Unary>(at); d != nullptr && d->op == "*") at = strip_paren(d->x);
            own_types();
            return Code{"std::mem::transmute::<*mut u8, " + s_.signature(here) + ">(" + as_type(at, ir::pointer_to(rn_byte())) + ")(" + rust_emit::join(given) + ")", here.result};
        }
        const auto it = s_.own.find(name);
        if (it == s_.own.end()) own_types();
        const Signature& its = it != s_.own.end() ? it->second : s_.outside(name, here);
        if (its.params.size() == c.args.size() && (!used || !rn_void(its.result))) {
            std::vector<std::string> args;
            for (std::size_t i = 0; i < c.args.size(); ++i) args.push_back(typed(c.args[i], its.params[i], written.empty() ? nullptr : &written[i]).text + noted(c.args[i]));
            return Code{p_.function_name(name) + "(" + rust_emit::join(args) + ")", its.result};
        }
        // (called otherwise than it is declared: with the arguments and the result this call has)
        if (given.empty()) own_types();
        return Code{"std::mem::transmute::<*const (), " + s_.signature(here) + ">(" + p_.function_name(name) + " as *const ())(" + rust_emit::join(given) + ")", here.result};
    }

    // ---- jumps that do not nest: the function as numbered blocks in a loop, `at` the one that runs next
    bool closed(const ir::Node* s) const {
        for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(s)))
            if (ir::is<ir::Goto>(x) || (ir::is<ir::Labeled>(x) && wanted_.contains(ir::get<ir::Labeled>(x)->label.value_or("")))) return false;
        return !breaks_here(s) && !continues_here(s);
    }
    std::size_t fresh() {
        made_.emplace_back();
        return made_.size() - 1;
    }
    void put(const std::string& line) { made_[now_].push_back("            " + line); }
    void jump(std::size_t to) {
        if (!ended_) put("at = " + std::to_string(to) + "; continue;");
        ended_ = true;
    }
    void enter(std::size_t block) {
        jump(block);
        now_ = block;
        ended_ = false;
    }
    std::size_t labelled(const std::string& label) {
        const auto it = places_.find(label);
        if (it != places_.end()) return it->second;
        return places_[label] = fresh();
    }
    void flat(const ir::Suite& suite) {
        for (const ir::Node* s : ir::statements(suite)) flat(s);
    }
    void branch(const std::string& test, std::size_t yes, std::size_t no) {
        if (ended_) return;
        put("at = if " + test + " { " + std::to_string(yes) + " } else { " + std::to_string(no) + " }; continue;");
        ended_ = true;
    }
    void loop_body(const ir::Suite& body, std::size_t next, std::size_t after) {
        loops_.push_back({after, next});
        flat(body);
        loops_.pop_back();
        jump(next);
    }
    void flat(const ir::Node* s) {
        if (s == nullptr || ir::is<ir::Local>(s)) return;   // (declared before the blocks)
        if (const auto* l = ir::get<ir::Labeled>(s)) {
            if (wanted_.contains(l->label.value_or(""))) enter(labelled(*l->label));
            return flat(l->body);
        }
        if (const auto* g = ir::get<ir::Goto>(s)) return jump(labelled(g->label.value_or("")));
        if (ir::is<ir::Break>(s)) return jump(loops_.empty() ? throw Decline("a break outside a loop") : loops_.back().first);
        if (ir::is<ir::Continue>(s)) {
            for (std::size_t k = loops_.size(); k-- > 0;)
                if (loops_[k].second != kNone) return jump(loops_[k].second);
            throw Decline("a continue outside a loop");
        }
        if (closed(s)) {
            if (ended_) return;   // (nothing jumps to it)
            Lines lines;
            stmt(s, lines, 4);
            for (std::string& line : lines) made_[now_].push_back(line.substr(4));
            ended_ = ir::is<ir::Return>(s);
            return;
        }
        if (const auto* b = ir::get<ir::Block>(s)) {
            for (const ir::Node* x : b->stmts) flat(x);
        } else if (const auto* i = ir::get<ir::If>(s)) {
            const std::size_t yes = fresh(), no = ir::present(i->orelse) ? fresh() : kNone, after = fresh();
            branch(cond(i->cond).text, yes, no == kNone ? after : no);
            now_ = yes, ended_ = false;
            flat(i->then);
            jump(after);
            if (no != kNone) {
                now_ = no, ended_ = false;
                flat(i->orelse);
                jump(after);
            }
            now_ = after, ended_ = false;
        } else if (const auto* w = ir::get<ir::While>(s)) {
            const std::size_t test = fresh(), body = fresh(), after = fresh();
            enter(test);
            branch(cond(w->cond).text, body, after);
            now_ = body, ended_ = false;
            loop_body(w->body, test, after);
            now_ = after, ended_ = false;
        } else if (const auto* d = ir::get<ir::DoWhile>(s)) {
            const std::size_t body = fresh(), test = fresh(), after = fresh();
            enter(body);
            loop_body(d->body, test, after);
            now_ = test, ended_ = false;
            branch(cond(d->cond).text, body, after);
            now_ = after, ended_ = false;
        } else if (const auto* f = ir::get<ir::For>(s)) {
            for (const ir::Node* x : f->init) flat(x);
            const std::size_t test = fresh(), body = fresh(), next = fresh(), after = fresh();
            enter(test);
            branch(f->cond != nullptr ? cond(f->cond).text : "true", body, after);
            now_ = body, ended_ = false;
            loop_body(f->body, next, after);
            now_ = next, ended_ = false;
            for (const ir::Node* u : f->update) put(simple(ir::is<ir::ExprStmt>(u) ? ir::get<ir::ExprStmt>(u)->expr : u));
            jump(test);
            now_ = after, ended_ = false;
        } else if (const auto* sw = ir::get<ir::Switch>(s)) {
            const std::size_t after = fresh();
            std::vector<std::size_t> at;
            for (std::size_t k = 0; k < sw->cases.size(); ++k) at.push_back(fresh());
            std::size_t other = after;
            if (!ended_) put("at = match " + selector(*sw) + " {");
            for (std::size_t k = 0; k < sw->cases.size(); ++k) {
                const auto* c = ir::get<ir::Case>(sw->cases[k]);
                std::vector<std::string> labels;
                for (const ir::Node* l : c->labels) labels.push_back(case_label(l, *sw));
                for (const auto& [low, high] : c->ranges) labels.push_back(std::to_string(low) + "..=" + std::to_string(high));
                if (c->is_default) other = at[k];
                if (!labels.empty() && !ended_) put("    " + rust_emit::join(labels, " | ") + " => " + std::to_string(at[k]) + ",");
            }
            if (!ended_) {
                put("    _ => " + std::to_string(other) + ",");
                put("}; continue;");
            }
            loops_.push_back({after, kNone});
            for (std::size_t k = 0; k < sw->cases.size(); ++k) {   // (a case without a break runs on into the next)
                now_ = at[k], ended_ = false;
                for (const ir::Node* x : ir::get<ir::Case>(sw->cases[k])->body) flat(x);
                jump(k + 1 < at.size() ? at[k + 1] : after);
            }
            loops_.pop_back();
            now_ = after, ended_ = false;
        } else {
            throw Decline(std::string("a jump into a ") + std::string(ir::kind_name(*s)));
        }
    }

    Lines blocks() {
        by_blocks_ = true;
        std::vector<const ir::Node*> locals;
        for (const ir::Node* st : ir::statements(fn_->body))
            for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(st))) {
                if (const auto* g = ir::get<ir::Goto>(x)) wanted_.insert(g->label.value_or(""));
                if (ir::is<ir::Local>(x)) locals.push_back(x);
            }
        std::vector<std::string> params;
        for (const ir::Node* pn : fn_->params) {
            const auto* p = ir::get<ir::Param>(pn);
            if (p == nullptr || !p->sym) throw Decline("a parameter that is not a Param");
            params.push_back("mut " + local_name(*p->sym) + ": " + s_.type(types_.at(p->sym->name)));
        }
        Lines out = {head() + p_.function_name(fn_name_) + "(" + rust_emit::join(params) + ")" + (rn_void(fn_->ret) ? "" : " -> " + type_text(fn_->ret)) + " {"};
        for (const ir::Node* l : locals) local(*ir::get<ir::Local>(l), out, 1);
        now_ = fresh();
        flat(fn_->body);
        if (!ended_) put(rn_void(fn_->ret) ? "return;" : "unreachable!()");
        for (const auto& label : wanted_)
            if (!places_.contains(label) || made_[places_.at(label)].empty()) throw Decline("a jump to a place that is not there (" + label + ")");
        out.push_back("    // (the jumps of this function do not nest: its blocks, by number)");
        out.push_back("    let mut at: u32 = 0;");
        out.push_back("    loop {");
        out.push_back("        match at {");
        for (std::size_t k = 0; k < made_.size(); ++k) {
            if (made_[k].empty()) continue;
            out.push_back("        " + std::to_string(k) + " => {");
            for (std::string& line : made_[k]) out.push_back(std::move(line));
            out.push_back("        }");
        }
        out.push_back("        _ => unreachable!(),");
        out.push_back("        }");
        out.push_back("    }");
        out.push_back("}");
        return out;
    }

    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    Shared& s_;
    std::map<std::string, TypeP> types_;               // the parameters and locals
    std::string stops_;                                // the variable that holds where a `ud2` goes, until the call through it
    std::set<std::string> wanted_;                     // the labels a goto names
    std::map<std::string, std::size_t> places_;        // ... and their blocks
    std::vector<Lines> made_;
    std::vector<std::pair<std::size_t, std::size_t>> loops_;   // where a break and a continue go (a switch has no continue)
    std::size_t now_ = 0;
    bool ended_ = false, by_blocks_ = false;
};

}  // namespace

Crate write(Arena& arena, const std::vector<std::pair<std::string, const ir::Node*>>& functions, const Options& options) {
    Program program(arena, {}, "");
    Shared shared(options);
    Crate crate;
    std::set<std::string> untyped;   // (a function whose own types have no Rust form is declined below, and called as one from outside)
    for (const auto& [name, node] : functions) {
        const auto* fn = ir::get<ir::MethodDecl>(node);
        if (fn == nullptr) continue;
        try {
            Signature s{{}, rn_type(fn->ret)};
            (void)shared.type(s.result);
            for (const ir::Node* pn : fn->params) {
                const auto* p = ir::get<ir::Param>(pn);
                s.params.push_back(rn_type(p != nullptr ? (p->type || !p->sym ? p->type : p->sym->type) : TypeP()));
                (void)shared.type(s.params.back());
            }
            shared.own.emplace(name, std::move(s));
        } catch (const Decline&) {
            untyped.insert(name);
        }
    }
    for (const auto& [name, node] : functions) {
        Function f{.name = name};
        const auto* fn = ir::get<ir::MethodDecl>(node);
        if (fn == nullptr) {
            f.why = "the decompiler gave no tree";
        } else {
            try {
                NativeWriter w(program, fn, shared);
                for (const std::string& line : w.function()) f.text += line + "\n";
                f.by_blocks = w.by_blocks();
            } catch (const Decline& d) {
                f.text.clear();
                f.why = d.what();
            }
        }
        crate.functions.push_back(std::move(f));
    }
    // (one that is not written and is called: declared, for the caller to compile)
    for (const Function& f : crate.functions)
        if (f.text.empty() && !untyped.contains(f.name))
            if (const auto it = shared.own.find(f.name); it != shared.own.end()) (void)shared.outside(f.name, it->second);
    crate.shared = shared.text();
    return crate;
}

}  // namespace cb::translate::backends::rust_native
