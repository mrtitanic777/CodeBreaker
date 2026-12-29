#include "build/front/unreachable.hpp"

#include <cstdint>
#include <optional>
#include <unordered_set>
#include <vector>

#include "build/front/inline_expansion.hpp"

namespace cb::build::front {
namespace {

// Whether an expression is known to be true or false; what its parts do is still done.
std::optional<bool> truth(const Expression* e) {
    if (e == nullptr) return std::nullopt;
    if (const auto* i = as<IntegerExpression>(e)) return i->value != 0;
    if (const auto* c = as<CastExpression>(e)) {
        if (c->cast == CastKind::ToBoolean) return truth(c->operand);
        if (c->cast != CastKind::LvalueToValue) return std::nullopt;
        // (const int c = 0;)
        const auto* r = as<ReferenceExpression>(c->operand);
        const auto* v = r != nullptr ? as<VariableDeclaration>(r->declaration) : nullptr;
        if (v == nullptr || !v->is_local || v->storage == Storage::Static || !v->type.qualifiers.is_const || v->type.qualifiers.is_volatile || !v->type->is_integer()) return std::nullopt;
        if (v->initializer == nullptr || v->initializer->kind != Initializer::Kind::Value || as<IntegerExpression>(v->initializer->value) == nullptr) return std::nullopt;
        return truth(v->initializer->value);
    }
    if (const auto* u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::Not) {
        const auto of = truth(u->operand);
        return of ? std::optional(!*of) : std::nullopt;
    }
    if (const auto* b = as<BinaryExpression>(e)) {
        if (b->op == BinaryOperator::Comma) return truth(b->right);
        if (b->op != BinaryOperator::LogicalAnd && b->op != BinaryOperator::LogicalOr) return std::nullopt;
        const bool decides = b->op == BinaryOperator::LogicalOr;        // (one side that is this says what the whole is)
        const auto left = truth(b->left), right = truth(b->right);
        if (left == decides || right == decides) return decides;
        if (left && right) return !decides;
    }
    return std::nullopt;
}

class Reach {
public:
    Reach(Unit& unit, FunctionDeclaration& f) : unit_(unit), function_(f) {}

    void run() {
        // What a label is come to from may stand behind it.
        for (std::size_t before = 0;; before = labels_.size()) {
            reached_.clear();
            flow(function_.body, true);
            if (has_assembly_) return;          // (it jumps where it likes)
            if (labels_.size() == before) break;
        }
        // (1.52c leaves the code out and keeps the texts)
        std::vector<const TextExpression*> all;
        const auto texts = [&] {
            all.clear();
            for_every_expression(*function_.body, [&](Expression& e) {
                if (const auto* t = as<TextExpression>(&e)) all.push_back(t);
            });
            return all.size();
        };
        const std::size_t written = unit_.target.is_16() ? texts() : 0;
        const std::vector<const TextExpression*> as_written = all;
        for (Statement*& s : function_.body->statements) strip(s);
        if (written != 0 && texts() != written) function_.texts = as_written;
    }

private:
    struct Around {
        bool is_loop = false;
        bool is_left = false;                   // a break that is come to
        bool continues = false;                 // ... and a continue
        Around* outer = nullptr;
    };

    // Whether the end of the statement is come to, when its beginning is or is not.
    bool flow(const Statement* s, bool live) {
        if (s == nullptr) return live;
        const std::size_t before = reached_.size();
        const bool goes_on = parts(s, live);
        if (live || reached_.size() != before) reached_.insert(s);
        return goes_on;
    }

    bool inside(const Statement* body, bool live, Around& around) {
        around.outer = around_;
        around_ = &around;
        const bool goes_on = flow(body, live);
        around_ = around.outer;
        return goes_on;
    }

    // The body of a loop. One that is come to only inside, by a goto, a case or a handler, begins again when its end is come to and the test does not end it.
    bool repeated(const Statement* body, bool live, std::optional<bool> known, Around& loop) {
        bool again = inside(body, live, loop) || loop.continues;
        if (again && !live && known != false) again = inside(body, true, loop) || loop.continues;
        return again;
    }

    bool parts(const Statement* s, bool live) {
        switch (s->kind) {
        case StatementKind::Compound:
            for (const Statement* one : static_cast<const CompoundStatement*>(s)->statements) live = flow(one, live);
            return live;
        case StatementKind::If: {
            const auto* i = static_cast<const IfStatement*>(s);
            const auto known = truth(i->test);
            const bool then = flow(i->then, live && known != false);
            const bool otherwise = flow(i->otherwise, live && known != true);
            return then || otherwise;
        }
        case StatementKind::While: {
            const auto* w = static_cast<const WhileStatement*>(s);
            const auto known = truth(w->test);
            Around loop{.is_loop = true};
            const bool again = repeated(w->body, live && known != false, known, loop);
            return loop.is_left || ((live || again) && known != true);
        }
        case StatementKind::DoWhile: {
            const auto* w = static_cast<const WhileStatement*>(s);
            Around loop{.is_loop = true};
            const auto known = truth(w->test);
            const bool again = repeated(w->body, live, known, loop);
            return loop.is_left || (again && known != true);
        }
        case StatementKind::For: {
            const auto* f = static_cast<const ForStatement*>(s);
            live = flow(f->first, live);
            const auto known = f->test == nullptr ? std::optional(true) : truth(f->test);
            Around loop{.is_loop = true};
            const bool again = repeated(f->body, live && known != false, known, loop);
            return loop.is_left || ((live || again) && known != true);
        }
        case StatementKind::Switch: {
            const auto* w = static_cast<const SwitchStatement*>(s);
            bool has_default = false;
            for (const CaseStatement* c : w->cases) {
                if (live) cases_.insert(c);
                has_default |= c->kind == StatementKind::Default;
            }
            Around around;
            const bool goes_on = inside(w->body, false, around);
            return goes_on || around.is_left || (live && !has_default);
        }
        case StatementKind::Case: case StatementKind::Default: return entered(s, static_cast<const CaseStatement*>(s)->body, live || cases_.contains(s));
        case StatementKind::Label: {
            const auto* l = static_cast<const LabelStatement*>(s);
            return entered(s, l->body, live || function_.frame != nullptr || labels_.contains(l->label));     // (a handler goes on at a label)
        }
        case StatementKind::Goto:
            if (live) labels_.insert(static_cast<const GotoStatement*>(s)->label);
            return false;
        case StatementKind::Break:
            if (live && around_ != nullptr) around_->is_left = true;
            return false;
        case StatementKind::Continue:
            for (Around* a = around_; live && a != nullptr; a = a->outer)
                if (a->is_loop) {
                    a->continues = true;
                    break;
                }
            return false;
        case StatementKind::Return: return false;
        case StatementKind::Assembly: has_assembly_ = true; return true;
        case StatementKind::TryExcept: {
            const auto* t = static_cast<const TryExceptStatement*>(s);
            flow(t->body, live);
            flow(t->handler, live || reached_.contains(t->body));
            return true;
        }
        case StatementKind::TryFinally: {
            const auto* t = static_cast<const TryFinallyStatement*>(s);
            flow(t->body, live);
            flow(t->handler, live || reached_.contains(t->body));
            return true;
        }
        default: return live;
        }
    }

    bool entered(const Statement* s, const Statement* body, bool live) {
        if (live) reached_.insert(s);
        return flow(body, live);
    }

    void strip(Statement*& s) {
        if (s == nullptr) return;
        if (!reached_.contains(s)) {
            if (s->kind == StatementKind::Empty) return;
            auto* const nothing = unit_.arena.make<Statement>(StatementKind::Empty);
            nothing->at = s->at;
            nothing->end = s->end;
            s = nothing;
            return;
        }
        switch (s->kind) {
        case StatementKind::Compound:
            for (Statement*& one : static_cast<CompoundStatement*>(s)->statements) strip(one);
            break;
        case StatementKind::If: {
            auto* const i = static_cast<IfStatement*>(s);
            strip(i->then);
            strip(i->otherwise);
            break;
        }
        case StatementKind::While: case StatementKind::DoWhile: strip(static_cast<WhileStatement*>(s)->body); break;
        case StatementKind::For: strip(static_cast<ForStatement*>(s)->body); break;
        case StatementKind::Switch: {
            // (a goto may lead past the test, to where no case is come to: the test then leads nowhere)
            auto* const w = static_cast<SwitchStatement*>(s);
            std::erase_if(w->cases, [&](const CaseStatement* c) { return !reached_.contains(c); });
            strip(w->body);
            break;
        }
        case StatementKind::Case: case StatementKind::Default: strip(static_cast<CaseStatement*>(s)->body); break;
        case StatementKind::Label: strip(static_cast<LabelStatement*>(s)->body); break;
        case StatementKind::TryExcept: {
            const auto* const t = static_cast<const TryExceptStatement*>(s);
            for (CompoundStatement* const part : {t->body, t->handler})
                for (Statement*& one : part->statements) strip(one);
            break;
        }
        case StatementKind::TryFinally: {
            const auto* const t = static_cast<const TryFinallyStatement*>(s);
            for (CompoundStatement* const part : {t->body, t->handler})
                for (Statement*& one : part->statements) strip(one);
            break;
        }
        default: break;
        }
    }

    Unit& unit_;
    FunctionDeclaration& function_;
    std::unordered_set<const Statement*> reached_;      // itself or something in it
    std::unordered_set<const Statement*> cases_;
    std::unordered_set<const LabelDeclaration*> labels_;
    Around* around_ = nullptr;
    bool has_assembly_ = false;
};

}  // namespace

void leave_out_unreachable(Unit& unit) {
    for (Declaration* const d : unit.defined)
        if (auto* const f = as<FunctionDeclaration>(d); f != nullptr && f->body != nullptr && f->options.optimizes) Reach(unit, *f).run();
}

}  // namespace cb::build::front
