// translate/backends/rust_c_expr.cpp -- the expressions of the Rust back end's C rule set: values, conditions, conversions, pointers, calls (see rust_c.hpp).

#include <cstdint>

#include "translate/backends/rust_c_internal.hpp"

namespace cb::translate::backends::rust_c::detail {

namespace {

bool rce_is_cmp(std::string_view op) { return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">="; }

std::uint64_t rce_mask(unsigned bits) { return bits >= 64 ? ~std::uint64_t{0} : ((std::uint64_t{1} << bits) - 1); }

std::int64_t rce_wrap(std::uint64_t v, unsigned bits, bool is_signed) {
    v &= rce_mask(bits);
    if (is_signed && bits < 64 && (v >> (bits - 1)) != 0) v |= ~rce_mask(bits);
    return static_cast<std::int64_t>(v);
}

// The characters of a string literal as bytes (the front end keeps a C string's bytes one to a character, latin-1 as UTF-8), with the NUL.
std::vector<unsigned char> rce_bytes(const std::string& s) {
    std::vector<unsigned char> out;
    for (std::size_t k = 0; k < s.size(); ++k) {
        unsigned char c = static_cast<unsigned char>(s[k]);
        if (c >= 0xC2 && c < 0xE0 && k + 1 < s.size()) {
            c = static_cast<unsigned char>(((c & 0x1F) << 6) | (s[k + 1] & 0x3F));
            ++k;
        }
        out.push_back(c);
    }
    return out;
}

const char* rce_math_method(std::string_view c) {
    if (c == "sqrt") return "sqrt";
    if (c == "fabs") return "abs";
    if (c == "floor") return "floor";
    if (c == "ceil") return "ceil";
    if (c == "sin") return "sin";
    if (c == "cos") return "cos";
    if (c == "tan") return "tan";
    if (c == "exp") return "exp";
    if (c == "log") return "ln";
    return "log10";
}

std::vector<char> rce_conversions(const std::string& format) {
    std::vector<char> out;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') continue;
        ++i;
        while (i < format.size() && std::string_view("-+ #0123456789.hlLzjtqI").find(format[i]) != std::string_view::npos) ++i;
        if (i >= format.size()) break;
        if (format[i] == '%') continue;
        out.push_back(format[i]);
    }
    return out;
}

}  // namespace

// ---- constants -------------------------------------------------------------------------------------------------------------

std::optional<std::int64_t> Writer::fold(const ir::Node* e) const {
    e = strip_paren(e);
    if (e == nullptr || !is_integer(e->type)) return std::nullopt;
    const unsigned bits = bits_of(e->type);
    const bool sgn = is_signed(e->type, p_.char_signed());
    if (const auto* lit = ir::get<ir::Lit>(e)) {
        if (const auto* i = std::get_if<std::int64_t>(&lit->value)) return rce_wrap(static_cast<std::uint64_t>(*i), bits, sgn);
        if (const auto* u = std::get_if<std::uint64_t>(&lit->value)) return rce_wrap(*u, bits, sgn);
        return std::nullopt;
    }
    if (const auto* c = ir::get<ir::Cast>(e)) {
        if (c->x == nullptr || !is_integer(c->x->type)) return std::nullopt;
        const auto v = fold(c->x);
        return v ? std::optional<std::int64_t>(rce_wrap(static_cast<std::uint64_t>(*v), bits, sgn)) : std::nullopt;
    }
    if (const auto* u = ir::get<ir::Unary>(e)) {
        const auto v = fold(u->x);
        if (!v) return std::nullopt;
        const auto x = static_cast<std::uint64_t>(*v);
        if (u->op == "-") return rce_wrap(~x + 1, bits, sgn);
        if (u->op == "~") return rce_wrap(~x, bits, sgn);
        if (u->op == "+") return rce_wrap(x, bits, sgn);
        return std::nullopt;
    }
    if (const auto* b = ir::get<ir::Binary>(e)) {
        const auto l = fold(b->left), r = fold(b->right);
        if (!l || !r) return std::nullopt;
        const auto x = static_cast<std::uint64_t>(*l), y = static_cast<std::uint64_t>(*r);
        const std::string& op = b->op;
        if (op == "+") return rce_wrap(x + y, bits, sgn);
        if (op == "-") return rce_wrap(x - y, bits, sgn);
        if (op == "*") return rce_wrap(x * y, bits, sgn);
        if (op == "&") return rce_wrap(x & y, bits, sgn);
        if (op == "|") return rce_wrap(x | y, bits, sgn);
        if (op == "^") return rce_wrap(x ^ y, bits, sgn);
        if (op == "<<" && y < bits) return rce_wrap(x << y, bits, sgn);
        if (op == ">>" && y < bits) return sgn ? rce_wrap(static_cast<std::uint64_t>(*l >> y), bits, sgn) : rce_wrap((x & rce_mask(bits)) >> y, bits, sgn);
        if ((op == "/" || op == "%") && y != 0 && !(sgn && *r == -1)) {
            if (sgn) return rce_wrap(static_cast<std::uint64_t>(op == "/" ? *l / *r : *l % *r), bits, sgn);
            const std::uint64_t ux = x & rce_mask(bits), uy = y & rce_mask(bits);
            return rce_wrap(op == "/" ? ux / uy : ux % uy, bits, sgn);
        }
    }
    return std::nullopt;
}

std::string Writer::int_text(std::int64_t bits, const ir::TypeP& type) const {
    const std::string suffix = p_.rtype(type);
    if (is_signed(type, p_.char_signed())) return std::to_string(bits) + suffix;
    return std::to_string(static_cast<std::uint64_t>(bits) & rce_mask(bits_of(type))) + suffix;
}

bool Writer::pure(const ir::Node* e) const {
    e = strip_paren(e);
    if (e == nullptr || ir::is<ir::Lit>(e) || ir::is<ir::Name>(e)) return true;
    if (const auto* s = ir::get<ir::Select>(e)) return pure(s->obj);
    if (const auto* i = ir::get<ir::Index>(e)) {
        const auto ix = ir::statements(i->index);
        return pure(i->arr) && ix.size() == 1 && pure(ix[0]);
    }
    if (const auto* u = ir::get<ir::Unary>(e)) return (u->op == "*" || u->op == "-" || u->op == "&" || u->op == "~") && pure(u->x);
    if (const auto* c = ir::get<ir::Cast>(e)) return pure(c->x);
    if (const auto* b = ir::get<ir::Binary>(e)) return pure(b->left) && pure(b->right);
    return false;
}

std::string Writer::local_name(const ir::Sym& sym) const {
    if (const auto it = statics_.find(sym.name); it != statics_.end() && sym.kind == ir::SymKind::Local) return it->second;
    std::string n = rust_emit::member_ident(sym.name);
    if (n == "crt" || n == "std" || n == "main_" || n == "Arg") n += "_";
    return n;
}

// ---- conversions -----------------------------------------------------------------------------------------------------------

Code Writer::convert(Code c, const ir::TypeP& to, const ir::Node* source) {
    if (!to || !c.type) return c;
    if (std::holds_alternative<ir::VoidType>(to->body)) return c;
    const auto* tp = as_prim(to);
    const auto* fp = as_prim(c.type);
    if (tp == nullptr || fp == nullptr) return c;   // structs, pointers, function values: as they are
    if (source != nullptr && is_integer(to) && is_integer(source->type)) {
        if (const auto f = fold(source)) {
            const std::int64_t v = rce_wrap(static_cast<std::uint64_t>(*f), bits_of(to), is_signed(to, p_.char_signed()));
            const std::string t = int_text(v, to);
            return Code{t, to, t[0] == '-' ? kUnary : kAtom};
        }
    }
    if (p_.rtype(to) == p_.rtype(c.type)) {
        c.type = to;
        return c;
    }
    if (is_bool(to)) return Code{wrap(c, kCmp + 1) + (is_float(c.type) ? " != 0.0" : " != 0"), to, kCmp};
    return Code{wrap(c, kCast) + " as " + p_.rtype(to), to, kCast};
}

// ---- values ----------------------------------------------------------------------------------------------------------------

Code Writer::literal(const ir::Lit& l, const ir::TypeP& type) {
    if (std::holds_alternative<std::monostate>(l.value)) return Code{"std::ptr::null_mut()", type};
    if (const auto* b = std::get_if<bool>(&l.value)) return Code{*b ? "true" : "false", type};
    if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
        if (is_float(type)) return Code{rust_emit::float_text(static_cast<double>(*i), false) + (bits_of(type) == 32 ? "f32" : "f64"), type, kAtom};
        return Code{std::to_string(*i) + p_.rtype(type), type, *i < 0 ? kUnary : kAtom};
    }
    if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return Code{std::to_string(*u) + p_.rtype(type), type};
    if (const auto* d = std::get_if<double>(&l.value)) {
        const bool single = bits_of(type) == 32;
        std::string t = rust_emit::float_text(*d, single);
        if (!single) t += "f64";
        return Code{t, type, *d < 0 ? kUnary : kAtom};
    }
    if (const auto* s = std::get_if<std::string>(&l.value)) return Code{rust_emit::rs_bytes(*s + std::string(1, char(0))) + ".as_ptr() as *mut i8", type, kCast};
    throw Decline("a literal of a kind the Rust back end does not read");
}

Code Writer::value(const ir::Node* e) {
    if (e == nullptr) throw Decline("an expression that is missing");
    if (const auto* p = ir::get<ir::Paren>(e)) return value(p->x);
    if (ir::is<ir::Unary>(e) || ir::is<ir::Binary>(e) || ir::is<ir::Cast>(e)) {
        if (const auto f = fold(e)) {
            const std::string t = int_text(*f, e->type);
            return Code{t, e->type, t[0] == '-' ? kUnary : kAtom};
        }
    }
    if (is_null(e) && is_ptr(e->type)) return Code{"std::ptr::null_mut()", e->type};
    return natural(e);
}

Code Writer::place_address(const ir::Node* place) {
    place = strip_paren(place);
    if (const auto* d = ir::get<ir::Unary>(place); d != nullptr && d->op == "*") return value(d->x);
    if (const auto* idx = ir::get<ir::Index>(place); idx != nullptr && is_ptr(idx->arr->type)) {
        const auto ix = ir::statements(idx->index);
        if (ix.size() != 1) throw Decline("an index with several arguments");
        return Code{wrap(value(idx->arr), kAtom) + ".offset(" + wrap(value(ix[0]), kCast) + " as isize)", place->type};
    }
    return Code{"std::ptr::addr_of_mut!(" + value(place).text + ")", place->type};
}

Code Writer::natural(const ir::Node* e) {
    const ir::TypeP type = e->type;
    if (const auto* l = ir::get<ir::Lit>(e)) return literal(*l, type);
    if (const auto* n = ir::get<ir::Name>(e)) {
        if (!n->sym) throw Decline("a name the front end did not resolve");
        if (n->sym->kind == ir::SymKind::Function) return Code{p_.function_name(n->sym->name), type};
        return Code{local_name(*n->sym), type ? type : n->sym->type};
    }
    if (const auto* a = ir::get<ir::AddressOf>(e)) {
        if (!a->sym) throw Decline("the address of a symbol the front end did not resolve");
        if (p_.function(a->sym->name) == nullptr) throw Decline("the address of the library function " + a->sym->name);
        return Code{p_.function_name(a->sym->name), type};
    }
    if (const auto* s = ir::get<ir::Select>(e)) {
        const ir::Node* obj = strip_paren(s->obj);
        std::string base;
        if (const auto* d = ir::get<ir::Unary>(obj); d != nullptr && d->op == "*") base = "(*" + wrap(value(d->x), kUnary) + ")";
        else base = wrap(value(obj), kAtom);
        return Code{base + "." + rust_emit::member_ident(s->sym->name), type};
    }
    if (const auto* i = ir::get<ir::Index>(e)) {
        const std::vector<ir::Node*> ix = ir::statements(i->index);
        if (ix.size() != 1) throw Decline("an index with several arguments");
        const Code idx = value(ix[0]);
        if (is_ptr(i->arr->type)) return Code{"*" + wrap(value(i->arr), kAtom) + ".offset(" + wrap(idx, kCast) + " as isize)", type, kUnary};
        return Code{wrap(value(i->arr), kAtom) + "[" + wrap(idx, kCast) + " as usize]", type};
    }
    if (const auto* u = ir::get<ir::Unary>(e)) return unary(*u, *e);
    if (const auto* b = ir::get<ir::Binary>(e)) return binary(*b, *e);
    if (const auto* c = ir::get<ir::Cast>(e)) return cast(*c, *e);
    if (const auto* c = ir::get<ir::Call>(e)) return call(*c, *e);
    if (const auto* a = ir::get<ir::Assign>(e)) {
        if (!pure(a->target)) {
            const std::string addr = place_address(a->target).text;
            const std::string v = is_ptr(a->target->type) ? value(a->value).text : convert(value(a->value), a->target->type, a->value).text;
            if (a->op) throw Decline("a compound assignment used as a value on a target with side effects");
            return Code{block("let t = " + addr + "; *t = " + v + "; *t"), a->target->type};
        }
        return Code{block(assign_text(*a) + "; " + value(a->target).text), a->target->type};
    }
    if (const auto* k = ir::get<ir::Cond>(e)) {
        return Code{"if " + cond(k->cond).text + " { " + convert(value(k->then), type, k->then).text + " } else { " + convert(value(k->orelse), type, k->orelse).text + " }", type, kLow};
    }
    if (ir::is<ir::New>(e)) return aggregate(*e);
    if (const auto* a = ir::get<ir::NewArray>(e)) return array_value(*a, type);
    throw Decline(std::string("a ") + std::string(ir::kind_name(*e)) + " expression the C rule set does not write");
}

Code Writer::cond(const ir::Node* e) {
    e = strip_paren(e);
    if (const auto* lit = ir::get<ir::Lit>(e)) {
        if (const auto* i = std::get_if<std::int64_t>(&lit->value)) return Code{*i != 0 ? "true" : "false", ir::bool_type()};
        if (const auto* b = std::get_if<bool>(&lit->value)) return Code{*b ? "true" : "false", ir::bool_type()};
    }
    if (const auto* b = ir::get<ir::Binary>(e)) {
        if (b->op == "&&" || b->op == "||") {
            const bool and_op = b->op == "&&";
            const int prec = and_op ? kAnd : kOr;
            const Code l = cond(b->left), r = cond(b->right);
            return Code{wrap(l, prec) + (and_op ? " && " : " || ") + wrap(r, prec + 1), ir::bool_type(), prec};
        }
        if (rce_is_cmp(b->op)) {
            if ((b->op == "==" || b->op == "!=") && (is_null(b->left) || is_null(b->right))) {
                const ir::Node* other = is_null(b->left) ? b->right : b->left;
                if (is_ptr(other->type)) return Code{(b->op == "==" ? "" : "!") + wrap(value(other), kAtom) + ".is_null()", ir::bool_type(), kUnary};
            }
            Code l = value(b->left), r = value(b->right);
            return Code{wrap(l, kCmp + 1) + " " + b->op + " " + wrap(r, kCmp + 1), ir::bool_type(), kCmp};
        }
    }
    if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && u->op == "!") {
        const Code x = cond(u->x);
        return Code{"!" + wrap(x, kUnary), ir::bool_type(), kUnary};
    }
    if (is_bool(e->type)) return Code{value(e).text, ir::bool_type(), value(e).prec};
    if (is_ptr(e->type)) return Code{"!" + wrap(value(e), kAtom) + ".is_null()", ir::bool_type(), kUnary};
    const Code v = value(e);
    return Code{wrap(v, kCmp + 1) + (is_float(e->type) ? " != 0.0" : " != 0"), ir::bool_type(), kCmp};
}

Code Writer::binary(const ir::Binary& b, const ir::Node& n) {
    const std::string& op = b.op;
    if (op == "&&" || op == "||" || rce_is_cmp(op)) return Code{wrap(cond(&n), kCast) + " as i32", n.type, kCast};
    if (op == ",") return Code{block(simple(b.left) + " " + value(b.right).text), n.type};
    if ((op == "+" || op == "-") && (is_ptr(b.left->type) || is_ptr(b.right->type))) {
        const bool lp = is_ptr(b.left->type), rp = is_ptr(b.right->type);
        if (lp && rp) return Code{wrap(value(b.left), kAtom) + ".offset_from(" + value(b.right).text + ") as i64", n.type, kCast};
        const ir::Node* pointer = lp ? b.left : b.right;
        const ir::Node* count = lp ? b.right : b.left;
        const Code c = value(count);
        const std::string step = op == "-" ? "-(" + wrap(c, kCast) + " as isize)" : wrap(c, kCast) + " as isize";
        return Code{wrap(value(pointer), kAtom) + ".offset(" + step + ")", n.type};
    }
    const Code l = value(b.left), r = value(b.right);
    if (is_float(n.type)) {
        const int prec = (op == "*" || op == "/" || op == "%") ? kMul : kAdd;
        return Code{wrap(l, prec) + " " + op + " " + wrap(r, prec + 1), n.type, prec};
    }
    if (op == "&") return Code{wrap(l, kBitAnd) + " & " + wrap(r, kBitAnd + 1), n.type, kBitAnd};
    if (op == "|") return Code{wrap(l, kBitOr) + " | " + wrap(r, kBitOr + 1), n.type, kBitOr};
    if (op == "^") return Code{wrap(l, kBitXor) + " ^ " + wrap(r, kBitXor + 1), n.type, kBitXor};
    const char* method = op == "+" ? "wrapping_add" : op == "-" ? "wrapping_sub" : op == "*" ? "wrapping_mul" : op == "/" ? "wrapping_div" : op == "%" ? "wrapping_rem" : op == "<<" ? "wrapping_shl" : op == ">>" ? "wrapping_shr" : nullptr;
    if (method == nullptr) throw Decline("the binary operator " + op);
    const bool shift = op == "<<" || op == ">>";
    return Code{wrap(l, kAtom) + "." + method + "(" + (shift ? wrap(r, kCast) + " as u32" : r.text) + ")", n.type};
}

Code Writer::unary(const ir::Unary& u, const ir::Node& n) {
    const std::string& op = u.op;
    if (op == "!") return Code{wrap(cond(&n), kCast) + " as i32", n.type, kCast};
    if (op == "++" || op == "--") {
        if (!pure(u.x)) {
            const std::string t = "(*t)";
            const std::string step = is_ptr(u.x->type) ? t + " = " + t + ".offset(" + (op == "++" ? "1" : "-1") + ")" : is_float(u.x->type) ? t + (op == "++" ? " += 1.0" : " -= 1.0") : t + " = " + t + (op == "++" ? ".wrapping_add(1)" : ".wrapping_sub(1)");
            return Code{block("let t = " + place_address(u.x).text + "; " + (u.postfix ? "let r = *t; " + step + "; r" : step + "; *t")), n.type};
        }
        const std::string lv = value(u.x).text;
        const std::string step = incdec_text(u);
        return Code{block(u.postfix ? "let r = " + lv + "; " + step + "; r" : step + "; " + lv), n.type};
    }
    if (op == "*") return Code{"*" + wrap(value(u.x), kUnary), n.type, kUnary};
    if (op == "&") return place_address(u.x);
    const Code x = value(u.x);
    if (op == "+") return x;
    if (op == "-") {
        if (is_float(n.type)) return Code{"-" + wrap(x, kUnary), n.type, kUnary};
        return Code{wrap(x, kAtom) + ".wrapping_neg()", n.type};
    }
    if (op == "~") return Code{"!" + wrap(x, kUnary), n.type, kUnary};
    throw Decline("the unary operator " + op);
}

Code Writer::cast(const ir::Cast& c, const ir::Node& n) {
    const ir::TypeP to = n.type;
    if (to && std::holds_alternative<ir::VoidType>(to->body)) throw Decline("a value cast to void used as a value");
    const ir::Node* x = strip_paren(c.x);
    if (is_ptr(to)) {
        if (is_array(x->type)) {   // an array decays to a pointer to its first element
            if (const auto* lit = ir::get<ir::Lit>(x); lit != nullptr && std::holds_alternative<std::string>(lit->value)) {
                return Code{value(x).text.substr(0, value(x).text.rfind(" as *mut i8")) + " as " + p_.rtype(to), to, kCast};
            }
            return Code{"std::ptr::addr_of_mut!(" + value(x).text + ") as " + p_.rtype(to), to, kCast};
        }
        const Code v = value(x);
        if (is_ptr(x->type) && p_.rtype(x->type) == p_.rtype(to)) return v;
        return Code{wrap(v, kCast) + " as " + p_.rtype(to), to, kCast};
    }
    if (is_ptr(x->type) || is_array(x->type)) {
        if (is_bool(to)) return cond(x);
        if (is_array(x->type)) throw Decline("an array converted to a number");
        return Code{wrap(value(x), kCast) + " as " + p_.rtype(to), to, kCast};
    }
    if (is_bool(to)) return cond(x);
    if (is_bool(x->type)) return Code{wrap(cond(x), kCast) + " as " + p_.rtype(to), to, kCast};
    return convert(value(x), to, x);
}

// ---- assignment ------------------------------------------------------------------------------------------------------------

std::string Writer::assign_text(const ir::Assign& a) {
    const ir::TypeP t = a.target->type;
    const bool impure = !pure(a.target);
    const std::string lv = impure ? "(*t)" : value(a.target).text;
    std::string text;
    if (!a.op) {
        text = lv + " = " + (is_ptr(t) ? value(a.value).text : convert(value(a.value), t, a.value).text);
    } else {
        const std::string& op = *a.op;
        if (is_ptr(t)) {
            if (op != "+" && op != "-") throw Decline("a pointer changed by an operator other than + and -");
            const Code n = value(a.value);
            text = lv + " = " + lv + ".offset(" + (op == "-" ? "-(" + wrap(n, kCast) + " as isize)" : wrap(n, kCast) + " as isize") + ")";
        } else {
            const Code r = value(a.value);
            const std::string tt = p_.rtype(t);
            if (is_float(t)) {
                text = lv + " " + op + "= " + r.text;
            } else {
                const bool shift = op == "<<" || op == ">>";
                const std::string ot = shift ? tt : p_.rtype(r.type);
                const std::string left = ot == tt ? wrap(Code{lv, t, impure ? kAtom : value(a.target).prec}, kAtom) : "(" + lv + " as " + ot + ")";
                std::string expr;
                if (op == "&" || op == "|" || op == "^") expr = left + " " + op + " " + wrap(r, kAdd);
                else {
                    const char* method = op == "+" ? "wrapping_add" : op == "-" ? "wrapping_sub" : op == "*" ? "wrapping_mul" : op == "/" ? "wrapping_div" : op == "%" ? "wrapping_rem" : op == "<<" ? "wrapping_shl" : "wrapping_shr";
                    expr = left + "." + method + "(" + (shift ? wrap(r, kCast) + " as u32" : r.text) + ")";
                    if (op == "&" || op == "|" || op == "^") expr = "(" + expr + ")";
                }
                text = lv + " = " + (ot == tt ? expr : "(" + expr + ") as " + tt);
            }
        }
    }
    if (impure) return "{ let t = " + place_address(a.target).text + "; " + text + "; }";
    return text;
}

std::string Writer::incdec_text(const ir::Unary& u) {
    const Code lc = value(u.x);
    const std::string lv = lc.text;
    if (is_ptr(u.x->type)) return lv + " = " + wrap(lc, kAtom) + ".offset(" + (u.op == "++" ? "1" : "-1") + ")";
    if (is_float(u.x->type)) return lv + (u.op == "++" ? " += 1.0" : " -= 1.0");
    return lv + " = " + wrap(lc, kAtom) + (u.op == "++" ? ".wrapping_add(1)" : ".wrapping_sub(1)");
}

// ---- aggregates ------------------------------------------------------------------------------------------------------------

Code Writer::aggregate(const ir::Node& n) {
    const auto* nw = ir::get<ir::New>(&n);
    if (nw == nullptr || !nw->sym || !nw->sym->name.starts_with("<aggregate")) throw Decline("an allocation expression in a C program");
    const ir::ClassDecl* cd = p_.record(n.type);
    if (cd == nullptr) throw Decline("a struct initialiser of a type the program does not define");
    const std::string zero = fn_ != nullptr ? "std::mem::zeroed()" : "unsafe { std::mem::zeroed() }";
    const bool is_union = cd->kind.value_or("struct") == "union";
    std::vector<std::string> fields;
    if (is_union) {
        const std::string name = nw->sym->name;   // "<aggregate:member>"
        if (nw->args.empty() || name == "<aggregate>") return Code{zero, n.type};
        const std::string member = name.substr(11, name.size() - 12);
        fields.push_back(rust_emit::member_ident(member) + ": " + value(nw->args[0]).text);
        return Code{p_.record_name(n.type) + " { " + rust_emit::join(fields) + " }", n.type};
    }
    for (std::size_t i = 0; i < nw->args.size() && i < cd->members.size(); ++i) {
        const auto* f = ir::get<ir::FieldDecl>(cd->members[i]);
        const ir::TypeP ft = f->type ? f->type : f->sym->type;
        const ir::Node* arg = nw->args[i];
        std::string v;
        const auto* lit = ir::get<ir::Lit>(strip_paren(arg));
        if (is_array(ft) && lit != nullptr && std::holds_alternative<std::string>(lit->value)) {
            const auto bytes = rce_bytes(std::get<std::string>(lit->value));
            std::vector<std::string> items;
            const auto* at = as_array(ft);
            const std::string et = p_.rtype(at->elem);
            for (std::size_t k = 0; k < *at->count; ++k) items.push_back(std::to_string(k < bytes.size() ? (et == "i8" ? static_cast<int>(static_cast<std::int8_t>(bytes[k])) : static_cast<int>(bytes[k])) : 0) + et);
            v = "[" + rust_emit::join(items) + "]";
        } else if (is_ptr(ft)) {
            v = value(arg).text;
        } else {
            v = convert(value(arg), ft, arg).text;
        }
        fields.push_back(rust_emit::member_ident(f->sym->name) + ": " + v);
    }
    if (nw->args.size() < cd->members.size()) fields.push_back(".." + zero);
    if (fields.empty()) return Code{zero, n.type};
    return Code{p_.record_name(n.type) + " { " + rust_emit::join(fields) + " }", n.type};
}

Code Writer::array_value(const ir::NewArray& a, const ir::TypeP& type) {
    const auto* at = as_array(type);
    if (at == nullptr || !a.dims.empty() || !at->count) throw Decline("an array allocation in a C program");
    const std::string zero = fn_ != nullptr ? "std::mem::zeroed()" : "unsafe { std::mem::zeroed() }";
    std::vector<std::string> items;
    for (const ir::Node* item : a.init) items.push_back(is_ptr(at->elem) ? value(item).text : convert(value(item), at->elem, item).text);
    if (items.empty()) return Code{zero, type};
    if (items.size() == *at->count) return Code{"[" + rust_emit::join(items) + "]", type};
    std::string fill = "let mut t: " + p_.rtype(type) + " = " + zero + "; ";
    for (std::size_t i = 0; i < items.size(); ++i) fill += "t[" + std::to_string(i) + "] = " + items[i] + "; ";
    return Code{block(fill + "t"), type};
}

Code Writer::global_value(const ir::Node* init, const ir::TypeP& type) {
    if (is_array(type)) {
        const auto* lit = ir::get<ir::Lit>(strip_paren(init));
        if (lit != nullptr && std::holds_alternative<std::string>(lit->value)) {
            const auto bytes = rce_bytes(std::get<std::string>(lit->value));
            const auto* at = as_array(type);
            const std::string et = p_.rtype(at->elem);
            std::vector<std::string> items;
            for (std::size_t k = 0; k < at->count.value_or(0); ++k) items.push_back(std::to_string(k < bytes.size() ? (et == "i8" ? static_cast<int>(static_cast<std::int8_t>(bytes[k])) : static_cast<int>(bytes[k])) : 0) + et);
            return Code{"[" + rust_emit::join(items) + "]", type};
        }
    }
    if (is_ptr(type)) return value(init);
    return convert(value(init), type, init);
}

// ---- calls -----------------------------------------------------------------------------------------------------------------

Code Writer::library(Lib lib, const ir::Call& c, const ir::Node& n) {
    const std::string& name = c.sym->name;
    const auto arg = [&](std::size_t i) -> const ir::Node* {
        if (i >= c.args.size()) throw Decline("a call of " + name + " with too few arguments");
        return c.args[i];
    };
    const auto ptr = [&](std::size_t i, const char* as) { return wrap(value(arg(i)), kCast) + " as " + as; };
    const auto num = [&](std::size_t i, const char* as) { return wrap(value(arg(i)), kCast) + " as " + as; };
    switch (lib) {
        case Lib::Printf: {
            const auto* fmt = ir::get<ir::Lit>(strip_paren(c.args.empty() ? nullptr : c.args[0]));
            const ir::Node* f0 = c.args.empty() ? nullptr : c.args[0];
            const ir::Node* cur = f0;
            while (const auto* cs = ir::get<ir::Cast>(strip_paren(cur))) cur = cs->x;
            fmt = ir::get<ir::Lit>(strip_paren(cur));
            if (fmt == nullptr || !std::holds_alternative<std::string>(fmt->value)) throw Decline("printf with a format that is not a string literal");
            const std::string& format = std::get<std::string>(fmt->value);
            const std::vector<char> conv = rce_conversions(format);
            if (conv.size() + 1 > c.args.size()) throw Decline("printf with fewer arguments than its format asks for");
            std::vector<std::string> args;
            for (std::size_t i = 0; i < conv.size(); ++i) {
                const ir::Node* a = c.args[1 + i];
                args.push_back("crt::Arg::from(" + (conv[i] == 's' ? ptr(1 + i, "*const u8") : value(a).text) + ")");
            }
            return Code{"crt::printf(" + rust_emit::rs_bytes(format) + ", &[" + rust_emit::join(args) + "])", ir::i32_type()};
        }
        case Lib::Puts: return Code{"crt::puts(" + ptr(0, "*const u8") + ")", ir::i32_type()};
        case Lib::Putchar: return Code{"crt::putchar(" + value(arg(0)).text + ")", ir::i32_type()};
        case Lib::Strlen: return Code{"crt::strlen(" + ptr(0, "*const u8") + ")", n.type};
        case Lib::Strcmp: return Code{"crt::strcmp(" + ptr(0, "*const u8") + ", " + ptr(1, "*const u8") + ")", ir::i32_type()};
        case Lib::Strcpy: return Code{"crt::strcpy(" + ptr(0, "*mut u8") + ", " + ptr(1, "*const u8") + ") as " + p_.rtype(n.type), n.type, kCast};
        case Lib::Memset: return Code{"crt::memset(" + ptr(0, "*mut u8") + ", " + value(arg(1)).text + ", " + num(2, "usize") + ")", n.type};
        case Lib::Memcpy: return Code{"crt::memcpy(" + ptr(0, "*mut u8") + ", " + ptr(1, "*const u8") + ", " + num(2, "usize") + ")", n.type};
        case Lib::Malloc: return Code{"crt::malloc(" + num(0, "usize") + ")", n.type};
        case Lib::Calloc: return Code{"crt::malloc((" + num(0, "usize") + ") * (" + num(1, "usize") + "))", n.type};
        case Lib::Free: return Code{"crt::free(" + ptr(0, "*mut u8") + ")", n.type};
        case Lib::Abs: return Code{wrap(value(arg(0)), kAtom) + ".wrapping_abs()", n.type};
        case Lib::Math1: return Code{wrap(value(arg(0)), kAtom) + "." + rce_math_method(name) + "()", n.type};
        case Lib::Math2:
            if (name == "fmod") return Code{wrap(value(arg(0)), kMul) + " % " + wrap(value(arg(1)), kMul + 1), n.type, kMul};
            return Code{wrap(value(arg(0)), kAtom) + ".powf(" + value(arg(1)).text + ")", n.type};
        case Lib::Exit: return Code{"crt::exit(" + num(0, "i32") + ")", n.type};
        case Lib::Atoi: return Code{"crt::atoi(" + ptr(0, "*const u8") + ")", n.type};
        default: throw Decline("the library function " + name + " as a value");
    }
}

Code Writer::call(const ir::Call& c, const ir::Node& n) {
    if (c.target != nullptr || !c.sym) {
        std::vector<std::string> args;
        for (const ir::Node* a : c.args) args.push_back(value(a).text);
        return Code{"(" + value(c.target).text + ")(" + rust_emit::join(args) + ")", n.type};
    }
    const std::string& name = c.sym->name;
    const ir::MethodDecl* callee = p_.function(name);
    if (callee == nullptr || !ir::present(callee->body)) {
        const Lib lib = lib_of(name);
        if (lib == Lib::None) throw Decline("the library function " + name + " has no Rust counterpart in the runtime");
        return library(lib, c, n);
    }
    if (callee->sym && callee->sym->varargs) throw Decline("a call of the program's own variadic function " + name);
    std::vector<std::string> args;
    for (std::size_t i = 0; i < c.args.size(); ++i) {
        const ir::Node* a = c.args[i];
        const auto* param = i < callee->params.size() ? ir::get<ir::Param>(callee->params[i]) : nullptr;
        if (param == nullptr) throw Decline("a call with more arguments than " + name + " has parameters");
        const ir::TypeP pt = param->type ? param->type : param->sym->type;
        args.push_back(is_ptr(pt) ? value(a).text : convert(value(a), pt, a).text);
    }
    return Code{p_.function_name(name) + "(" + rust_emit::join(args) + ")", n.type};
}

}  // namespace cb::translate::backends::rust_c::detail
