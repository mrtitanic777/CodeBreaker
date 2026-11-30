// translate/backends/go_c_expr.cpp -- the expressions of the Go back end's C rule set: values, conditions, conversions, pointers, calls (see go_c.hpp).

#include <cstdint>
#include <cstdlib>

#include "translate/backends/go_c_internal.hpp"

namespace cb::translate::backends::go_c::detail {

namespace {

bool gce_is_cmp(std::string_view op) { return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">="; }

std::uint64_t gce_mask(unsigned bits) { return bits >= 64 ? ~std::uint64_t{0} : ((std::uint64_t{1} << bits) - 1); }

std::int64_t gce_wrap(std::uint64_t v, unsigned bits, bool is_signed) {
    v &= gce_mask(bits);
    if (is_signed && bits < 64 && (v >> (bits - 1)) != 0) v |= ~gce_mask(bits);
    return static_cast<std::int64_t>(v);
}

bool gce_is_sizeof(const ir::Node* n) {
    const auto* lit = ir::get<ir::Lit>(strip(n));
    return lit != nullptr && lit->text && lit->text->starts_with("sizeof");
}

std::uint64_t gce_size(const Program& p, const ir::TypeP& t) {
    if (const auto* prim = as_prim(t)) return prim->prim == ir::Prim::Bool ? 1 : bits_of(t) / 8;
    if (is_ptr(t)) return 8;
    if (const auto* a = as_array(t)) return a->count.value_or(0) * gce_size(p, a->elem);
    if (const ir::ClassDecl* cd = p.record(t)) {
        if (const auto* rec = cd->layout ? std::get_if<ir::RecordType>(&cd->layout->body) : nullptr) return rec->size;
    }
    throw Decline("the size of a type the runtime cannot compute");
}

}  // namespace

// ---- constants -------------------------------------------------------------------------------------------------------------

std::optional<std::int64_t> Writer::fold(const ir::Node* e) const {
    e = strip_paren(e);
    if (e == nullptr || !is_integer(e->type, p_.char_signed())) return std::nullopt;
    const unsigned bits = bits_of(e->type);
    const bool sgn = is_signed(e->type, p_.char_signed());
    if (const auto* lit = ir::get<ir::Lit>(e)) {
        if (const auto* i = std::get_if<std::int64_t>(&lit->value)) return gce_wrap(static_cast<std::uint64_t>(*i), bits, sgn);
        if (const auto* u = std::get_if<std::uint64_t>(&lit->value)) return gce_wrap(*u, bits, sgn);
        return std::nullopt;
    }
    if (const auto* c = ir::get<ir::Cast>(e)) {
        if (c->x == nullptr || !is_integer(c->x->type, p_.char_signed())) return std::nullopt;
        const auto v = fold(c->x);
        return v ? std::optional<std::int64_t>(gce_wrap(static_cast<std::uint64_t>(*v), bits, sgn)) : std::nullopt;
    }
    if (const auto* u = ir::get<ir::Unary>(e)) {
        const auto v = fold(u->x);
        if (!v) return std::nullopt;
        const auto x = static_cast<std::uint64_t>(*v);
        if (u->op == "-") return gce_wrap(~x + 1, bits, sgn);
        if (u->op == "~") return gce_wrap(~x, bits, sgn);
        if (u->op == "+") return gce_wrap(x, bits, sgn);
        return std::nullopt;
    }
    if (const auto* b = ir::get<ir::Binary>(e)) {
        const auto l = fold(b->left), r = fold(b->right);
        if (!l || !r) return std::nullopt;
        const auto x = static_cast<std::uint64_t>(*l), y = static_cast<std::uint64_t>(*r);
        const std::string& op = b->op;
        if (op == "+") return gce_wrap(x + y, bits, sgn);
        if (op == "-") return gce_wrap(x - y, bits, sgn);
        if (op == "*") return gce_wrap(x * y, bits, sgn);
        if (op == "&") return gce_wrap(x & y, bits, sgn);
        if (op == "|") return gce_wrap(x | y, bits, sgn);
        if (op == "^") return gce_wrap(x ^ y, bits, sgn);
        if (op == "<<" && y < bits) return gce_wrap(x << y, bits, sgn);
        if (op == ">>" && y < bits) return sgn ? gce_wrap(static_cast<std::uint64_t>(*l >> y), bits, sgn) : gce_wrap((x & gce_mask(bits)) >> y, bits, sgn);
        if ((op == "/" || op == "%") && y != 0 && !(sgn && *r == -1)) {
            if (sgn) return gce_wrap(static_cast<std::uint64_t>(op == "/" ? *l / *r : *l % *r), bits, sgn);
            const std::uint64_t ux = x & gce_mask(bits), uy = y & gce_mask(bits);
            return gce_wrap(op == "/" ? ux / uy : ux % uy, bits, sgn);
        }
    }
    return std::nullopt;
}

std::string Writer::int_text(std::int64_t bits, const ir::TypeP& type) const {
    if (is_signed(type, p_.char_signed())) return std::to_string(bits);
    return std::to_string(static_cast<std::uint64_t>(bits) & gce_mask(bits_of(type)));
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

std::string Writer::iife(const std::string& type_text, const std::string& body) const { return "func() " + type_text + " { " + body + " }()"; }

std::string Writer::var_key(const ir::Sym& sym) const {
    if (sym.kind == ir::SymKind::Global) return "G:" + sym.name;
    return "L:" + sym.owner.value_or(fn_ && fn_->name ? *fn_->name : std::string()) + "." + sym.name;
}

std::string Writer::local_name(const ir::Sym& sym) const {
    if (const auto it = statics_.find(sym.name); it != statics_.end() && sym.kind == ir::SymKind::Local) return it->second;
    return go_emit::ident(sym.name);
}

// ---- conversions -----------------------------------------------------------------------------------------------------------

Code Writer::typed(Code c) {
    if (!c.bare) return c;
    c.text = p_.gtype(c.type) + "(" + c.text + ")";
    c.bare = false;
    c.prec = kAtom;
    return c;
}

Code Writer::convert(Code c, const ir::TypeP& to, const ir::Node* source) {
    if (!to || !c.type) return c;
    if (std::holds_alternative<ir::VoidType>(to->body)) return c;
    const auto* tp = as_prim(to);
    const auto* fp = as_prim(c.type);
    if (tp == nullptr || fp == nullptr) return c;   // structs, pointers (pointer_value), function values: as they are
    const bool to_bool = tp->prim == ir::Prim::Bool, from_bool = fp->prim == ir::Prim::Bool;
    if (source != nullptr && is_integer(to, p_.char_signed()) && is_integer(source->type, p_.char_signed())) {
        if (const auto f = fold(source)) {
            // the constant as a value of the new type
            const std::int64_t v = gce_wrap(static_cast<std::uint64_t>(*f), bits_of(to), is_signed(to, p_.char_signed()));
            const std::string t = int_text(v, to);
            return Code{t, to, t[0] == '-' ? kUnary : kAtom, true};
        }
    }
    if (p_.gtype(to) == p_.gtype(c.type)) {
        c.type = to;
        return c;
    }
    if (c.bare && is_float(c.type) && is_integer(to, p_.char_signed())) {   // a floating constant cut to an integer, as C cuts it
        const double d = std::strtod(c.text.c_str(), nullptr);
        const std::string t = int_text(gce_wrap(static_cast<std::uint64_t>(static_cast<std::int64_t>(d)), bits_of(to), is_signed(to, p_.char_signed())), to);
        return Code{t, to, t[0] == '-' ? kUnary : kAtom, true};
    }
    if (to_bool) {
        c.text = wrap(c, kCmp + 1) + " != 0";
        c.prec = kCmp;
        c.type = to;
        return c;
    }
    if (from_bool) c = Code{"crt.B2I(" + c.text + ")", ir::i32_type(), kAtom};
    if (p_.gtype(to) == p_.gtype(c.type)) {
        c.type = to;
        return c;
    }
    c = typed(c);
    return Code{p_.gtype(to) + "(" + c.text + ")", to, kAtom};
}

// ---- pointers --------------------------------------------------------------------------------------------------------------

Cls Writer::class_of(const ir::Node* e) const {
    const ir::Node* s = strip_paren(e);
    const auto keys = PointerForms::keys_of(s, fn_ && fn_->name ? *fn_->name : std::string());
    if (!keys.empty()) return p_.cls(keys[0]);
    if (const auto* c = ir::get<ir::Cast>(s)) {
        if (c->x != nullptr && is_array(c->x->type)) return Cls::Span;
        if (c->x != nullptr && ir::is<ir::Call>(strip_paren(c->x))) {
            const auto* call = ir::get<ir::Call>(strip_paren(c->x));
            if (call->sym && lib_of(call->sym->name) == Lib::Malloc) return !call->args.empty() && gce_is_sizeof(call->args[0]) ? Cls::Object : Cls::Span;
            return Cls::Span;
        }
        if (c->x != nullptr && is_ptr(c->x->type)) return class_of(c->x);
    }
    if (const auto* b = ir::get<ir::Binary>(s)) {
        (void)b;
        return Cls::Span;
    }
    return Cls::Object;
}

Code Writer::pointer_value(const ir::Node* e, Cls want) {
    const ir::Node* s = strip_paren(e);
    if (is_null(s)) return Code{"nil", e->type};
    if (const auto* c = ir::get<ir::Cast>(s)) {
        const ir::Node* x = strip_paren(c->x);
        if (is_array(x->type)) {
            const auto* lit = ir::get<ir::Lit>(x);
            const Code a = value(x);
            if (lit != nullptr && std::holds_alternative<std::string>(lit->value)) return Code{a.text, s->type};
            if (want == Cls::Span) return Code{wrap(a, kAtom) + "[:]", s->type};
            return Code{"&" + wrap(a, kAtom) + "[0]", s->type, kUnary};
        }
        if (const auto* call = ir::get<ir::Call>(x); call != nullptr && call->sym && call->target == nullptr &&
                                                        (lib_of(call->sym->name) == Lib::Malloc || lib_of(call->sym->name) == Lib::Calloc)) {
            const auto* ptr = as_ptr(s->type);
            if (ptr == nullptr) throw Decline("memory allocated into something that is not a pointer");
            const std::string elem = p_.gtype(ptr->to);
            if (want == Cls::Object) {
                if (lib_of(call->sym->name) == Lib::Calloc || !call->args.empty()) {
                    if (lib_of(call->sym->name) == Lib::Malloc && !gce_is_sizeof(call->args[0])) throw Decline("memory for several objects held by a pointer to one");
                }
                return Code{"new(" + elem + ")", s->type};
            }
            std::string count;
            const std::uint64_t unit = gce_size(p_, ptr->to);
            if (lib_of(call->sym->name) == Lib::Calloc) {
                count = call->args.size() > 0 ? value(call->args[0]).text : "0";
            } else {
                const ir::Node* size = strip(call->args[0]);
                const auto* b = ir::get<ir::Binary>(size);
                if (b != nullptr && b->op == "*" && gce_is_sizeof(b->right)) count = value(b->left).text;
                else if (b != nullptr && b->op == "*" && gce_is_sizeof(b->left)) count = value(b->right).text;
                else count = "(" + value(call->args[0]).text + ") / " + std::to_string(unit);
            }
            return Code{"make([]" + elem + ", " + count + ")", s->type};
        }
        if (is_ptr(x->type)) return pointer_value(x, want);
        throw Decline("a number used as a pointer");
    }
    if (const auto* call = ir::get<ir::Call>(s); call != nullptr && call->sym && call->target == nullptr && lib_of(call->sym->name) == Lib::Malloc)
        throw Decline("malloc's result held as a void pointer");
    if (const auto* u = ir::get<ir::Unary>(s)) {
        if (u->op == "&") {
            const ir::Node* operand = strip_paren(u->x);
            if (const auto* idx = ir::get<ir::Index>(operand)) {
                const std::vector<ir::Node*> ix = ir::statements(idx->index);
                if (ix.size() != 1) throw Decline("an index with several arguments");
                const std::string base = wrap(is_ptr(idx->arr->type) ? pointer_value(idx->arr, Cls::Span) : value(idx->arr), kAtom);
                const std::string i = value(ix[0]).text;
                Code r{"&" + base + "[" + i + "]", s->type, kUnary};
                r.as_span = base + "[" + i + ":]";
                return want == Cls::Span ? Code{r.as_span, s->type} : r;
            }
            if (const auto* d = ir::get<ir::Unary>(operand); d != nullptr && d->op == "*") return pointer_value(d->x, want);
            if (is_array(operand->type)) throw Decline("the address of a whole array");
            return Code{"&" + wrap(value(operand), kAtom), s->type, kUnary};
        }
        if (u->op == "++" || u->op == "--") return incdec_value(*u);
    }
    if (const auto* b = ir::get<ir::Binary>(s); b != nullptr && (b->op == "+" || b->op == "-")) {
        const bool left = is_ptr(b->left->type);
        const ir::Node* pointer = left ? b->left : b->right;
        const ir::Node* count = left ? b->right : b->left;
        const std::string base = wrap(pointer_value(pointer, Cls::Span), kAtom);
        return Code{base + "[" + value(count).text + ":]", s->type};
    }
    if (const auto* k = ir::get<ir::Cond>(s)) {
        const std::string type_text = p_.gtype(s->type, want);
        return Code{iife(type_text, "if " + cond(k->cond).text + " { return " + pointer_value(k->then, want).text + " }; return " + pointer_value(k->orelse, want).text), s->type};
    }
    return natural(s);
}

// ---- values ----------------------------------------------------------------------------------------------------------------

Code Writer::literal(const ir::Lit& l, const ir::TypeP& type) {
    if (std::holds_alternative<std::monostate>(l.value)) return Code{"nil", type};
    if (const auto* b = std::get_if<bool>(&l.value)) return Code{*b ? "true" : "false", type};
    if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
        if (is_float(type)) return Code{go_emit::float_text(static_cast<double>(*i), false), type, kAtom, true};
        return Code{std::to_string(*i), type, *i < 0 ? kUnary : kAtom, true};
    }
    if (const auto* u = std::get_if<std::uint64_t>(&l.value)) return Code{std::to_string(*u), type, kAtom, true};
    if (const auto* d = std::get_if<double>(&l.value)) {
        const auto* prim = as_prim(type);
        return Code{go_emit::float_text(*d, prim != nullptr && prim->prim == ir::Prim::F32), type, *d < 0 ? kUnary : kAtom, true};
    }
    if (const auto* s = std::get_if<std::string>(&l.value)) return Code{"crt.CStr(" + go_emit::go_bytes(*s) + ")", type};
    throw Decline("a literal of a kind the Go back end does not read");
}

Code Writer::value(const ir::Node* e) {
    if (e == nullptr) throw Decline("an expression that is missing");
    if (const auto* p = ir::get<ir::Paren>(e)) return value(p->x);
    if (is_ptr(e->type) && !ir::is<ir::Lit>(e)) return pointer_value(e, class_of(e));
    if (ir::is<ir::Unary>(e) || ir::is<ir::Binary>(e) || ir::is<ir::Cast>(e)) {
        if (const auto f = fold(e)) {
            const std::string t = int_text(*f, e->type);
            return Code{t, e->type, t[0] == '-' ? kUnary : kAtom, true};
        }
    }
    return natural(e);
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
        std::string base;
        const ir::Node* obj = strip_paren(s->obj);
        if (const auto* d = ir::get<ir::Unary>(obj); d != nullptr && d->op == "*") {
            const Cls c = class_of(d->x);
            const Code ptr = pointer_value(d->x, c);
            base = c == Cls::Span ? wrap(ptr, kAtom) + "[0]" : wrap(ptr, kAtom);
        } else {
            base = wrap(value(obj), kAtom);
        }
        return Code{base + "." + go_emit::field_ident(s->sym->name), type};
    }
    if (const auto* i = ir::get<ir::Index>(e)) {
        const std::vector<ir::Node*> ix = ir::statements(i->index);
        if (ix.size() != 1) throw Decline("an index with several arguments");
        const std::string base = wrap(is_ptr(i->arr->type) ? pointer_value(i->arr, Cls::Span) : value(i->arr), kAtom);
        return Code{base + "[" + value(ix[0]).text + "]", type};
    }
    if (const auto* u = ir::get<ir::Unary>(e)) return unary(*u, *e);
    if (const auto* b = ir::get<ir::Binary>(e)) return binary(*b, *e);
    if (const auto* c = ir::get<ir::Cast>(e)) return cast(*c, *e);
    if (const auto* c = ir::get<ir::Call>(e)) return call(*c, *e);
    if (const auto* a = ir::get<ir::Assign>(e)) return assign_value(*a);
    if (const auto* k = ir::get<ir::Cond>(e)) {
        const std::string type_text = p_.gtype(type);
        return Code{iife(type_text, "if " + cond(k->cond).text + " { return " + convert(value(k->then), type, k->then).text + " }; return " + convert(value(k->orelse), type, k->orelse).text), type};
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
        if (gce_is_cmp(b->op)) {
            if (is_ptr(b->left->type) || is_ptr(b->right->type)) {
                const bool lnull = is_null(b->left), rnull = is_null(b->right);
                if (!lnull && !rnull) {
                    if (class_of(b->left) == Cls::Span || class_of(b->right) == Cls::Span) throw Decline("two pointers compared (Go slices cannot be)");
                }
                const std::string l = lnull ? "nil" : wrap(pointer_value(b->left, class_of(b->left)), kCmp + 1);
                const std::string r = rnull ? "nil" : wrap(pointer_value(b->right, class_of(b->right)), kCmp + 1);
                return Code{l + " " + b->op + " " + r, ir::bool_type(), kCmp};
            }
            Code l = value(b->left), r = value(b->right);
            if (l.bare && r.bare) l = typed(l);
            return Code{wrap(l, kCmp + 1) + " " + b->op + " " + wrap(r, kCmp + 1), ir::bool_type(), kCmp};
        }
    }
    if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && u->op == "!") {
        const Code x = cond(u->x);
        return Code{"!" + wrap(x, kUnary), ir::bool_type(), kUnary};
    }
    if (const auto* c = ir::get<ir::Cast>(e); c != nullptr && c->implicit) {
        const auto* prim = as_prim(e->type);
        if (prim != nullptr && prim->prim == ir::Prim::Bool && c->x != nullptr && !is_ptr(c->x->type)) {
            const auto* from = as_prim(c->x->type);
            if (from != nullptr && from->prim == ir::Prim::Bool) return cond(c->x);
        }
    }
    const auto* prim = as_prim(e->type);
    if (prim != nullptr && prim->prim == ir::Prim::Bool) return Code{value(e).text, ir::bool_type()};
    if (is_ptr(e->type)) {
        const Code p = pointer_value(e, class_of(e));
        return Code{wrap(p, kCmp + 1) + " != nil", ir::bool_type(), kCmp};
    }
    const Code v = value(e);
    return Code{wrap(v, kCmp + 1) + " != 0", ir::bool_type(), kCmp};
}

Code Writer::binary(const ir::Binary& b, const ir::Node& n) {
    const std::string& op = b.op;
    if (op == "&&" || op == "||" || gce_is_cmp(op)) return Code{"crt.B2I(" + cond(&n).text + ")", n.type, kAtom};
    if (op == ",") return Code{iife(p_.gtype(n.type), simple(b.left) + "; return " + value(b.right).text), n.type};
    if ((op == "+" || op == "-") && (is_ptr(b.left->type) || is_ptr(b.right->type))) return pointer_value(&n, Cls::Span);
    Code l = value(b.left), r = value(b.right);
    const bool shift = op == "<<" || op == ">>";
    if (shift) l = typed(l);
    if (l.bare && r.bare) {
        l = typed(l);
    }
    if (!shift && !l.bare && r.bare) { /* the constant takes the operand's type */ }
    const int prec = (op == "*" || op == "/" || op == "%" || op == "<<" || op == ">>" || op == "&") ? kMul : kAdd;
    Code out{wrap(l, prec) + " " + op + " " + wrap(r, prec + 1), n.type, prec, l.bare && r.bare};
    return out;
}

Code Writer::unary(const ir::Unary& u, const ir::Node& n) {
    const std::string& op = u.op;
    if (op == "!") return Code{"crt.B2I(" + cond(&n).text + ")", n.type};
    if (op == "++" || op == "--") return incdec_value(u);
    if (op == "*") {
        const Cls c = class_of(u.x);
        const Code p = pointer_value(u.x, c);
        if (c == Cls::Span) return Code{wrap(p, kAtom) + "[0]", n.type};
        return Code{"*" + wrap(p, kUnary), n.type, kUnary};
    }
    if (op == "&") return pointer_value(&n, Cls::Object);
    Code x = value(u.x);
    if (op == "+") return x;
    if (op == "-") {
        if (x.bare && is_float(n.type) == false) x = typed(x);
        return Code{"-" + wrap(x, kUnary), n.type, kUnary, x.bare};
    }
    if (op == "~") return Code{"^" + wrap(typed(x), kUnary), n.type, kUnary};
    throw Decline("the unary operator " + op);
}

Code Writer::cast(const ir::Cast& c, const ir::Node& n) {
    const ir::TypeP to = n.type;
    if (to && std::holds_alternative<ir::VoidType>(to->body)) throw Decline("a value cast to void used as a value");
    if (is_ptr(to)) return pointer_value(&n, class_of(&n));
    if (const auto* cp = as_prim(to); cp != nullptr && cp->prim == ir::Prim::Bool) {
        const Code t = cond(c.x);
        return Code{t.text, to, t.prec};
    }
    if (is_ptr(c.x->type) || is_array(c.x->type)) throw Decline("a pointer converted to a number");
    return convert(value(c.x), to, c.x);
}

// ---- assignment ------------------------------------------------------------------------------------------------------------

std::string Writer::lvalue(const ir::Node* target) { return value(target).text; }

std::string Writer::assign_text(const ir::Assign& a) {
    const ir::TypeP t = a.target->type;
    const std::string lv = lvalue(a.target);
    if (!a.op) {
        if (is_ptr(t)) return lv + " = " + pointer_value(a.value, class_of(a.target)).text;
        if (const auto* ct = ir::get<ir::Cond>(strip_paren(a.value)); ct != nullptr && false) return {};
        return lv + " = " + convert(value(a.value), t, a.value).text;
    }
    const std::string& op = *a.op;
    if (is_ptr(t)) {
        if (op != "+") throw Decline("a pointer stepped backwards (a slice cannot go back)");
        return lv + " = " + wrap(pointer_value(a.target, Cls::Span), kAtom) + "[" + value(a.value).text + ":]";
    }
    Code r = value(a.value);
    const bool shift = op == "<<" || op == ">>";
    const std::string tt = p_.gtype(t);
    if (shift || r.bare || p_.gtype(r.type) == tt) return lv + " " + op + "= " + r.text;
    if (!pure(a.target)) throw Decline("a compound assignment on a target with side effects and a mixed type");
    const std::string ot = p_.gtype(r.type);
    return lv + " = " + tt + "(" + ot + "(" + lv + ") " + op + " " + wrap(r, kMul + 1) + ")";
}

Code Writer::assign_value(const ir::Assign& a) {
    if (!pure(a.target)) throw Decline("an assignment used as a value on a target with side effects");
    const std::string lv = lvalue(a.target);
    return Code{iife(is_ptr(a.target->type) ? p_.gtype(a.target->type, class_of(a.target)) : p_.gtype(a.target->type), assign_text(a) + "; return " + lv), a.target->type};
}

std::string Writer::incdec_text(const ir::Unary& u) {
    const std::string lv = lvalue(u.x);
    if (is_ptr(u.x->type)) return lv + " = " + wrap(pointer_value(u.x, Cls::Span), kAtom) + "[1:]";
    return lv + (u.op == "++" ? "++" : "--");
}

Code Writer::incdec_value(const ir::Unary& u) {
    if (!pure(u.x)) throw Decline("an increment used as a value on a target with side effects");
    const std::string lv = lvalue(u.x);
    const std::string tt = is_ptr(u.x->type) ? p_.gtype(u.x->type, class_of(u.x)) : p_.gtype(u.x->type);
    if (u.postfix) return Code{iife(tt, "r := " + lv + "; " + incdec_text(u) + "; return r"), u.x->type};
    return Code{iife(tt, incdec_text(u) + "; return " + lv), u.x->type};
}

// ---- aggregates ------------------------------------------------------------------------------------------------------------

Code Writer::aggregate(const ir::Node& n) {
    const auto* nw = ir::get<ir::New>(&n);
    if (nw == nullptr || !nw->sym || !nw->sym->name.starts_with("<aggregate")) throw Decline("an allocation expression in a C program");
    if (nw->sym->name != "<aggregate>") throw Decline("a union initialiser");
    const ir::ClassDecl* cd = p_.record(n.type);
    if (cd == nullptr) throw Decline("a struct initialiser of a type the program does not define");
    const std::string owner = cd->qname.value_or(cd->name.value_or(""));
    std::vector<std::string> fields;
    for (std::size_t i = 0; i < nw->args.size() && i < cd->members.size(); ++i) {
        const auto* f = ir::get<ir::FieldDecl>(cd->members[i]);
        const ir::TypeP ft = f->type ? f->type : f->sym->type;
        const ir::Node* arg = nw->args[i];
        std::string v;
        if (is_ptr(ft)) {
            v = pointer_value(arg, p_.cls(p_.field_key(owner, f->sym->name))).text;
        } else if (is_array(ft) && ir::is<ir::Lit>(strip_paren(arg))) {
            const auto* lit = ir::get<ir::Lit>(strip_paren(arg));
            const auto* s = std::get_if<std::string>(&lit->value);
            if (s == nullptr) throw Decline("an array initialised by a number");
            std::string bytes;
            for (std::size_t k = 0; k < s->size(); ++k) {
                unsigned char c = static_cast<unsigned char>((*s)[k]);
                if (c >= 0xC2 && c < 0xE0 && k + 1 < s->size()) {
                    c = static_cast<unsigned char>(((c & 0x1F) << 6) | ((*s)[k + 1] & 0x3F));
                    ++k;
                }
                bytes += (bytes.empty() ? "" : ", ") + std::to_string(c);
            }
            v = p_.gtype(ft) + "{" + bytes + "}";
        } else {
            v = convert(value(arg), ft, arg).text;
        }
        fields.push_back(go_emit::field_ident(f->sym->name) + ": " + v);
    }
    return Code{p_.record_name(n.type) + "{" + go_emit::join(fields) + "}", n.type};
}

Code Writer::array_value(const ir::NewArray& a, const ir::TypeP& type) {
    const auto* at = as_array(type);
    if (at == nullptr || !a.dims.empty()) throw Decline("an array allocation in a C program");
    std::vector<std::string> items;
    for (const ir::Node* item : a.init) {
        if (is_ptr(at->elem)) throw Decline("an array of pointers with an initialiser");
        items.push_back(convert(value(item), at->elem, item).text);
    }
    return Code{p_.gtype(type) + "{" + go_emit::join(items) + "}", type};
}

Code Writer::global_value(const ir::Node* init, const ir::TypeP& type, Cls cls) {
    if (is_ptr(type)) return pointer_value(init, cls);
    if (is_array(type)) {
        const auto* lit = ir::get<ir::Lit>(strip_paren(init));
        if (lit != nullptr && std::holds_alternative<std::string>(lit->value)) {
            const std::string& s = std::get<std::string>(lit->value);
            std::string bytes;
            for (std::size_t k = 0; k < s.size(); ++k) {
                unsigned char c = static_cast<unsigned char>(s[k]);
                if (c >= 0xC2 && c < 0xE0 && k + 1 < s.size()) {
                    c = static_cast<unsigned char>(((c & 0x1F) << 6) | (s[k + 1] & 0x3F));
                    ++k;
                }
                bytes += (bytes.empty() ? "" : ", ") + std::to_string(c);
            }
            return Code{p_.gtype(type) + "{" + bytes + "}", type};
        }
    }
    return convert(value(init), type, init);
}

}  // namespace cb::translate::backends::go_c::detail
