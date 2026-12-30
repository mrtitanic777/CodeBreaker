#include "build/front/never_set.hpp"

#include <algorithm>
#include <iterator>
#include <unordered_set>

#include "build/front/cplusplus/tree_walk.hpp"

namespace cb::build::front {
namespace {

const VariableDeclaration* variable_of(const Expression* e) {
    const auto* const r = as<ReferenceExpression>(e);
    const auto* const v = r != nullptr ? as<VariableDeclaration>(r->declaration) : nullptr;
    const bool is_own = v != nullptr && v->kind == DeclarationKind::Variable && v->is_local && v->storage != Storage::Static && v->storage != Storage::Extern;
    return is_own && v->name != nullptr ? v : nullptr;
}

class InOrder {
public:
    explicit InOrder(const FunctionDeclaration& f) { statement(f.body); }

    std::vector<std::string> names() const {
        std::vector<std::string> out;
        for (const VariableDeclaration* const v : read_)
            if (early_.contains(v) || !set_.contains(v)) out.push_back(*v->name);
        return out;
    }

private:
    void read(const VariableDeclaration* v) {
        if (std::ranges::find(read_, v) == read_.end()) read_.push_back(v);
        if (!after_label_ && !set_.contains(v)) early_.insert(v);
    }

    void initializer(const Initializer& i) {
        if (i.value != nullptr) expression(i.value);
        for (const Initializer::Element& e : i.elements)
            if (e.value != nullptr) initializer(*e.value);
    }

    // `to = value`: a value that is a variable alone is read after `to` has its own, so that `x = x` names nobody.
    void given(const VariableDeclaration* to, Expression* value) {
        const Expression* plain = value;
        while (const auto* const c = as<CastExpression>(plain)) {
            if (c->is_written) break;
            plain = c->operand;
        }
        const bool is_variable = variable_of(plain) != nullptr;
        if (is_variable) set_.insert(to);
        expression(value);
        set_.insert(to);
    }

    void expression(Expression* e) {
        if (e == nullptr) return;
        if (const VariableDeclaration* const v = variable_of(e)) return read(v);
        if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::ArrayToPointer) {
            if (const VariableDeclaration* const v = variable_of(c->operand)) return void(set_.insert(v));
        }
        if (const auto* const u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::AddressOf) {
            if (const VariableDeclaration* const v = variable_of(u->operand)) return void(set_.insert(v));
        }
        if (const auto* const m = as<MemberExpression>(e); m != nullptr && !m->through_pointer) {
            if (const VariableDeclaration* const v = variable_of(m->object)) return void(set_.insert(v));
        }
        if (const auto* const a = as<AssignExpression>(e); a != nullptr && !a->has_operator) {
            if (const VariableDeclaration* const v = variable_of(a->to)) return given(v, a->value);
        }
        cplusplus::for_each_part(*e, [&](Expression*& part) { expression(part); });
    }

    void statement(Statement* s) {
        if (s == nullptr) return;
        switch (s->kind) {
        case StatementKind::Compound:
            for (Statement* const one : static_cast<CompoundStatement*>(s)->statements) statement(one);
            return;
        case StatementKind::Declaration:
            for (Declaration* const d : static_cast<DeclarationStatement*>(s)->declarations) {
                const auto* const v = as<VariableDeclaration>(d);
                if (v == nullptr || v->initializer == nullptr || v->storage == Storage::Static) continue;
                set_.insert(v);
                initializer(*v->initializer);
            }
            return;
        case StatementKind::Expression: return expression(static_cast<ExpressionStatement*>(s)->expression);
        case StatementKind::If: {
            auto* const i = static_cast<IfStatement*>(s);
            expression(i->test);
            statement(i->then);
            after_label_ = true;
            return statement(i->otherwise);
        }
        case StatementKind::While: {
            auto* const w = static_cast<WhileStatement*>(s);
            after_label_ = true;
            expression(w->test);
            return statement(w->body);
        }
        case StatementKind::DoWhile: {
            auto* const w = static_cast<WhileStatement*>(s);
            after_label_ = true;
            statement(w->body);
            return expression(w->test);
        }
        case StatementKind::For: {
            auto* const f = static_cast<ForStatement*>(s);
            statement(f->first);
            after_label_ = true;
            expression(f->test);
            expression(f->step);
            return statement(f->body);
        }
        case StatementKind::Switch: {
            auto* const w = static_cast<SwitchStatement*>(s);
            expression(w->value);
            statement(w->body);
            after_label_ = true;
            return;
        }
        case StatementKind::Case: case StatementKind::Default: return statement(static_cast<CaseStatement*>(s)->body);
        case StatementKind::Label:
            after_label_ = true;
            return statement(static_cast<LabelStatement*>(s)->body);
        case StatementKind::Return: return expression(static_cast<ReturnStatement*>(s)->value);
        case StatementKind::Assembly:       // (what it does with them is not looked at)
            for (const AssemblyLine& line : static_cast<AssemblyStatement*>(s)->lines)
                for (const AssemblyLine::Use& use : line.uses)
                    if (const auto* const v = as<VariableDeclaration>(use.declaration)) set_.insert(v);
            return;
        case StatementKind::TryExcept: {
            auto* const t = static_cast<TryExceptStatement*>(s);
            after_label_ = true;
            statement(t->body);
            expression(t->filter);
            return statement(t->handler);
        }
        case StatementKind::TryFinally: {
            auto* const t = static_cast<TryFinallyStatement*>(s);
            after_label_ = true;
            statement(t->body);
            return statement(t->handler);
        }
        default: return;
        }
    }

    std::vector<const VariableDeclaration*> read_;
    std::unordered_set<const VariableDeclaration*> set_, early_;
    bool after_label_ = false;
};

}  // namespace

std::vector<std::string> never_set(const Unit& unit) {
    std::vector<std::string> out;
    for (const ValueDeclaration* const d : unit.defined) {
        const auto* const f = as<FunctionDeclaration>(d);
        if (f == nullptr || f->body == nullptr) continue;
        std::ranges::move(InOrder(*f).names(), std::back_inserter(out));
    }
    return out;
}

}  // namespace cb::build::front
