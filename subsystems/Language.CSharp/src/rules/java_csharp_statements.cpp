// translate/rules/java_csharp_statements.cpp -- the Java to C# rule set, statements (loops, labels, switch, try, using).
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- statements ---------------------------------------------------------------------------------------------------------------------

void Pass::suite(ir::Suite& s) {
    if (auto* one = std::get_if<Node*>(&s)) {
        if (*one != nullptr) *one = stmt_node(*one);
        return;
    }
    stmts(std::get<std::vector<Node*>>(s));
}

Node* Pass::stmt_node(Node* s) {
    std::vector<Node*> got = stmt(s);
    if (got.size() == 1) return got[0];
    return mk_.block(std::move(got));
}

void Pass::stmts(std::vector<Node*>& list) {
    std::vector<Node*> out;
    for (Node* s : list) {
        std::vector<Node*> got = stmt(s);
        out.insert(out.end(), got.begin(), got.end());
    }
    list = std::move(out);
}

bool Pass::jumps_out(Node* n, int loops, std::set<std::string> labels, int switches) const {
    if (n == nullptr) return false;
    if (ir::is<ir::Return>(n)) return true;
    if (const auto* b = ir::get<ir::Break>(n)) return b->label ? !labels.contains(*b->label) : loops + switches == 0;
    if (const auto* c = ir::get<ir::Continue>(n)) return c->label ? !labels.contains(*c->label) : loops == 0;
    if (ir::is<ir::Lambda>(n) || ir::is<ir::ClassDecl>(n) || ir::is<ir::LocalClass>(n)) return false;
    if (ir::is<ir::While>(n) || ir::is<ir::DoWhile>(n) || ir::is<ir::For>(n) || ir::is<ir::ForEach>(n)) ++loops;
    if (ir::is<ir::Switch>(n)) ++switches;
    if (const auto* l = ir::get<ir::Labeled>(n); l != nullptr && l->label) labels.insert(*l->label);
    for (Node* c : ir::children(*n)) {
        if (jumps_out(c, loops, labels, switches)) return true;
    }
    return false;
}

Node* labelled_empty(Arena& arena, const std::string& label) {
    return ir::make(arena, ir::Labeled{.label = label, .body = ir::make(arena, ir::Empty{})});
}

std::vector<Node*> Pass::stmt(Node* s) {
    if (s == nullptr) return {};
    if (auto* x = ir::get<ir::ExprStmt>(s)) {
        Node* e = strip(x->expr);
        x->expr = ir::is<ir::Call>(e) ? call(e, true) : expr(x->expr);
        return {s};
    }
    if (auto* x = ir::get<ir::Local>(s)) {
        if (x->init != nullptr) {
            record(x->sym, x->init);
            x->init = to(x->init, x->type);
        }
        return {s};
    }
    if (auto* x = ir::get<ir::Return>(s)) {
        if (x->expr != nullptr) x->expr = to(x->expr, ret_);
        return {s};
    }
    if (auto* x = ir::get<ir::If>(s)) {
        x->cond = expr(x->cond);
        suite(x->then);
        suite(x->orelse);
        return {s};
    }
    if (auto* x = ir::get<ir::Block>(s)) {
        stmts(x->stmts);
        return {s};
    }
    if (auto* x = ir::get<ir::While>(s)) {
        x->cond = expr(x->cond);
        suite(x->body);
        return {s};
    }
    if (auto* x = ir::get<ir::DoWhile>(s)) {
        suite(x->body);
        x->cond = expr(x->cond);
        return {s};
    }
    if (auto* x = ir::get<ir::For>(s)) {
        stmts(x->init);
        if (x->cond != nullptr) x->cond = expr(x->cond);
        for (Node*& u : x->update) u = expr(u);
        suite(x->body);
        return {s};
    }
    if (auto* x = ir::get<ir::ForEach>(s)) {
        Node* it = strip(x->iterable);
        const std::string* q = qual(x->iterable->type);
        if (q != nullptr) {
            const auto fam = family_table().find(*q);
            if (fam != family_table().end() && (fam->second == "Set" || fam->second == "Map")) {
                const std::optional<std::string> held = concrete(x->iterable);
                if (!held || !ordered(*held)) throw Declined{"hash-order", "iterating a " + held.value_or("?") + ": Java visits it in hash order, .NET in another"};
            }
        }
        x->iterable = ir::is<ir::Call>(it) ? call(it, false) : expr(x->iterable);
        x->body = stmt_node(x->body);
        return {s};
    }
    if (auto* x = ir::get<ir::Labeled>(s)) {
        const std::string label = x->label.value_or("");
        const auto* single = std::get_if<Node*>(&x->body);
        Node* bn = single != nullptr ? *single : nullptr;
        std::pair<bool, bool> uses{false, false};
        for (Node* root : ir::statements(x->body)) {
            for (Node* n : ir::walk(root)) {
                if (const auto* b = ir::get<ir::Break>(n); b != nullptr && b->label == label) uses.first = true;
                if (const auto* c = ir::get<ir::Continue>(n); c != nullptr && c->label == label) uses.second = true;
            }
        }
        labels_[label] = uses;
        const bool loop = bn != nullptr && (ir::is<ir::While>(bn) || ir::is<ir::DoWhile>(bn) || ir::is<ir::For>(bn) || ir::is<ir::ForEach>(bn));
        std::vector<Node*> out;
        if (loop) {
            out = stmt(bn);
            if (uses.second) {   // `continue label`: to the end of the loop's body
                ir::Suite* body = nullptr;
                if (auto* w = ir::get<ir::While>(bn)) body = &w->body;
                else if (auto* d = ir::get<ir::DoWhile>(bn)) body = &d->body;
                else if (auto* f = ir::get<ir::For>(bn)) body = &f->body;
                if (body != nullptr) {
                    std::vector<Node*> list = body_statements(*body);
                    list.push_back(labelled_empty(arena_, label + "_continue"));
                    *body = mk_.block(std::move(list));
                } else if (auto* fe = ir::get<ir::ForEach>(bn)) {
                    std::vector<Node*> list = body_statements(ir::Suite(fe->body));
                    list.push_back(labelled_empty(arena_, label + "_continue"));
                    fe->body = mk_.block(std::move(list));
                }
            }
        } else {
            for (Node* inner : ir::statements(x->body)) {
                std::vector<Node*> got = stmt(inner);
                out.insert(out.end(), got.begin(), got.end());
            }
        }
        if (uses.first) out.push_back(labelled_empty(arena_, label + "_break"));
        return out;
    }
    if (const auto* x = ir::get<ir::Break>(s)) {
        if (x->label && !x->label->empty()) return {ir::make(arena_, ir::Goto{.label = *x->label + "_break"})};
        return {s};
    }
    if (const auto* x = ir::get<ir::Continue>(s)) {
        if (x->label && !x->label->empty()) return {ir::make(arena_, ir::Goto{.label = *x->label + "_continue"})};
        return {s};
    }
    if (auto* x = ir::get<ir::Throw>(s)) {
        if (x->expr != nullptr) x->expr = expr(x->expr);
        return {s};
    }
    if (auto* x = ir::get<ir::Sync>(s)) {
        x->lock = expr(x->lock);
        x->body = stmt_node(x->body);
        return {s};
    }
    if (ir::is<ir::Assert>(s)) return {ir::make(arena_, ir::Comment{.text = "assert dropped: Java runs asserts only with -ea"})};
    if (auto* x = ir::get<ir::Switch>(s)) {
        x->expr = enum_scrutinee(x->expr, x->cases);
        for (Node* cn : x->cases) {
            auto* c = ir::get<ir::Case>(cn);
            for (Node*& l : c->labels) {
                if (!ir::is<ir::Select>(strip(l))) l = expr(l);
            }
            stmts(c->body);
        }
        return {s};
    }
    if (ir::is<ir::Try>(s)) return try_stmt(s);
    if (auto* x = ir::get<ir::CtorCall>(s)) {
        for (Node*& a : x->args) a = expr(a);
        return {s};
    }
    if (const auto* lc = ir::get<ir::LocalClass>(s)) {
        if (hoist_of_.contains(lc->decl)) return {};
        const auto why = refused_.find(lc->decl);
        throw Declined{"local-class", why != refused_.end() ? why->second : std::string("a class declared in a method")};
    }
    if (auto* x = ir::get<ir::Yield>(s)) {
        if (!yield_type_) throw Declined{"switch-expression", "a yield outside a switch expression"};
        x->expr = to(x->expr, yield_type_);
        return {s};
    }
    return {s};
}

// C#'s `using` lets a throwing Dispose replace the exception on its way; Java keeps that one and adds the close's to it as suppressed.
std::vector<Node*> Pass::using_stmt(std::span<Node* const> resources, Node* body) {
    Node* r = resources[0];
    std::vector<Node*> out;
    ir::SymP held;
    TypeP held_type;
    if (auto* local = ir::get<ir::Local>(r)) {
        local->init = expr(local->init);
        held = local->sym;
        held_type = local->type;
        out.push_back(r);
    } else if (auto* given = ir::get<ir::ExprStmt>(r)) {
        held_type = given->expr->type;
        held = ir::make_sym(ir::SymKind::Local, "j_resource" + std::to_string(try_helpers_ + 1), std::nullopt, false, held_type);
        out.push_back(ir::make(arena_, ir::Local{.sym = held, .type = held_type, .init = expr(given->expr)}));
    } else {
        throw Declined{"using", "a resource " + std::string(ir::kind_name(*r))};
    }
    ++try_helpers_;
    const TypeP exception = ir::class_type("System.Exception");
    const ir::SymP thrown = ir::make_sym(ir::SymKind::Local, "j_thrown" + std::to_string(try_helpers_), std::nullopt, false, exception);
    const ir::SymP caught = ir::make_sym(ir::SymKind::Local, "j_caught" + std::to_string(try_helpers_), std::nullopt, false, exception);
    out.push_back(ir::make(arena_, ir::Local{.sym = thrown, .type = exception, .init = mk_.null()}));
    Node* inner = nullptr;
    if (resources.size() > 1) {
        inner = mk_.block(using_stmt(resources.subspan(1), body));
    } else {
        inner = stmt_node(body);
        if (!ir::is<ir::Block>(inner)) inner = mk_.block({inner});
    }
    Node* keep = mk_.expr_stmt(mk_.assign(mk_.name(thrown, exception), mk_.name(caught, exception)));
    Node* handler = ir::make(arena_, ir::Catch{.sym = caught, .types = {exception}, .body = mk_.block({keep, ir::make(arena_, ir::Throw{})})});
    Node* close = mk_.expr_stmt(jlib("CloseResource", {mk_.name(held, held_type), mk_.name(thrown, exception)}, ir::void_type()));
    out.push_back(ir::make(arena_, ir::Try{.body = inner, .catches = {handler}, .finally_body = mk_.block({close})}));
    return {mk_.block(std::move(out))};
}

std::vector<Node*> Pass::try_stmt(Node* s) {
    auto& t = *ir::get<ir::Try>(s);
    if (t.finally_body != nullptr && jumps_out(t.finally_body, 0, {})) {   // C# forbids leaving a finally: it is written after the try
        bool body_jumps = jumps_out(t.body, 0, {});
        for (Node* c : t.catches) body_jumps = body_jumps || jumps_out(c, 0, {});
        if (body_jumps) throw Declined{"finally", "a finally that returns or jumps, around a body that also does"};
        ++try_helpers_;
        const TypeP exception = ir::class_type("System.Exception");
        const ir::SymP thrown = ir::make_sym(ir::SymKind::Local, "j_thrown" + std::to_string(try_helpers_), std::nullopt, false, exception);
        const ir::SymP caught = ir::make_sym(ir::SymKind::Local, "j_caught" + std::to_string(try_helpers_), std::nullopt, false, exception);
        Node* after = t.finally_body;
        t.finally_body = nullptr;
        std::vector<Node*> out;
        out.push_back(ir::make(arena_, ir::Local{.sym = thrown, .type = exception, .init = mk_.null()}));
        Node* tried = (t.resources.empty() && t.catches.empty()) ? stmt_node(t.body) : mk_.block(try_stmt(s));
        if (!ir::is<ir::Block>(tried)) tried = mk_.block({tried});
        Node* keep = mk_.expr_stmt(mk_.assign(mk_.name(thrown, exception), mk_.name(caught, exception)));
        Node* handler = ir::make(arena_, ir::Catch{.sym = caught, .types = {exception}, .body = mk_.block({keep})});
        out.push_back(ir::make(arena_, ir::Try{.body = tried, .catches = {handler}}));
        out.push_back(stmt_node(after));
        Node* test = ir::make(arena_, ir::Binary{.op = "!=", .left = mk_.name(thrown, exception), .right = mk_.null()}, ir::bool_type());
        out.push_back(ir::make(arena_, ir::If{.cond = test, .then = ir::Suite(ir::make(arena_, ir::Throw{.expr = mk_.name(thrown, exception)}))}));
        return {mk_.block(std::move(out))};
    }
    std::vector<Node*> resources = t.resources;
    t.resources.clear();
    if (!resources.empty()) {
        std::vector<Node*> got = using_stmt(resources, t.body);
        if (t.catches.empty() && t.finally_body == nullptr) return got;
        Node* used = got.size() == 1 ? got[0] : mk_.block(std::move(got));
        t.body = used;
    } else {
        t.body = stmt_node(t.body);
    }
    for (Node* cn : t.catches) {
        auto* c = ir::get<ir::Catch>(cn);
        c->body = stmt_node(c->body);
    }
    if (t.finally_body != nullptr) t.finally_body = stmt_node(t.finally_body);
    return {s};
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
