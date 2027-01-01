// translate/backends/rust_c_stmt.cpp -- the functions and statements of the Rust back end's C rule set (see rust_c.hpp).

#include <algorithm>

#include "translate/backends/rust_c_internal.hpp"

namespace cb::translate::backends::rust_c::detail {

namespace {

std::string rcs_in(std::size_t depth) { return rust_emit::indent_of(depth); }

bool rcs_is_loop(const ir::Node* n) { return ir::is<ir::While>(n) || ir::is<ir::DoWhile>(n) || ir::is<ir::For>(n); }

// A statement list as the statements inside one pair of braces: a lone Block's own.
std::vector<ir::Node*> rcs_flat(const ir::Suite& s) {
    std::vector<ir::Node*> list = ir::statements(s);
    if (list.size() == 1) {
        if (const auto* b = ir::get<ir::Block>(list[0])) return b->stmts;
    }
    return list;
}

// The label of a labelled statement (through a chain of labels), or empty.
std::string rcs_label_of(const ir::Node* s) {
    const auto* l = ir::get<ir::Labeled>(s);
    return l != nullptr ? l->label.value_or("L") : std::string();
}

const ir::Node* rcs_unlabel(const ir::Node* s) {
    while (const auto* l = ir::get<ir::Labeled>(s)) {
        const auto body = ir::statements(l->body);
        if (body.size() != 1) return nullptr;
        s = body[0];
    }
    return s;
}

bool rcs_breaks_here(const ir::Node* node, bool top) {
    if (node == nullptr) return false;
    if (ir::is<ir::Break>(node)) return true;
    if (!top && (rcs_is_loop(node) || ir::is<ir::Switch>(node))) return false;
    for (const ir::Node* c : ir::children(*node))
        if (rcs_breaks_here(c, false)) return true;
    return false;
}

}  // namespace

namespace {
bool rcs_terminates(const ir::Node* s);
}  // namespace

bool Writer::breaks_here(const ir::Node* node) const { return rcs_breaks_here(node, false); }

bool Writer::continues_here(const ir::Node* node) const {
    if (node == nullptr) return false;
    if (ir::is<ir::Continue>(node)) return true;
    if (rcs_is_loop(node)) return false;
    for (const ir::Node* c : ir::children(*node))
        if (continues_here(c)) return true;
    return false;
}

bool Writer::has_goto_to(const ir::Node* node, const std::string& label) const {
    for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(node))) {
        const auto* g = ir::get<ir::Goto>(x);
        if (g != nullptr && g->label.value_or("L") == label) return true;
    }
    return false;
}

Writer::Writer(Program& program, const ir::MethodDecl* fn) : p_(program), fn_(fn) {
    if (fn_ == nullptr) return;
    fn_name_ = fn_->name.value_or(fn_->sym ? fn_->sym->name : "");
    for (const ir::Node* s : ir::statements(fn_->body)) {
        for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(s))) {
            if (const auto* l = ir::get<ir::Local>(x); l != nullptr && l->sym && has_mod(l->mods, "static")) statics_[l->sym->name] = rust_emit::member_ident(fn_name_) + "_" + rust_emit::member_ident(l->sym->name);
        }
    }
}

// ---- the function ----------------------------------------------------------------------------------------------------------

namespace {

bool rcs_terminates(const ir::Node* s);

bool rcs_terminates_list(const std::vector<ir::Node*>& list) { return !list.empty() && rcs_terminates(list.back()); }

bool rcs_terminates(const ir::Node* s) {
    if (s == nullptr) return false;
    if (ir::is<ir::Return>(s) || ir::is<ir::Goto>(s)) return true;
    if (const auto* b = ir::get<ir::Block>(s)) return rcs_terminates_list(b->stmts);
    if (const auto* l = ir::get<ir::Labeled>(s)) return rcs_terminates_list(ir::statements(l->body));
    if (const auto* i = ir::get<ir::If>(s)) {
        if (!ir::present(i->orelse)) return false;
        return rcs_terminates_list(ir::statements(i->then)) && rcs_terminates_list(ir::statements(i->orelse));
    }
    if (const auto* w = ir::get<ir::While>(s)) {
        const auto* lit = ir::get<ir::Lit>(strip_paren(w->cond));
        const auto* v = lit ? std::get_if<std::int64_t>(&lit->value) : nullptr;
        if (v == nullptr || *v == 0) return false;
        for (const ir::Node* x : ir::statements(w->body))
            if (rcs_breaks_here(x, true)) return false;
        return true;
    }
    if (const auto* f = ir::get<ir::For>(s)) {
        if (f->cond != nullptr) return false;
        for (const ir::Node* x : ir::statements(f->body))
            if (rcs_breaks_here(x, true)) return false;
        return true;
    }
    return false;
}

}  // namespace

Lines Writer::function() {
    const ir::MethodDecl& fn = *fn_;
    if (fn.sym && fn.sym->varargs) throw Decline("the program's own variadic function " + fn_name_);
    std::vector<std::string> params;
    for (const ir::Node* pn : fn.params) {
        const auto* param = ir::get<ir::Param>(pn);
        if (param == nullptr || !param->sym) throw Decline("a parameter that is not a Param");
        const ir::TypeP t = param->type ? param->type : param->sym->type;
        const std::string name = param->sym->name.empty() ? "_" : local_name(*param->sym);
        params.push_back((name == "_" ? name : "mut " + name) + ": " + type_text(t));
    }
    const bool has_result = fn.ret && !std::holds_alternative<ir::VoidType>(fn.ret->body);
    std::string line = head() + p_.function_name(fn_name_) + "(" + rust_emit::join(params) + ")";
    if (has_result) line += " -> " + type_text(fn.ret);
    Lines out = {line + " {"};
    const std::vector<ir::Node*> body = rcs_flat(fn.body);
    list_range(body, 0, body.size(), out, 1);
    if (has_result && !rcs_terminates_list(body)) out.push_back(rcs_in(1) + (fn_name_ == "main" ? "0" : "unreachable!()"));
    out.push_back("}");
    return out;
}

// ---- statements ------------------------------------------------------------------------------------------------------------

void Writer::stmts(std::span<ir::Node* const> list, Lines& out, std::size_t depth) {
    const std::vector<ir::Node*> v(list.begin(), list.end());
    list_range(v, 0, v.size(), out, depth);
}

bool Writer::declares_used_after(const std::vector<ir::Node*>& list, std::size_t from, std::size_t to) const {
    std::set<std::string> declared;
    for (std::size_t i = from; i < to && i < list.size(); ++i)
        if (const auto* l = ir::get<ir::Local>(list[i]); l != nullptr && l->sym) declared.insert(l->sym->name);
    if (declared.empty()) return false;
    for (std::size_t i = to; i < list.size(); ++i)
        for (const ir::Node* x : ir::walk(const_cast<ir::Node*>(list[i])))
            if (const auto* n = ir::get<ir::Name>(x); n != nullptr && n->sym && declared.contains(n->sym->name)) return true;
    return false;
}

// Statements from..to of a list. A label some goto names becomes a labelled block (the gotos before it leave the block) or a labelled loop (the gotos
// after it start the loop again), the statements it covers inside.
void Writer::list_range(const std::vector<ir::Node*>& list, std::size_t from, std::size_t to, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    const auto wanted = [&](std::size_t i) {
        const std::string l = rcs_label_of(list[i]);
        if (l.empty() || fn_ == nullptr || gotos_.contains(l)) return false;
        for (const ir::Node* s : ir::statements(fn_->body))
            if (has_goto_to(s, l)) return true;
        return false;
    };
    // the last label a goto names: the blocks of the labels before it nest inside its own
    // (a label jumped back to comes first: its loop runs to the end of the list, so what follows stays in its scope)
    std::size_t at = to;
    for (std::size_t i = from; i < to && at == to; ++i) {
        if (!wanted(i)) continue;
        const std::string l = rcs_label_of(list[i]);
        bool before = false, after = false;
        for (std::size_t j = from; j < i; ++j) before = before || has_goto_to(list[j], l);
        for (std::size_t k = i; k < to; ++k) after = after || has_goto_to(list[k], l);
        if (after && !before) at = i;
    }
    for (std::size_t i = to; i-- > from && at == to;)
        if (wanted(i)) {
            at = i;
            break;
        }
    if (at == to) {
        for (std::size_t i = from; i < to; ++i) stmt(list[i], out, depth);
        return;
    }
    const std::string label = rcs_label_of(list[at]);
    std::size_t jmin = at;
    for (std::size_t j = from; j < at; ++j)
        if (has_goto_to(list[j], label)) {
            jmin = j;
            break;
        }
    bool backward = false;
    for (std::size_t k = at; k < to; ++k) backward = backward || has_goto_to(list[k], label);
    const bool forward = jmin < at;
    if (forward && backward) throw Decline("a label that is jumped to from before and from after it");
    const std::string name = "'g_" + rust_emit::label(label).substr(2);
    if (forward) {
        // a label inside the block whose gotos come from before the block starts pulls the start back, so the blocks nest
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t a2 = jmin + 1; a2 < at && !changed; ++a2) {
                const std::string l2 = rcs_label_of(list[a2]);
                if (l2.empty() || l2 == label || gotos_.contains(l2)) continue;
                for (std::size_t j = from; j < jmin; ++j)
                    if (has_goto_to(list[j], l2)) {
                        jmin = j;
                        changed = true;
                        break;
                    }
            }
        }
        if (declares_used_after(list, jmin, at)) throw Decline("a goto whose label would hide a declaration used after it");
        list_range(list, from, jmin, out, depth);
        gotos_[label] = GotoLabel{true, true};
        out.push_back(in + name + ": {");
        list_range(list, jmin, at, out, depth + 1);
        out.push_back(in + "}");
        gotos_.erase(label);
        stmt(list[at], out, depth);
        list_range(list, at + 1, to, out, depth);
        return;
    }
    list_range(list, from, at, out, depth);
    gotos_[label] = GotoLabel{false, true};
    out.push_back(in + name + ": loop {");
    stmt(list[at], out, depth + 1);
    list_range(list, at + 1, to, out, depth + 1);
    if (to == 0 || !rcs_terminates(list[to - 1])) out.push_back(in + "    break;");   // (a loop that always ends in a return needs no way out: it diverges)
    out.push_back(in + "}");
    gotos_.erase(label);
}

void Writer::suite(const ir::Suite& s, Lines& out, std::size_t depth) {
    const std::vector<ir::Node*> list = rcs_flat(s);
    list_range(list, 0, list.size(), out, depth);
}

void Writer::stmt(const ir::Node* s, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    if (s == nullptr || ir::is<ir::Empty>(s) || ir::is<ir::Comment>(s)) return;
    if (const auto* b = ir::get<ir::Block>(s)) {
        out.push_back(in + "{");
        list_range(b->stmts, 0, b->stmts.size(), out, depth + 1);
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
        if (targets_.empty()) throw Decline("a break outside a loop or switch");
        targets_.back().label_used = true;
        out.push_back(in + "break " + targets_.back().label + ";");
    } else if (ir::is<ir::Continue>(s)) {
        for (std::size_t k = targets_.size(); k-- > 0;) {
            if (!targets_[k].loop) continue;
            if (!targets_[k].cont.empty()) {
                targets_[k].cont_used = true;
                out.push_back(in + "break " + targets_[k].cont + ";");
            } else {
                targets_[k].label_used = true;
                out.push_back(in + "continue " + targets_[k].label + ";");
            }
            return;
        }
        throw Decline("a continue outside a loop");
    } else if (const auto* g = ir::get<ir::Goto>(s)) {
        const std::string label = g->label.value_or("L");
        const auto it = gotos_.find(label);
        if (it == gotos_.end()) throw Decline("a goto the structure cannot place (" + label + ")");
        const std::string name = "'g_" + rust_emit::label(label).substr(2);
        out.push_back(in + (it->second.forward ? "break " : "continue ") + name + ";");
    } else if (const auto* lb = ir::get<ir::Labeled>(s)) {
        const auto body = ir::statements(lb->body);
        list_range(body, 0, body.size(), out, depth);
    } else if (const auto* u = ir::get<ir::Unsupported>(s)) {
        throw Decline("a construct the front end did not read: " + u->kind.value_or("?"));
    } else {
        throw Decline(std::string("a ") + std::string(ir::kind_name(*s)) + " statement the C rule set does not write");
    }
}

void Writer::local(const ir::Local& k, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    const ir::Sym& sym = *k.sym;
    const ir::TypeP t = k.type ? k.type : sym.type;
    if (has_mod(k.mods, "extern")) throw Decline("an external declaration inside a function");
    const std::string name = local_name(sym);
    const std::string zero = "std::mem::zeroed()";
    const std::string init = k.init == nullptr ? zero : global_value(k.init, t).text;
    if (has_mod(k.mods, "static")) {
        p_.hoisted_.push_back("static mut " + name + ": " + p_.rtype(t) + " = " + (k.init == nullptr ? "unsafe { " + zero + " }" : init) + ";");
        return;
    }
    out.push_back(in + "let mut " + name + ": " + p_.rtype(t) + " = " + init + ";");
}

std::string Writer::simple(const ir::Node* e) {
    e = strip_paren(e);
    if (const auto* a = ir::get<ir::Assign>(e)) return assign_text(*a) + ";";
    if (const auto* u = ir::get<ir::Unary>(e); u != nullptr && (u->op == "++" || u->op == "--")) {
        if (pure(u->x)) return incdec_text(*u) + ";";
        return value(e).text + ";";
    }
    if (const auto* c = ir::get<ir::Cast>(e); c != nullptr && e->type && std::holds_alternative<ir::VoidType>(e->type->body)) {
        const ir::Node* x = strip_paren(c->x);
        if (ir::is<ir::Call>(x) || ir::is<ir::Assign>(x) || ir::is<ir::Unary>(x)) return simple(x);
        return "let _ = " + value(x).text + ";";
    }
    if (const auto* b = ir::get<ir::Binary>(e); b != nullptr && b->op == ",") return simple(b->left) + " " + simple(b->right);
    if (ir::is<ir::Call>(e)) return value(e).text + ";";
    return "let _ = " + value(e).text + ";";
}

void Writer::expr_stmt(const ir::Node* e, Lines& out, std::size_t depth) {
    out.push_back(rcs_in(depth) + simple(e));
}

void Writer::return_stmt(const ir::Return& k, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    if (k.expr == nullptr) {
        out.push_back(in + "return;");
        return;
    }
    const ir::TypeP rt = fn_->ret;
    out.push_back(in + "return " + (is_ptr(rt) ? value(k.expr).text : convert(value(k.expr), rt, k.expr).text) + ";");
}

void Writer::if_stmt(const ir::If& k, Lines& out, std::size_t depth, const std::string& lead) {
    const std::string in = rcs_in(depth);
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

// A loop's body is written inside its Target (so break and continue find it); `header` is the loop line without its label.
void Writer::while_stmt(const ir::While& k, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    const Code c = cond(k.cond);
    Target t;
    t.loop = true;
    t.label = "'l" + std::to_string(++labels_);
    targets_.push_back(t);
    Lines inner;
    suite(k.body, inner, depth + 1);
    const Target done = targets_.back();
    targets_.pop_back();
    out.push_back(in + (done.label_used ? done.label + ": " : std::string()) + (c.text == "true" ? std::string("loop") : "while " + c.text) + " {");
    for (std::string& line : inner) out.push_back(std::move(line));
    out.push_back(in + "}");
}

void Writer::do_while(const ir::DoWhile& k, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    const std::string ends = unless(k.cond);
    bool continues = false;
    for (const ir::Node* s : ir::statements(k.body)) continues = continues || continues_here(s);
    Target t;
    t.loop = true;
    t.label = "'l" + std::to_string(++labels_);
    if (continues) t.cont = "'c" + std::to_string(labels_);
    targets_.push_back(t);
    Lines inner;
    suite(k.body, inner, depth + (continues ? 2 : 1));
    const Target done = targets_.back();
    targets_.pop_back();
    out.push_back(in + (done.label_used ? done.label + ": " : std::string()) + "loop {");
    if (continues) {
        out.push_back(in + "    " + (done.cont_used ? done.cont + ": " : std::string()) + "{");
        for (std::string& line : inner) out.push_back(std::move(line));
        out.push_back(in + "    }");
    } else {
        for (std::string& line : inner) out.push_back(std::move(line));
    }
    out.push_back(in + "    if " + ends + " {");
    out.push_back(in + "        break;");
    out.push_back(in + "    }");
    out.push_back(in + "}");
}

void Writer::for_stmt(const ir::For& k, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    bool scoped = false;
    for (const ir::Node* s : k.init) scoped = scoped || ir::is<ir::Local>(s);
    std::size_t d = depth;
    if (scoped) {   // the loop's own declarations end with it
        out.push_back(in + "{");
        ++d;
    }
    for (const ir::Node* s : k.init) stmt(s, out, d);
    const std::string ind = rcs_in(d);
    const Code c = k.cond != nullptr ? cond(k.cond) : Code{"true", ir::bool_type()};
    bool continues = false;
    for (const ir::Node* s : ir::statements(k.body)) continues = continues || continues_here(s);
    Target t;
    t.loop = true;
    t.label = "'l" + std::to_string(++labels_);
    if (continues && !k.update.empty()) t.cont = "'c" + std::to_string(labels_);
    targets_.push_back(t);
    Lines inner;
    suite(k.body, inner, d + (t.cont.empty() ? 1 : 2));
    const Target done = targets_.back();
    targets_.pop_back();
    out.push_back(ind + (done.label_used ? done.label + ": " : std::string()) + (c.text == "true" ? std::string("loop") : "while " + c.text) + " {");
    if (!done.cont.empty()) {
        out.push_back(ind + "    " + (done.cont_used ? done.cont + ": " : std::string()) + "{");
        for (std::string& line : inner) out.push_back(std::move(line));
        out.push_back(ind + "    }");
    } else {
        for (std::string& line : inner) out.push_back(std::move(line));
    }
    for (const ir::Node* u : k.update) out.push_back(ind + "    " + simple(u));
    out.push_back(ind + "}");
    if (scoped) out.push_back(in + "}");
}

void Writer::switch_stmt(const ir::Switch& k, Lines& out, std::size_t depth) {
    const std::string in = rcs_in(depth);
    const std::size_t id = ++labels_;
    const std::string sel = "sel" + std::to_string(id);
    std::vector<std::string> arms;
    std::size_t default_at = k.cases.size();
    for (std::size_t i = 0; i < k.cases.size(); ++i) {
        const auto* c = ir::get<ir::Case>(k.cases[i]);
        std::vector<std::string> pats;
        for (const ir::Node* l : c->labels) pats.push_back(case_label(l, k));
        for (const auto& [lo, hi] : c->ranges) pats.push_back(std::to_string(lo) + "..=" + std::to_string(hi));
        if (c->is_default) default_at = i;
        if (!pats.empty()) arms.push_back(rust_emit::join(pats, " | ") + " => " + std::to_string(i) + ",");
    }
    Target t;
    t.label = "'s" + std::to_string(id);
    targets_.push_back(t);
    Lines inner;
    for (std::size_t i = 0; i < k.cases.size(); ++i) {
        const auto* c = ir::get<ir::Case>(k.cases[i]);
        inner.push_back(in + "    if " + sel + " <= " + std::to_string(i) + " {");
        list_range(c->body, 0, c->body.size(), inner, depth + 2);
        inner.push_back(in + "    }");
    }
    const Target done = targets_.back();
    targets_.pop_back();
    out.push_back(in + (done.label_used ? done.label + ": " : std::string()) + "{");
    out.push_back(in + "    let " + sel + " = match " + selector(k) + " {");
    for (const std::string& a : arms) out.push_back(in + "        " + a);
    out.push_back(in + "        _ => " + std::to_string(default_at) + ",");
    out.push_back(in + "    };");
    for (std::string& line : inner) out.push_back(std::move(line));
    out.push_back(in + "}");
}

}  // namespace cb::translate::backends::rust_c::detail
