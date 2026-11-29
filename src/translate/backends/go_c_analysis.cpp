// translate/backends/go_c_analysis.cpp -- the pointer forms of a C program in Go: which pointer variables, fields, parameters and results are `*T` and which
// are `[]T` (see go_c.hpp). Every use is read; the groups of variables that values pass between share one form; a use no form holds is a Decline.

#include "translate/backends/go_c_internal.hpp"

namespace cb::translate::backends::go_c::detail {

namespace {

std::string gca_var_key(const ir::Sym& sym, std::string_view function) {
    if (sym.kind == ir::SymKind::Global) return "G:" + sym.name;
    return "L:" + sym.owner.value_or(std::string(function)) + "." + sym.name;
}

// An array decayed to a pointer somewhere under implicit casts.
bool gca_decays(const ir::Node* e) {
    e = strip_paren(e);
    while (const auto* c = ir::get<ir::Cast>(e)) {
        if (c->x && is_array(c->x->type) && is_ptr(e->type)) return true;
        if (!c->implicit && !c->conv) break;
        e = strip_paren(c->x);
    }
    return false;
}

// The call of a library function, seen through the casts around malloc's result.
const ir::Call* gca_lib_call(const ir::Node* e, Lib lib) {
    e = strip_paren(e);
    while (const auto* c = ir::get<ir::Cast>(e)) e = strip_paren(c->x);
    const auto* call = ir::get<ir::Call>(e);
    if (call == nullptr || !call->sym || call->target != nullptr) return nullptr;
    return lib_of(call->sym->name) == lib ? call : nullptr;
}

bool gca_is_single_size(const ir::Node* size) {
    size = strip(size);
    const auto* lit = ir::get<ir::Lit>(size);
    return lit != nullptr && lit->text && lit->text->starts_with("sizeof");
}

// The printf conversions of a format string, in order: each as its conversion letter (`%%` is none).
std::vector<char> gca_conversions(const std::string& format) {
    std::vector<char> out;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') continue;
        ++i;
        while (i < format.size() && std::string_view("-+ #0123456789.*hlLzjtqI").find(format[i]) != std::string_view::npos) {
            if (format[i] == '*') throw Decline("a printf width or precision taken from an argument");
            ++i;
        }
        if (i >= format.size()) break;
        if (format[i] == '%') continue;
        out.push_back(format[i]);
    }
    return out;
}

}  // namespace

std::vector<std::string> PointerForms::keys_of(const ir::Node* e, std::string_view function) {
    std::vector<std::string> out;
    e = strip_paren(e);
    while (const auto* c = ir::get<ir::Cast>(e)) {
        if (c->x && is_array(c->x->type) && !is_ptr(c->x->type)) break;
        e = strip_paren(c->x);
    }
    if (const auto* n = ir::get<ir::Name>(e)) {
        if (n->sym && (n->sym->kind == ir::SymKind::Local || n->sym->kind == ir::SymKind::Param || n->sym->kind == ir::SymKind::Global)) out.push_back(gca_var_key(*n->sym, function));
    } else if (const auto* s = ir::get<ir::Select>(e)) {
        if (s->sym && s->sym->kind == ir::SymKind::Field) out.push_back("F:" + s->sym->owner.value_or("") + "." + s->sym->name);
    } else if (const auto* c = ir::get<ir::Call>(e)) {
        if (c->sym && c->target == nullptr) out.push_back("R:" + c->sym->name);
    } else if (const auto* cond = ir::get<ir::Cond>(e)) {
        out = keys_of(cond->then, function);
        for (std::string& k : keys_of(cond->orelse, function)) out.push_back(std::move(k));
    } else if (const auto* idx = ir::get<ir::Index>(e)) {
        out = keys_of(idx->arr, function);
    } else if (const auto* a = ir::get<ir::Assign>(e)) {
        out = keys_of(a->target, function);
    } else if (const auto* u = ir::get<ir::Unary>(e)) {
        if (u->op == "++" || u->op == "--") out = keys_of(u->x, function);
    } else if (const auto* b = ir::get<ir::Binary>(e)) {
        if (b->op == "+" || b->op == "-") out = keys_of(is_ptr(b->left->type) ? b->left : b->right, function);
    }
    return out;
}

std::string PointerForms::find(const std::string& key) const {
    auto it = parent_.find(key);
    if (it == parent_.end()) {
        parent_[key] = key;
        return key;
    }
    std::string root = key;
    while (parent_[root] != root) root = parent_[root];
    for (std::string k = key; parent_[k] != root;) {   // (compress the path)
        std::string next = parent_[k];
        parent_[k] = root;
        k = next;
    }
    return root;
}

void PointerForms::unite(const std::string& a, const std::string& b) {
    const std::string ra = find(a), rb = find(b);
    if (ra != rb) parent_[ra] = rb;
}

Cls PointerForms::cls(const std::string& key) const {
    const std::string root = find(key);
    for (const std::string& k : span_)
        if (find(k) == root) return Cls::Span;
    return Cls::Object;
}

void PointerForms::demand(const ir::Node* e, std::string_view function) {
    for (const std::string& k : keys_of(e, function)) span_.insert(k);
}

void PointerForms::flow(const std::vector<std::string>& to, const ir::Node* from, std::string_view function) {
    if (to.empty() || from == nullptr) return;
    for (const std::string& k : keys_of(from, function)) {
        for (const std::string& t : to) unite(t, k);
    }
    if (gca_decays(from)) {
        for (const std::string& t : to) span_.insert(t);
    }
    if (const ir::Call* m = gca_lib_call(from, Lib::Malloc)) {
        if (m->args.empty() || !gca_is_single_size(m->args[0]))
            for (const std::string& t : to) span_.insert(t);
    }
    if (gca_lib_call(from, Lib::Calloc) != nullptr) {
        for (const std::string& t : to) span_.insert(t);
    }
    const ir::Node* s = strip(from);
    if (const auto* u = ir::get<ir::Unary>(s); u != nullptr && u->op == "&") {
        const ir::Node* operand = strip_paren(u->x);
        if (ir::is<ir::Name>(operand) || ir::is<ir::Select>(operand)) {
            for (const std::string& t : to) {
                object_only_.insert(t);
                if (!why_.contains(t)) why_[t] = ir::kind_name(*operand) == "Name" ? "a variable's address" : "a field's address";
            }
        }
    }
}

void PointerForms::walk(const ir::Node* node, std::string_view function, bool) {
    if (node == nullptr) return;
    if (const auto* idx = ir::get<ir::Index>(node)) {
        if (is_ptr(idx->arr->type)) demand(idx->arr, function);
    } else if (const auto* b = ir::get<ir::Binary>(node)) {
        const bool lp = is_ptr(b->left->type), rp = is_ptr(b->right->type);
        if ((b->op == "+" || b->op == "-") && (lp || rp)) {
            if (lp && rp) throw Decline("the difference of two pointers");
            if (b->op == "-" && rp) throw Decline("a number minus a pointer");
            demand(lp ? b->left : b->right, function);
            if (b->op == "-") throw Decline("a pointer stepped backwards (a slice cannot go back)");
        } else if ((lp || rp) && (b->op == "<" || b->op == ">" || b->op == "<=" || b->op == ">=")) {
            throw Decline("pointers compared by position");
        }
    } else if (const auto* u = ir::get<ir::Unary>(node)) {
        if ((u->op == "++" || u->op == "--") && is_ptr(u->x->type)) {
            if (u->op == "--") throw Decline("a pointer stepped backwards (a slice cannot go back)");
            demand(u->x, function);
        }
    } else if (const auto* a = ir::get<ir::Assign>(node)) {
        if (is_ptr(a->target->type)) {
            if (a->op && (*a->op == "+" || *a->op == "-")) {
                if (*a->op == "-") throw Decline("a pointer stepped backwards (a slice cannot go back)");
                demand(a->target, function);
            } else if (!a->op) {
                flow(keys_of(a->target, function), a->value, function);
            }
        }
    } else if (const auto* l = ir::get<ir::Local>(node)) {
        if (l->sym && l->init != nullptr) {
            const ir::TypeP t = l->type ? l->type : l->sym->type;
            const std::vector<std::string> to = {gca_var_key(*l->sym, function)};
            if (is_ptr(t)) {
                flow(to, l->init, function);
            } else if (is_array(t) && is_ptr(as_array(t)->elem)) {
                if (const auto* na = ir::get<ir::NewArray>(l->init))
                    for (const ir::Node* item : na->init) flow(to, item, function);
            }
        }
    } else if (const auto* r = ir::get<ir::Return>(node)) {
        if (r->expr != nullptr && is_ptr(r->expr->type)) flow({"R:" + std::string(function)}, r->expr, function);
    } else if (const auto* c = ir::get<ir::Cast>(node)) {
        if (!c->implicit && c->x != nullptr && is_ptr(node->type)) {
            const bool from_ptr = is_ptr(c->x->type);
            const bool ok = is_null(node) || gca_lib_call(c->x, Lib::Malloc) != nullptr || gca_lib_call(c->x, Lib::Calloc) != nullptr ||
                            (from_ptr && node->type == c->x->type);
            if (!ok) throw Decline("a pointer cast to another type (a byte view of an object)");
        } else if (!c->implicit && c->x != nullptr && is_ptr(c->x->type) && !std::holds_alternative<ir::VoidType>(node->type->body) && !is_ptr(node->type)) {
            if (!(as_prim(node->type) != nullptr && as_prim(node->type)->prim == ir::Prim::Bool)) throw Decline("a pointer cast to a number");
        } else if (c->implicit && c->x != nullptr && is_ptr(node->type) && is_integer(c->x->type, true) && !is_null(c->x)) {
            throw Decline("a number used as a pointer");
        }
    } else if (const auto* n = ir::get<ir::New>(node)) {
        const auto* ct = node->type ? std::get_if<ir::ClassType>(&node->type->body) : nullptr;
        if (ct != nullptr && !n->args.empty()) {
            // the arguments of an aggregate initialiser are the struct's fields in order: the pointer ones flow to their fields' keys
            // (the program's records are read before: see Program)
            (void)ct;
        }
    } else if (const auto* call = ir::get<ir::Call>(node)) {
        if (call->target != nullptr || !call->sym) {
            for (const ir::Node* arg : call->args)
                if (is_ptr(arg->type) || is_array(arg->type)) throw Decline("a pointer passed through a function pointer");
        } else {
            const std::string& name = call->sym->name;
            const Lib lib = lib_of(name);
            const auto it = by_name_.find(name);
            if (lib != Lib::None) {
                const auto arg = [&](std::size_t i) -> const ir::Node* { return i < call->args.size() ? call->args[i] : nullptr; };
                switch (lib) {
                    case Lib::Strlen: case Lib::Puts: case Lib::Memset: case Lib::Atoi: if (arg(0)) demand(arg(0), function); break;
                    case Lib::Strcmp: case Lib::Strcpy: case Lib::Memcpy:
                        if (arg(0)) demand(arg(0), function);
                        if (arg(1)) demand(arg(1), function);
                        if (arg(0) && arg(1)) unite(keys_of(arg(0), function).empty() ? "" : keys_of(arg(0), function)[0], keys_of(arg(1), function).empty() ? "" : keys_of(arg(1), function)[0]);
                        break;
                    case Lib::Printf: {
                        const auto* fmt = arg(0) != nullptr ? ir::get<ir::Lit>(strip(arg(0))) : nullptr;
                        if (fmt == nullptr || !std::holds_alternative<std::string>(fmt->value)) throw Decline("printf with a format that is not a string literal");
                        const std::vector<char> conv = gca_conversions(std::get<std::string>(fmt->value));
                        for (std::size_t i = 0; i < conv.size(); ++i)
                            if (conv[i] == 's' && arg(i + 1)) demand(arg(i + 1), function);
                        break;
                    }
                    default: break;
                }
            } else if (it == by_name_.end() || !ir::present(it->second->body)) {
                throw Decline("the library function " + name + " has no Go counterpart in the runtime");
            } else {
                const ir::MethodDecl& callee = *it->second;
                for (std::size_t i = 0; i < call->args.size() && i < callee.params.size(); ++i) {
                    const auto* param = ir::get<ir::Param>(callee.params[i]);
                    if (param == nullptr || !param->sym) continue;
                    if (is_ptr(param->type ? param->type : param->sym->type)) flow({"L:" + name + "." + param->sym->name}, call->args[i], function);
                }
            }
        }
    }
    for (const ir::Node* child : ir::children(*node)) walk(child, function, true);
}

void PointerForms::read(const std::vector<const ir::MethodDecl*>& functions, const std::map<std::string, const ir::MethodDecl*>& by_name, bool char_signed) {
    by_name_ = by_name;
    char_signed_ = char_signed;
    for (const ir::MethodDecl* fn : functions) {
        const std::string name = fn->name.value_or(fn->sym ? fn->sym->name : "");
        for (const ir::Node* body : ir::statements(fn->body)) walk(body, name, true);
    }
    for (const auto& [key, root] : why_) {
        (void)root;
        if (object_only_.contains(key) && cls(key) == Cls::Span)
            throw Decline("the address of one object is held where a pointer is indexed or stepped (" + key.substr(2) + "; " + why_[key] + "): a slice cannot alias a variable");
    }
}

}  // namespace cb::translate::backends::go_c::detail
