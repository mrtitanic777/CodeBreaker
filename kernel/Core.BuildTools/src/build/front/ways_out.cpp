#include "build/front/ways_out.hpp"

#include <algorithm>
#include <utility>

namespace cb::build::front {
namespace {

bool is_always(const Expression* test) {
    const auto* const n = as<IntegerExpression>(test);
    return n != nullptr && n->value != 0;
}
bool is_never(const Expression* test) {
    const auto* const n = as<IntegerExpression>(test);
    return n != nullptr && n->value == 0;
}

// Whether something may jump into it.
bool has_label(const Statement* s) {
    if (s == nullptr) return false;
    if (as<LabelStatement>(s) != nullptr || as<CaseStatement>(s) != nullptr) return true;
    if (const auto* const c = as<CompoundStatement>(s)) return std::ranges::any_of(c->statements, has_label);
    if (const auto* const i = as<IfStatement>(s)) return has_label(i->then) || has_label(i->otherwise);
    if (const auto* const w = as<WhileStatement>(s)) return has_label(w->body);
    if (const auto* const f = as<ForStatement>(s)) return has_label(f->body);
    if (const auto* const t = as<TryExceptStatement>(s)) return has_label(t->body) || has_label(t->handler);
    if (const auto* const t = as<TryFinallyStatement>(s)) return has_label(t->body) || has_label(t->handler);
    if (const auto* const t = as<TryCatchStatement>(s)) return has_label(t->body);
    return false;
}

class Way {
public:
    // Whether what stands behind it is come to.
    bool passes(const Statement* s) {
        if (s == nullptr) return true;
        if (const auto* const c = as<CompoundStatement>(s)) {
            bool is_here = true;
            for (const Statement* const one : c->statements)
                if (is_here || has_label(one)) is_here = passes(one);
            return is_here;
        }
        if (const auto* const i = as<IfStatement>(s)) {
            const bool a = !is_never(i->test) || has_label(i->then) ? passes(i->then) : false;
            const bool b = !is_always(i->test) || has_label(i->otherwise) ? passes(i->otherwise) : false;
            return a || b;
        }
        if (const auto* const w = as<WhileStatement>(s)) return loop(w->body, w->test, w->kind == StatementKind::DoWhile);
        if (const auto* const f = as<ForStatement>(s)) return loop(f->body, f->test, false);
        if (const auto* const w = as<SwitchStatement>(s)) {
            const bool before = std::exchange(breaks_, false);
            const bool ends = passes(w->body);
            const bool has_default = std::ranges::any_of(w->cases, [](const CaseStatement* c) { return c->kind == StatementKind::Default; });
            return std::exchange(breaks_, before) || ends || !has_default;
        }
        if (const auto* const c = as<CaseStatement>(s)) return passes(c->body);
        if (const auto* const l = as<LabelStatement>(s)) return passes(l->body);
        if (const auto* const e = as<ExpressionStatement>(s)) return as<ThrowExpression>(e->expression) == nullptr;
        if (const auto* const t = as<TryExceptStatement>(s)) {
            const bool body = passes(t->body), handler = passes(t->handler);
            return std::exchange(leaves_, false) || body || handler;
        }
        if (const auto* const t = as<TryFinallyStatement>(s)) {
            const bool body = passes(t->body), handler = passes(t->handler);
            return (std::exchange(leaves_, false) || body) && handler;
        }
        if (const auto* const t = as<TryCatchStatement>(s)) {
            bool any = passes(t->body);
            for (const CatchClause& c : t->clauses) any |= passes(c.handler);
            return any;
        }
        switch (s->kind) {
        case StatementKind::Break: breaks_ = true; return false;
        case StatementKind::Leave: leaves_ = true; return false;
        case StatementKind::Continue: case StatementKind::Goto: case StatementKind::Return: return false;
        default: return true;
        }
    }

private:
    bool loop(const Statement* body, const Expression* test, bool is_behind) {
        const bool before = std::exchange(breaks_, false);
        const bool ends = passes(body);
        const bool broke = std::exchange(breaks_, before);
        if (broke) return true;
        if (test == nullptr || is_always(test)) return false;
        return !is_behind || ends;
    }

    bool breaks_ = false, leaves_ = false;
};

}  // namespace

bool comes_to_end(const Statement* s) { return Way().passes(s); }

}  // namespace cb::build::front
