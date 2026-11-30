// translate/backends/go_c_stmt.cpp -- the functions and statements of the Go back end's C rule set (see go_c.hpp).

#include <algorithm>

#include "translate/backends/go_c_internal.hpp"

namespace cb::translate::backends::go_c::detail {

namespace {

std::string gcs_in(std::size_t depth) { return go_emit::indent_of(depth); }

bool gcs_is_loop(const ir::Node* n) { return ir::is<ir::While>(n) || ir::is<ir::DoWhile>(n) || ir::is<ir::For>(n); }

// A statement list as the statements inside one pair of braces: a lone Block's own.
std::vector<ir::Node*> gcs_flat(const ir::Suite& s) {
    std::vector<ir::Node*> list = ir::statements(s);
    if (list.size() == 1) {
        if (const auto* b = ir::get<ir::Block>(list[0])) return b->stmts;
    }
    return list;
}

// Whether a `break` meant for this construct is somewhere in `node` (not inside a loop or switch of its own).
bool gcs_breaks_here(const ir::Node* node, bool top) {
    if (node == nullptr) return false;
    if (ir::is<ir::Break>(node)) return true;
    if (!top && (gcs_is_loop(node) || ir::is<ir::Switch>(node))) return false;
    for (const ir::Node* c : ir::children(*node))
        if (gcs_breaks_here(c, false)) return true;
    return false;
}

}  // namespace

bool Writer::continues_here(const ir::Node* node) const {
    if (node == nullptr) return false;
    if (ir::is<ir::Continue>(node)) return true;
    if (gcs_is_loop(node)) return false;
    for (const ir::Node* c : ir::children(*node))
        if (continues_here(c)) return true;
    return false;
}

Writer::Writer(Program& program, const ir::MethodDecl* fn) : p_(program), fn_(fn) {
    if (fn_ == nullptr) return;
    fn_name_ = fn_->name.value_or(fn_->sym ? fn_->sym->name : "");
    for (const ir::Node* s : ir::statements(fn_->body)) {
        find_reads(s, false);
        find_labels(s);
        for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(s))) {
            if (const auto* l = ir::get<ir::Local>(x); l != nullptr && l->sym && has_mod(l->mods, "static")) statics_[l->sym->name] = go_emit::ident(fn_name_) + "_" + go_emit::ident(l->sym->name);
        }
    }
    check_gotos(nullptr);
}

void Writer::find_reads(const ir::Node* node, bool) {
    if (node == nullptr) return;
    if (const auto* a = ir::get<ir::Assign>(node); a != nullptr && !a->op) {
        if (const auto* n = ir::get<ir::Name>(strip_paren(a->target)); n != nullptr) {
            find_reads(a->value, false);
            return;
        }
    }
    if (const auto* n = ir::get<ir::Name>(node); n != nullptr && n->sym) note_read(n->sym->name);
    for (const ir::Node* c : ir::children(*node)) find_reads(c, false);
}

void Writer::find_labels(const ir::Node* node) {
    if (node == nullptr) return;
    if (const auto* g = ir::get<ir::Goto>(node)) {
        has_goto_ = true;
        labels_used_.insert(g->label.value_or("L"));
    }
    for (const ir::Node* c : ir::children(*node)) find_labels(c);
}

void Writer::check_gotos(const ir::Node*) {
    if (!has_goto_ || fn_ == nullptr) return;
    // a goto may not jump into a block, nor forward over a declaration of the block its label is in
    std::function<void(const std::vector<ir::Node*>&, std::vector<std::set<std::string>>&)> check_list;
    std::function<void(const ir::Node*, std::vector<std::set<std::string>>&)> check_node = [&](const ir::Node* node, std::vector<std::set<std::string>>& scopes) {
        if (node == nullptr) return;
        if (const auto* g = ir::get<ir::Goto>(node)) {
            bool found = false;
            for (const auto& s : scopes) found = found || s.contains(g->label.value_or("L"));
            if (!found) throw Decline("a goto into a block (Go forbids it)");
            return;
        }
        if (const auto* b = ir::get<ir::Block>(node)) {
            check_list(b->stmts, scopes);
            return;
        }
        if (const auto* c = ir::get<ir::Case>(node)) {
            check_list(c->body, scopes);
            return;
        }
        for (const ir::Node* c : ir::children(*node)) check_node(c, scopes);
    };
    check_list = [&](const std::vector<ir::Node*>& list, std::vector<std::set<std::string>>& scopes) {
        std::set<std::string> here;
        std::vector<std::pair<std::string, std::size_t>> at;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const ir::Node* s = list[i];
            while (const auto* l = ir::get<ir::Labeled>(s)) {
                here.insert(l->label.value_or(""));
                at.emplace_back(l->label.value_or(""), i);
                const auto body = ir::statements(l->body);
                s = body.size() == 1 ? body[0] : nullptr;
            }
        }
        for (const auto& [label, li] : at) {
            for (std::size_t i = 0; i < li; ++i) {
                const std::vector<ir::Node*> inside = ir::walk(const_cast<ir::Node*>(list[i]));
                const bool jumps = std::ranges::any_of(inside, [&](const ir::Node* x) {
                    const auto* g = ir::get<ir::Goto>(x);
                    return g != nullptr && g->label.value_or("L") == label;
                });
                if (!jumps) continue;
                for (std::size_t j = i + 1; j < li; ++j)
                    if (ir::is<ir::Local>(list[j])) throw Decline("a goto that jumps over a declaration (Go forbids it)");
            }
        }
        scopes.push_back(here);
        for (const ir::Node* s : list) check_node(s, scopes);
        scopes.pop_back();
    };
    std::vector<std::set<std::string>> scopes;
    check_list(gcs_flat(fn_->body), scopes);
}

// ---- the function ----------------------------------------------------------------------------------------------------------

bool Writer::terminates(const std::vector<ir::Node*>& list) const { return !list.empty() && terminates(list.back()); }

bool Writer::terminates(const ir::Node* s) const {
    if (s == nullptr) return false;
    if (ir::is<ir::Return>(s) || ir::is<ir::Goto>(s)) return true;
    if (const auto* b = ir::get<ir::Block>(s)) return terminates(b->stmts);
    if (const auto* l = ir::get<ir::Labeled>(s)) return terminates(ir::statements(l->body));
    if (const auto* i = ir::get<ir::If>(s)) {
        if (!ir::present(i->orelse)) return false;
        return terminates(ir::statements(i->then)) && terminates(ir::statements(i->orelse));
    }
    if (const auto* w = ir::get<ir::While>(s)) {
        const auto* lit = ir::get<ir::Lit>(strip(w->cond));
        const auto* v = lit ? std::get_if<std::int64_t>(&lit->value) : nullptr;
        return v != nullptr && *v != 0 && !gcs_breaks_here(w->body.index() == 0 ? std::get<0>(w->body) : nullptr, true) &&
               !(w->body.index() == 1 && std::ranges::any_of(std::get<1>(w->body), [](const ir::Node* x) { return gcs_breaks_here(x, true); }));
    }
    if (const auto* f = ir::get<ir::For>(s)) {
        if (f->cond != nullptr) return false;
        for (const ir::Node* x : ir::statements(f->body))
            if (gcs_breaks_here(x, true)) return false;
        return true;
    }
    return false;
}

Lines Writer::function() {
    const ir::MethodDecl& fn = *fn_;
    if (fn.sym && fn.sym->varargs) throw Decline("the program's own variadic function " + fn_name_);
    std::vector<std::string> params;
    for (const ir::Node* pn : fn.params) {
        const auto* param = ir::get<ir::Param>(pn);
        if (param == nullptr || !param->sym) throw Decline("a parameter that is not a Param");
        const ir::TypeP t = param->type ? param->type : param->sym->type;
        const std::string name = param->sym->name.empty() ? "_" : go_emit::ident(param->sym->name);
        params.push_back(name + " " + p_.gtype(t, p_.cls("L:" + fn_name_ + "." + param->sym->name)));
    }
    const bool has_result = fn.ret && !std::holds_alternative<ir::VoidType>(fn.ret->body);
    std::string head = "func " + p_.function_name(fn_name_) + "(" + go_emit::join(params) + ")";
    if (has_result) head += " " + p_.gtype(fn.ret, p_.cls("R:" + fn_name_));
    Lines out = {head + " {"};
    const std::vector<ir::Node*> body = gcs_flat(fn.body);
    stmts(body, out, 1);
    if (has_result && !terminates(body)) out.push_back(gcs_in(1) + (fn_name_ == "main" ? "return 0" : "panic(\"unreachable\")"));
    out.push_back("}");
    return out;
}

// ---- statements ------------------------------------------------------------------------------------------------------------

void Writer::stmts(std::span<ir::Node* const> list, Lines& out, std::size_t depth) {
    for (const ir::Node* s : list) stmt(s, out, depth);
}

void Writer::suite(const ir::Suite& s, Lines& out, std::size_t depth) {
    const std::vector<ir::Node*> list = gcs_flat(s);
    stmts(list, out, depth);
}

void Writer::stmt(const ir::Node* s, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    if (s == nullptr || ir::is<ir::Empty>(s) || ir::is<ir::Comment>(s)) return;
    if (const auto* b = ir::get<ir::Block>(s)) {
        out.push_back(in + "{");
        stmts(b->stmts, out, depth + 1);
        out.push_back(in + "}");
    } else if (const auto* l = ir::get<ir::Local>(s)) {
        local(*l, out, depth);
    } else if (const auto* e = ir::get<ir::ExprStmt>(s)) {
        expr_stmt(e->expr, out, depth);
    } else if (const auto* i = ir::get<ir::If>(s)) {
        if_stmt(*i, out, depth, "");
    } else if (const auto* w = ir::get<ir::While>(s)) {
        while_stmt(*w, out, depth);
    } else if (const auto* d = ir::get<ir::DoWhile>(s)) {
        do_while(*d, out, depth);
    } else if (const auto* f = ir::get<ir::For>(s)) {
        for_stmt(*f, out, depth);
    } else if (const auto* sw = ir::get<ir::Switch>(s)) {
        switch_stmt(*sw, out, depth);
    } else if (const auto* r = ir::get<ir::Return>(s)) {
        return_stmt(*r, out, depth);
    } else if (const auto* br = ir::get<ir::Break>(s)) {
        if (br->label || br->value) throw Decline("a break with a label or a value in C");
        out.push_back(in + "break");
    } else if (ir::is<ir::Continue>(s)) {
        out.push_back(in + "continue");
    } else if (const auto* g = ir::get<ir::Goto>(s)) {
        out.push_back(in + "goto " + go_emit::ident(g->label.value_or("L")));
    } else if (const auto* lb = ir::get<ir::Labeled>(s)) {
        const std::string name = lb->label.value_or("L");
        if (labels_used_.contains(name)) out.push_back(go_emit::indent_of(depth > 0 ? depth - 1 : 0) + go_emit::ident(name) + ":");
        stmts(ir::statements(lb->body), out, depth);
    } else if (const auto* u = ir::get<ir::Unsupported>(s)) {
        throw Decline("a construct the front end did not read: " + u->kind.value_or("?"));
    } else {
        throw Decline(std::string("a ") + std::string(ir::kind_name(*s)) + " statement the C rule set does not write");
    }
}

void Writer::local(const ir::Local& k, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    const ir::Sym& sym = *k.sym;
    const ir::TypeP t = k.type ? k.type : sym.type;
    if (has_mod(k.mods, "extern")) throw Decline("an external declaration inside a function");
    const Cls cls = p_.cls(var_key(sym));
    const std::string name = local_name(sym);
    if (has_mod(k.mods, "static")) {
        std::string line = "var " + name + " " + p_.gtype(t, cls);
        if (k.init != nullptr) line += " = " + global_value(k.init, t, cls).text;
        p_.hoisted_.push_back(line);
        return;
    }
    if (k.init == nullptr || (is_ptr(t) && is_null(k.init))) {
        out.push_back(in + "var " + name + " " + p_.gtype(t, cls));
    } else {
        const Code init = global_value(k.init, t, cls);
        const auto* lit = ir::get<ir::Lit>(strip_paren(k.init));
        if (init.bare || (is_ptr(t) && lit != nullptr)) out.push_back(in + "var " + name + " " + p_.gtype(t, cls) + " = " + init.text);
        else out.push_back(in + name + " := " + init.text);
    }
    if (!reads_.contains(sym.name)) out.push_back(in + "_ = " + name);
}

std::string Writer::simple(const ir::Node* e) {
    e = strip_paren(e);
    if (const auto* a = ir::get<ir::Assign>(e)) return assign_text(*a);
    if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) return incdec_text(*u);
    if (const auto* c = ir::get<ir::Cast>(e); c != nullptr && e->type && std::holds_alternative<ir::VoidType>(e->type->body)) {
        const ir::Node* x = strip_paren(c->x);
        if (ir::is<ir::Call>(x) || ir::is<ir::Assign>(x) || ir::is<ir::Unary>(x)) return simple(x);
        return "_ = " + value(x).text;
    }
    if (const auto* b = ir::get<ir::Binary>(e); b != nullptr && b->op == ",") return simple(b->left) + "; " + simple(b->right);
    if (ir::is<ir::Call>(e)) return value(e).text;
    return "_ = " + value(e).text;
}

void Writer::assign_cond(const std::string& lv, const ir::Cond& k, const ir::TypeP& type, Lines& out, std::size_t depth, bool ret) {
    const std::string in = gcs_in(depth);
    const auto arm = [&](const ir::Node* x) {
        const std::string v = is_ptr(type) ? pointer_value(x, class_of(x)).text : convert(value(x), type, x).text;
        return ret ? "return " + v : lv + " = " + v;
    };
    out.push_back(in + "if " + cond(k.cond).text + " {");
    out.push_back(in + "\t" + arm(k.then));
    if (ret) {
        out.push_back(in + "}");
        out.push_back(in + arm(k.orelse));
    } else {
        out.push_back(in + "} else {");
        out.push_back(in + "\t" + arm(k.orelse));
        out.push_back(in + "}");
    }
}

void Writer::expr_stmt(const ir::Node* e, Lines& out, std::size_t depth) {
    const ir::Node* s = strip_paren(e);
    if (const auto* a = ir::get<ir::Assign>(s); a != nullptr && !a->op && !is_ptr(a->target->type)) {
        if (const auto* k = ir::get<ir::Cond>(strip_paren(a->value))) {
            assign_cond(lvalue(a->target), *k, a->target->type, out, depth, false);
            return;
        }
    }
    if (const auto* b = ir::get<ir::Binary>(s); b != nullptr && b->op == ",") {
        expr_stmt(b->left, out, depth);
        expr_stmt(b->right, out, depth);
        return;
    }
    out.push_back(gcs_in(depth) + simple(s));
}

void Writer::return_stmt(const ir::Return& k, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    if (k.expr == nullptr) {
        out.push_back(in + "return");
        return;
    }
    const ir::TypeP rt = fn_->ret;
    const ir::Node* s = strip_paren(k.expr);
    if (const auto* c = ir::get<ir::Cond>(s); c != nullptr && !is_ptr(rt)) {
        assign_cond("", *c, rt, out, depth, true);
        return;
    }
    if (is_ptr(rt)) out.push_back(in + "return " + pointer_value(k.expr, p_.cls("R:" + fn_name_)).text);
    else out.push_back(in + "return " + convert(value(k.expr), rt, k.expr).text);
}

void Writer::if_stmt(const ir::If& k, Lines& out, std::size_t depth, const std::string& lead) {
    const std::string in = gcs_in(depth);
    out.push_back(in + lead + "if " + cond(k.cond).text + " {");
    suite(k.then, out, depth + 1);
    const std::vector<ir::Node*> els = ir::statements(k.orelse);
    if (els.empty()) {
        out.push_back(in + "}");
        return;
    }
    if (els.size() == 1 && ir::is<ir::If>(els[0])) {
        if_stmt(*ir::get<ir::If>(els[0]), out, depth, "} else ");
        return;
    }
    out.push_back(in + "} else {");
    suite(k.orelse, out, depth + 1);
    out.push_back(in + "}");
}

void Writer::while_stmt(const ir::While& k, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    const Code c = cond(k.cond);
    out.push_back(in + (c.text == "true" ? std::string("for {") : "for " + c.text + " {"));
    suite(k.body, out, depth + 1);
    out.push_back(in + "}");
}

void Writer::do_while(const ir::DoWhile& k, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    const Code c = cond(k.cond);
    bool continues = false;
    for (const ir::Node* s : ir::statements(k.body)) continues = continues || continues_here(s);
    if (continues) {
        const std::string again = "again" + (temps_ == 0 ? std::string() : std::to_string(temps_));
        ++temps_;
        out.push_back(in + "for " + again + " := true; " + again + " || " + wrap(c, kAnd + 1) + "; " + again + " = false {");
        suite(k.body, out, depth + 1);
        out.push_back(in + "}");
        return;
    }
    out.push_back(in + "for {");
    suite(k.body, out, depth + 1);
    out.push_back(in + "\tif !" + wrap(c, kUnary) + " {");
    out.push_back(in + "\t\tbreak");
    out.push_back(in + "\t}");
    out.push_back(in + "}");
}

std::string Writer::simple_list(const std::vector<ir::Node*>& list) {
    if (list.empty()) return "";
    if (list.size() == 1) return simple(list[0]);
    // several updates: a parallel assignment, when no later one reads what an earlier one writes
    std::vector<std::string> lhs, rhs;
    std::set<std::string> written;
    for (const ir::Node* e : list) {
        e = strip_paren(e);
        std::string l, r;
        const ir::Node* target = nullptr;
        if (const auto* a = ir::get<ir::Assign>(e); a != nullptr && (!a->op || *a->op == "+" || *a->op == "-") && !is_ptr(a->target->type)) {
            target = a->target;
            l = lvalue(a->target);
            const Code v = convert(value(a->value), a->target->type, a->value);
            r = a->op ? l + " " + *a->op + " " + wrap(v, kMul + 1) : v.text;
        } else if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--") && !is_ptr(u->x->type)) {
            target = u->x;
            l = lvalue(u->x);
            r = l + (u->op == "++" ? " + 1" : " - 1");
        } else {
            throw Decline("a for loop with several updates of a kind that cannot run in parallel");
        }
        for (const ir::Node* n : ir::walk(const_cast<ir::Node*>(e))) {
            if (n == target) continue;
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && written.contains(nm->sym->name)) throw Decline("a for loop whose updates depend on each other");
        }
        if (const auto* nm = ir::get<ir::Name>(strip_paren(target))) written.insert(nm->sym->name);
        else throw Decline("a for loop with several updates of something that is not a variable");
        lhs.push_back(l);
        rhs.push_back(r);
    }
    return go_emit::join(lhs) + " = " + go_emit::join(rhs);
}

void Writer::for_stmt(const ir::For& k, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    // the declarations of the first clause: one short declaration of all of them when each has a value
    std::string init_text;
    bool direct = true;
    std::vector<std::string> names, values;
    bool all_locals = !k.init.empty();
    for (const ir::Node* s : k.init) {
        const auto* l = ir::get<ir::Local>(s);
        if (l == nullptr) {
            all_locals = false;
            break;
        }
        const ir::TypeP t = l->type ? l->type : l->sym->type;
        if (l->init == nullptr || is_array(t) || has_mod(l->mods, "static") || (is_ptr(t) && is_null(l->init)) || !reads_.contains(l->sym->name)) {
            direct = false;
            break;
        }
        const Code v = global_value(l->init, t, p_.cls(var_key(*l->sym)));
        names.push_back(local_name(*l->sym));
        values.push_back(typed(v).text);
    }
    if (all_locals && direct) {
        init_text = go_emit::join(names) + " := " + go_emit::join(values);
    } else if (!all_locals && k.init.size() == 1) {
        const auto* es = ir::get<ir::ExprStmt>(k.init[0]);
        if (es == nullptr) direct = false;
        else init_text = simple(es->expr);
    } else if (!k.init.empty()) {
        direct = false;
    }
    std::string cond_text;
    if (k.cond != nullptr) {
        cond_text = cond(k.cond).text;
        if (cond_text == "true") cond_text.clear();
    }
    const std::string post = simple_list(k.update);
    std::size_t d = depth;
    if (!direct) {   // the first clause as statements before the loop, in a block of their own
        out.push_back(in + "{");
        ++d;
        for (const ir::Node* s : k.init) stmt(s, out, d);
        init_text.clear();
    }
    const std::string ind = gcs_in(d);
    std::string header = "for ";
    if (!init_text.empty() || !post.empty()) header += init_text + "; " + cond_text + "; " + post + " ";
    else if (!cond_text.empty()) header += cond_text + " ";
    out.push_back(ind + header + "{");
    suite(k.body, out, d + 1);
    out.push_back(ind + "}");
    if (!direct) out.push_back(in + "}");
}

void Writer::switch_stmt(const ir::Switch& k, Lines& out, std::size_t depth) {
    const std::string in = gcs_in(depth);
    out.push_back(in + "switch " + value(k.expr).text + " {");
    for (std::size_t i = 0; i < k.cases.size(); ++i) {
        const auto* c = ir::get<ir::Case>(k.cases[i]);
        std::vector<std::string> labels;
        for (const ir::Node* l : c->labels) labels.push_back(value(l).text);
        for (const auto& [lo, hi] : c->ranges) {
            if (hi - lo > 64) throw Decline("a case range too wide to list");
            for (std::int64_t v = lo; v <= hi; ++v) labels.push_back(std::to_string(v));
        }
        if (c->is_default && labels.empty()) out.push_back(in + "default:");
        else out.push_back(in + "case " + go_emit::join(labels) + ":");
        if (c->is_default && !labels.empty()) throw Decline("a case that is also the default");
        std::vector<ir::Node*> body = c->body;
        const bool ends_break = !body.empty() && ir::is<ir::Break>(body.back()) && !ir::get<ir::Break>(body.back())->label;
        if (ends_break) body.pop_back();
        stmts(body, out, depth + 1);
        if (!ends_break && i + 1 < k.cases.size() && !terminates(body) && !(!body.empty() && (ir::is<ir::Continue>(body.back())))) out.push_back(in + "\tfallthrough");
    }
    out.push_back(in + "}");
}

}  // namespace cb::translate::backends::go_c::detail
