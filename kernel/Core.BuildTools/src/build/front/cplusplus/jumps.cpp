// Jumps past the first value of a variable: to a case, a default or a label behind it in its block (see cplusplus.hpp).
#include <algorithm>
#include <cstddef>
#include <format>
#include <ranges>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "build/front/cplusplus/cplusplus.hpp"

namespace cb::build::front::cplusplus {

namespace {

// One function gone through in the order of its text. The variables with first values are counted as they come, so
// that those a jump goes past are the ones still in reach that were counted after it.
class Jumps {
public:
    explicit Jumps(Diagnostics& diagnostics) : diagnostics_(diagnostics) {}

    void go(const Statement* s) {
        if (s == nullptr) return;
        switch (s->kind) {
        case StatementKind::Declaration:
            for (const Declaration* const d : static_cast<const DeclarationStatement*>(s)->declarations)
                if (const auto* const v = as<VariableDeclaration>(d); v != nullptr && v->initializer != nullptr)
                    in_reach_.push_back({count_++, v});
            return;
        case StatementKind::Compound: return block(static_cast<const CompoundStatement*>(s));
        case StatementKind::If:
            go(static_cast<const IfStatement*>(s)->then);
            return go(static_cast<const IfStatement*>(s)->otherwise);
        case StatementKind::While:
        case StatementKind::DoWhile: return go(static_cast<const WhileStatement*>(s)->body);
        case StatementKind::For: // (what is declared in its brackets is there behind it, too)
            go(static_cast<const ForStatement*>(s)->first);
            return go(static_cast<const ForStatement*>(s)->body);
        case StatementKind::Switch: {
            const std::size_t outer = std::exchange(switch_, count_);
            go(static_cast<const SwitchStatement*>(s)->body);
            switch_ = outer;
            return;
        }
        case StatementKind::Case:
            past(switch_, s->at, 2360, "'case' label", 0);
            return go(static_cast<const CaseStatement*>(s)->body);
        case StatementKind::Default:
            past(switch_, s->at, 2361, "'default' label", 0);
            return go(static_cast<const CaseStatement*>(s)->body);
        case StatementKind::Goto: gone_[static_cast<const GotoStatement*>(s)->label].push_back(count_); return;
        case StatementKind::Label: {
            const LabelDeclaration* const label = static_cast<const LabelStatement*>(s)->label;
            // (what an earlier label or case was said to skip is not named again)
            const std::size_t said = said_;
            if (const auto from = gone_.find(label); from != gone_.end())
                for (const std::size_t one : std::views::reverse(from->second))
                    past(one, s->at, 2362, "'goto " + *label->name + "'", said);
            return go(static_cast<const LabelStatement*>(s)->body);
        }
        case StatementKind::TryExcept:
            block(static_cast<const TryExceptStatement*>(s)->body);
            return block(static_cast<const TryExceptStatement*>(s)->handler);
        case StatementKind::TryFinally:
            block(static_cast<const TryFinallyStatement*>(s)->body);
            return block(static_cast<const TryFinallyStatement*>(s)->handler);
        case StatementKind::TryCatch:
            block(static_cast<const TryCatchStatement*>(s)->body);
            for (const CatchClause& c : static_cast<const TryCatchStatement*>(s)->clauses) block(c.handler);
            return;
        default: return;
        }
    }

private:
    struct Variable {
        std::size_t number;
        const VariableDeclaration* declaration;
    };

    void block(const CompoundStatement* s) {
        if (s == nullptr) return;
        const std::size_t before = in_reach_.size();
        for (const Statement* const one : s->statements) go(one);
        in_reach_.resize(before);
    }
    // `unsaid`: only variables from this number on.
    void past(std::size_t from, Position at, int number, const std::string& what, std::size_t unsaid) {
        for (auto v = in_reach_.rbegin(); v != in_reach_.rend() && v->number >= std::max(from, unsaid); ++v) {
            diagnostics_.error(at, number,
                               std::format("initialization of '{}' is skipped by {}", *v->declaration->name, what));
            said_ = std::max(said_, v->number + 1);
        }
    }

    Diagnostics& diagnostics_;
    std::vector<Variable> in_reach_;
    std::size_t count_ = 0;
    std::size_t switch_ = 0; // counted when the innermost switch began
    std::size_t said_ = 0;   // the variables before this one were named, or are out of question
    std::unordered_map<const LabelDeclaration*, std::vector<std::size_t>> gone_; // counted at each goto
};

} // namespace

void Cplusplus::check_jumps() {
    std::vector<const FunctionDeclaration*> all(in_classes_.begin(), in_classes_.end());
    for (const ValueDeclaration* const d : unit_.defined)
        if (const auto* const f = as<FunctionDeclaration>(d)) all.push_back(f);
    for (const FunctionDeclaration* const f : all) Jumps(unit_.diagnostics).go(f->body);
}

} // namespace cb::build::front::cplusplus
