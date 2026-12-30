#include "build/front/uninitialized.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "build/front/cplusplus/tree_walk.hpp"

namespace cb::build::front {
namespace {

const VariableDeclaration* variable_of(const Expression* e) {
    const auto* const r = as<ReferenceExpression>(e);
    return r != nullptr ? as<VariableDeclaration>(r->declaration) : nullptr;
}

bool changes(UnaryOperator op) { return op >= UnaryOperator::PreIncrement; }

// The statements that stand in one, and its expressions, in the order of the source.
template <class OfStatement, class OfExpression>
void for_each_in(Statement* s, const OfStatement& statement, const OfExpression& expression) {
    const auto inner = [&](Statement* one) {
        if (one != nullptr) statement(one);
    };
    const auto value = [&](Expression* one) {
        if (one != nullptr) expression(one);
    };
    if (auto* const all = as<CompoundStatement>(s)) {
        for (Statement* const one : all->statements) inner(one);
    } else if (auto* const e = as<ExpressionStatement>(s)) {
        value(e->expression);
    } else if (auto* const i = as<IfStatement>(s)) {
        value(i->test);
        inner(i->then);
        inner(i->otherwise);
    } else if (auto* const w = as<WhileStatement>(s)) {
        value(w->test);
        inner(w->body);
    } else if (auto* const f = as<ForStatement>(s)) {
        inner(f->first);
        value(f->test);
        value(f->step);
        inner(f->body);
    } else if (auto* const chosen = as<SwitchStatement>(s)) {
        value(chosen->value);
        inner(chosen->body);
    } else if (auto* const c = as<CaseStatement>(s)) {
        inner(c->body);
    } else if (auto* const l = as<LabelStatement>(s)) {
        inner(l->body);
    } else if (auto* const r = as<ReturnStatement>(s)) {
        value(r->value);
    } else if (auto* const t = as<TryExceptStatement>(s)) {
        inner(t->body);
        value(t->filter);
        inner(t->handler);
    } else if (auto* const last = as<TryFinallyStatement>(s)) {
        inner(last->body);
        inner(last->handler);
    }
}

// Which variables a function has whose values can be followed: numbers and pointers of its own whose address nobody takes.
class Followed {
public:
    Followed(const FunctionDeclaration& f, bool is_16) : is_16_(is_16) { statement(f.body); }

    std::vector<const VariableDeclaration*> all() const {
        std::vector<const VariableDeclaration*> out;
        for (const VariableDeclaration* const v : read_)
            if (is_followed(*v) && !lost_.contains(v)) out.push_back(v);
        std::ranges::sort(out, {}, &VariableDeclaration::order);
        return out;
    }

private:
    // (the tree of C++ has no declaration of a variable without a first value, so that the variable has to tell)
    bool is_followed(const VariableDeclaration& v) const {
        const bool is_own = v.kind == DeclarationKind::Variable && v.is_local && v.storage != Storage::Static && v.storage != Storage::Extern;
        return is_own && !v.is_implicit && v.name != nullptr && (v.type->is_arithmetic() || v.type->is_pointer()) &&
               !(is_16_ && v.type.qualifiers.is_volatile);
    }

    void statement(Statement* s) {
        if (const auto* const d = as<DeclarationStatement>(s)) {
            for (Declaration* const one : d->declarations) {
                const auto* const v = as<VariableDeclaration>(one);
                if (v != nullptr && v->initializer != nullptr) initializer(*v->initializer);
            }
        } else if (const auto* const a = as<AssemblyStatement>(s)) {
            for (const AssemblyLine& line : a->lines)
                for (const AssemblyLine::Use& use : line.uses)
                    if (const auto* const v = as<VariableDeclaration>(use.declaration)) lost_.insert(v);
        } else if (const auto* const e = as<ExpressionStatement>(s)) {
            if (e->expression != nullptr) unused(e->expression);
        } else {
            for_each_in(s, [&](Statement* one) { statement(one); }, [&](Expression* one) { expression(one, nullptr); });
        }
    }

    void initializer(const Initializer& i) {
        if (i.value != nullptr) expression(i.value, nullptr);
        for (const Initializer::Element& e : i.elements)
            if (e.value != nullptr) initializer(*e.value);
    }

    // Nobody takes the value: `x;` and `x++;` do not read x for anybody, nor does `x = x;`.
    void unused(Expression* e) {
        while (const auto* const c = as<CastExpression>(e)) {
            if (c->cast == CastKind::LvalueToValue && variable_of(c->operand) != nullptr) return;
            e = c->operand;
        }
        if (const auto* const u = as<UnaryExpression>(e); u != nullptr && changes(u->op) && variable_of(u->operand) != nullptr) return;
        if (const auto* const a = as<AssignExpression>(e))
            if (const VariableDeclaration* const to = variable_of(a->to)) return expression(a->value, to);
        expression(e, nullptr);
    }

    // `into`: the variable the value goes into; to read it for that does not count.
    void expression(Expression* e, const VariableDeclaration* into) {
        if (const VariableDeclaration* const v = variable_of(e)) {
            lost_.insert(v); // (something else than its value is wanted)
            return;
        }
        if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue) {
            if (const VariableDeclaration* const v = variable_of(c->operand)) {
                if (v != into) read_.insert(v);
                return;
            }
        }
        if (const auto* const u = as<UnaryExpression>(e); u != nullptr && changes(u->op)) {
            if (const VariableDeclaration* const v = variable_of(u->operand)) {
                read_.insert(v);
                return;
            }
        }
        if (const auto* const a = as<AssignExpression>(e)) {
            if (const VariableDeclaration* const v = variable_of(a->to)) {
                if (a->has_operator) read_.insert(v);
                expression(a->value, nullptr);
                return;
            }
        }
        cplusplus::for_each_part(*e, [&](Expression*& part) { expression(part, into); });
    }

    bool is_16_;
    std::unordered_set<const VariableDeclaration*> read_, lost_;
};

// What is known at a place of the function, over all the ways that lead there.
struct Known {
    std::vector<bool> surely, maybe; // the variable has a value on every way; on one at least

    bool operator==(const Known&) const = default;
};
using State = std::optional<Known>; // none: no way leads there

void join(State& into, const State& other) {
    if (!other) return;
    if (!into) {
        into = other;
        return;
    }
    for (std::size_t i = 0; i < into->surely.size(); ++i) {
        into->surely[i] = into->surely[i] && other->surely[i];
        into->maybe[i] = into->maybe[i] || other->maybe[i];
    }
}

class Ways {
public:
    Ways(Unit& unit, const FunctionDeclaration& f, const std::vector<const VariableDeclaration*>& variables) : unit_(unit), function_(f) {
        for (const VariableDeclaration* const v : variables) places_.emplace(v, places_.size());
        said_.resize(variables.size());
        const Known nothing{std::vector<bool>(variables.size()), std::vector<bool>(variables.size())};
        // What comes back to a label or the head of a loop is known only when all was gone through: again, until nothing is new.
        do {
            is_new_ = false;
            now_ = nothing;
            statement(f.body);
        } while (is_new_);
        speaks_ = true;
        now_ = nothing;
        statement(f.body);
        say();
    }

private:
    struct Found {
        Position at;
        std::size_t place;
        const VariableDeclaration* variable;
        bool never;
    };

    std::optional<std::size_t> place_of(const VariableDeclaration* v) const {
        const auto i = places_.find(v);
        return i == places_.end() ? std::nullopt : std::optional(i->second);
    }

    void given(const VariableDeclaration* v) {
        const auto place = place_of(v);
        if (!place || !now_) return;
        now_->surely[*place] = now_->maybe[*place] = true;
    }

    void read(const VariableDeclaration* v, Position at) {
        const auto place = place_of(v);
        if (!speaks_ || !place || !now_ || now_->surely[*place] || said_[*place]) return;
        said_[*place] = true;
        found_.push_back({at, *place, v, !now_->maybe[*place]});
    }

    void say() {
        const auto line = [&](const Found& f) { return unit_.target.is_16() ? function_.body->at : f.at; };
        // (of those of one line the last one declared comes first)
        std::ranges::stable_sort(found_, [&](const Found& a, const Found& b) {
            const Position x = line(a), y = line(b);
            return x.line != y.line ? x.line < y.line : a.place > b.place;
        });
        for (const Found& f : found_) {
            const std::string name = "local variable '" + *f.variable->name + "' ";
            if (f.never) unit_.diagnostics.warning(line(f), 4700, 1, name + "used without having been initialized");
            else unit_.diagnostics.warning(line(f), 4701, 4, name + "may be used without having been initialized");
        }
    }

    // Another way to the place; what is known there from all of them.
    void comes_to(const void* place, const State& from) {
        State& there = at_[place];
        const State before = there;
        join(there, from);
        if (there != before) is_new_ = true;
    }
    void goes_on_from(const void* place) {
        comes_to(place, now_);
        now_ = at_[place];
    }

    void expression(Expression* e) {
        if (e == nullptr) return;
        if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue) {
            if (const VariableDeclaration* const v = variable_of(c->operand)) return read(v, c->operand->at);
        }
        if (const auto* const u = as<UnaryExpression>(e); u != nullptr && changes(u->op)) {
            if (const VariableDeclaration* const v = variable_of(u->operand)) {
                read(v, u->operand->at);
                return given(v);
            }
        }
        if (const auto* const a = as<AssignExpression>(e)) {
            if (const VariableDeclaration* const v = variable_of(a->to)) {
                if (a->has_operator) read(v, a->to->at);
                expression(a->value);
                return given(v);
            }
        }
        const auto* const b = as<BinaryExpression>(e);
        if (b != nullptr && (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr)) {
            auto [so, otherwise] = test(e);
            now_ = std::move(so);
            return join(now_, otherwise);
        }
        if (const auto* const c = as<ConditionalExpression>(e)) {
            auto [so, otherwise] = test(c->test);
            now_ = std::move(so);
            expression(c->then);
            std::swap(now_, otherwise);
            expression(c->otherwise);
            return join(now_, otherwise);
        }
        cplusplus::for_each_part(*e, [&](Expression*& part) { expression(part); });
    }

    struct Tested {
        State so, otherwise;
    };
    Tested test(Expression* e) {
        if (e == nullptr) return {now_, std::nullopt};
        if (const auto* const n = as<IntegerExpression>(e)) return n->value != 0 ? Tested{now_, std::nullopt} : Tested{std::nullopt, now_};
        if (const auto* const u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::Not) {
            Tested t = test(u->operand);
            std::swap(t.so, t.otherwise);
            return t;
        }
        const auto* const b = as<BinaryExpression>(e);
        if (b != nullptr && (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr)) {
            const bool is_and = b->op == BinaryOperator::LogicalAnd;
            Tested first = test(b->left);
            now_ = is_and ? first.so : first.otherwise;
            Tested second = test(b->right);
            if (is_and) join(second.otherwise, first.otherwise);
            else join(second.so, first.so);
            return second;
        }
        expression(e);
        return {now_, now_};
    }

    // The body of a loop or a switch; what `break` brings behind it is kept with the statement.
    void body(Statement* s, const Statement* breaks, const void* continues) {
        const auto outer = std::pair(break_, continue_);
        break_ = breaks;
        if (continues != nullptr) continue_ = continues;
        statement(s);
        std::tie(break_, continue_) = outer;
    }

    void initializer(const Initializer& i) {
        expression(i.value);
        for (const Initializer::Element& e : i.elements)
            if (e.value != nullptr) initializer(*e.value);
    }

    void statement(Statement* s) {
        if (s == nullptr) return;
        switch (s->kind) {
        case StatementKind::Declaration:
            for (Declaration* const d : static_cast<DeclarationStatement*>(s)->declarations) {
                const auto* const v = as<VariableDeclaration>(d);
                if (v == nullptr || v->initializer == nullptr || v->storage == Storage::Static) continue;
                initializer(*v->initializer);
                given(v);
            }
            return;
        case StatementKind::If: {
            auto* const i = static_cast<IfStatement*>(s);
            auto [so, otherwise] = test(i->test);
            now_ = std::move(so);
            statement(i->then);
            std::swap(now_, otherwise);
            statement(i->otherwise);
            return join(now_, otherwise);
        }
        case StatementKind::While: {
            auto* const w = static_cast<WhileStatement*>(s);
            goes_on_from(&w->test);
            auto [so, otherwise] = test(w->test);
            comes_to(w, otherwise);
            now_ = std::move(so);
            body(w->body, w, &w->test);
            comes_to(&w->test, now_);
            now_ = at_[w];
            return;
        }
        case StatementKind::DoWhile: {
            auto* const w = static_cast<WhileStatement*>(s);
            goes_on_from(&w->body);
            body(w->body, w, &w->test);
            goes_on_from(&w->test);
            const auto [so, otherwise] = test(w->test);
            comes_to(&w->body, so);
            comes_to(w, otherwise);
            now_ = at_[w];
            return;
        }
        case StatementKind::For: {
            auto* const f = static_cast<ForStatement*>(s);
            statement(f->first);
            goes_on_from(&f->test);
            auto [so, otherwise] = test(f->test);
            comes_to(f, otherwise);
            now_ = std::move(so);
            body(f->body, f, &f->step);
            goes_on_from(&f->step);
            expression(f->step);
            comes_to(&f->test, now_);
            now_ = at_[f];
            return;
        }
        case StatementKind::Switch: {
            auto* const w = static_cast<SwitchStatement*>(s);
            expression(w->value);
            for (const CaseStatement* const c : w->cases) comes_to(c, now_);
            const bool has_default = std::ranges::any_of(w->cases, [](const CaseStatement* c) { return c->kind == StatementKind::Default; });
            if (!has_default) comes_to(w, now_);
            now_.reset();
            body(w->body, w, nullptr);
            goes_on_from(w);
            return;
        }
        case StatementKind::Case:
        case StatementKind::Default:
            goes_on_from(s);
            return statement(static_cast<CaseStatement*>(s)->body);
        case StatementKind::Label:
            goes_on_from(static_cast<LabelStatement*>(s)->label);
            return statement(static_cast<LabelStatement*>(s)->body);
        case StatementKind::Goto:
            comes_to(static_cast<GotoStatement*>(s)->label, now_);
            now_.reset();
            return;
        case StatementKind::Break:
            comes_to(break_, now_);
            now_.reset();
            return;
        case StatementKind::Continue:
            comes_to(continue_, now_);
            now_.reset();
            return;
        case StatementKind::Return:
            expression(static_cast<ReturnStatement*>(s)->value);
            now_.reset();
            return;
        case StatementKind::Assembly: // (it may jump to any label)
            for (const AssemblyLine& line : static_cast<AssemblyStatement*>(s)->lines) {
                if (line.label != nullptr) goes_on_from(line.label);
                for (const AssemblyLine::Use& use : line.uses)
                    if (as<LabelDeclaration>(use.declaration) != nullptr) comes_to(use.declaration, now_);
            }
            return;
        default: for_each_in(s, [&](Statement* one) { statement(one); }, [&](Expression* one) { expression(one); });
        }
    }

    Unit& unit_;
    const FunctionDeclaration& function_;
    std::unordered_map<const VariableDeclaration*, std::size_t> places_;
    std::map<const void*, State> at_;
    State now_;
    const void* break_ = nullptr;
    const void* continue_ = nullptr;
    bool is_new_ = false;
    bool speaks_ = false;
    std::vector<bool> said_;
    std::vector<Found> found_;
};

// An exception may leave a body of __try at any place: of such functions nothing is said, nor of those that have objects to destroy.
bool has_try(Statement* s) {
    if (s->kind == StatementKind::TryExcept || s->kind == StatementKind::TryFinally || s->kind == StatementKind::TryCatch) return true;
    bool found = false;
    for_each_in(s, [&](Statement* one) { found = found || has_try(one); }, [](Expression*) {});
    return found;
}

}  // namespace

void warn_of_uninitialized(Unit& unit) {
    for (const ValueDeclaration* const d : unit.defined) {
        const auto* const f = as<FunctionDeclaration>(d);
        if (f == nullptr || f->body == nullptr || f->is_implicit || !f->options.optimizes || f->frame != nullptr || has_try(f->body)) continue;
        const std::vector<const VariableDeclaration*> variables = Followed(*f, unit.target.is_16()).all();
        unit.diagnostics.go_to(f->options.treatments);
        if (!variables.empty()) Ways(unit, *f, variables);
    }
    unit.diagnostics.finish();
}

}  // namespace cb::build::front
