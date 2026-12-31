#include "build/front/inline_expansion.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "build/front/cplusplus/c_nodes.hpp"
#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/tree_walk.hpp"
#include "build/front/expressions.hpp"

namespace cb::build::front {
namespace {

using cplusplus::CNodes;
using cplusplus::for_each_part;
using Statements = std::vector<Statement*>;

// ---- going through statements

struct Visitor {
    std::function<void(Expression*&)> expression;       // each whole one
    std::function<void(Statement*&)> statement;         // each directly inside
};

void for_each_value(Initializer* i, const std::function<void(Expression*&)>& visit) {
    if (i == nullptr) return;
    if (i->value != nullptr) visit(i->value);
    for (const Initializer::Element& e : i->elements) for_each_value(e.value, visit);
}

VariableDeclaration* in_frame(Declaration* d) {
    auto* const v = as<VariableDeclaration>(d);
    return v != nullptr && v->is_local && v->storage != Storage::Static && v->storage != Storage::Extern ? v : nullptr;
}

void for_each_in(Statement& s, const Visitor& visit) {
    const auto expression = [&](Expression*& e) {
        if (e != nullptr) visit.expression(e);
    };
    const auto statement = [&](Statement*& one) {
        if (one != nullptr) visit.statement(one);
    };
    const auto compound = [&](CompoundStatement*& c) {
        Statement* one = c;
        visit.statement(one);
        c = static_cast<CompoundStatement*>(one);
    };
    switch (s.kind) {
    case StatementKind::Expression: return expression(static_cast<ExpressionStatement&>(s).expression);
    case StatementKind::Declaration:
        for (Declaration* const d : static_cast<DeclarationStatement&>(s).declarations)
            if (const auto* const v = in_frame(d)) for_each_value(v->initializer, visit.expression);
        return;
    case StatementKind::Compound:
        for (Statement*& one : static_cast<CompoundStatement&>(s).statements) statement(one);
        return;
    case StatementKind::If: {
        auto& i = static_cast<IfStatement&>(s);
        expression(i.test);
        statement(i.then);
        return statement(i.otherwise);
    }
    case StatementKind::While: case StatementKind::DoWhile: {
        auto& w = static_cast<WhileStatement&>(s);
        expression(w.test);
        return statement(w.body);
    }
    case StatementKind::For: {
        auto& f = static_cast<ForStatement&>(s);
        statement(f.first);
        expression(f.test);
        expression(f.step);
        return statement(f.body);
    }
    case StatementKind::Switch:
        expression(static_cast<SwitchStatement&>(s).value);
        return statement(static_cast<SwitchStatement&>(s).body);
    case StatementKind::Case: case StatementKind::Default: return statement(static_cast<CaseStatement&>(s).body);
    case StatementKind::Label: return statement(static_cast<LabelStatement&>(s).body);
    case StatementKind::Return: return expression(static_cast<ReturnStatement&>(s).value);
    case StatementKind::TryExcept: {
        auto& t = static_cast<TryExceptStatement&>(s);
        compound(t.body);
        expression(t.filter);
        return compound(t.handler);
    }
    case StatementKind::TryFinally:
        compound(static_cast<TryFinallyStatement&>(s).body);
        return compound(static_cast<TryFinallyStatement&>(s).handler);
    case StatementKind::Error: case StatementKind::Empty: case StatementKind::Break: case StatementKind::Continue: case StatementKind::Goto: case StatementKind::Assembly:
    case StatementKind::Leave: case StatementKind::TryCatch: case StatementKind::EndCatch: return;
    }
}

// Every expression and every part of one, and every statement.
void for_all_in(Statement& s, const std::function<void(Expression&)>& expression, const std::function<void(Statement&)>& statement) {
    statement(s);
    const std::function<void(Expression*&)> deep = [&](Expression*& e) {
        expression(*e);
        for_each_part(*e, deep);
    };
    for_each_in(s, {deep, [&](Statement*& one) { for_all_in(*one, expression, statement); }});
}

bool has_return(const Statement* s) {
    bool found = false;
    if (s != nullptr) for_all_in(const_cast<Statement&>(*s), [](Expression&) {}, [&](Statement& one) { found |= one.kind == StatementKind::Return; });
    return found;
}

bool always_returns(const Statement* s) {
    if (s == nullptr) return false;
    if (s->kind == StatementKind::Return) return true;
    if (const auto* const c = as<CompoundStatement>(s)) return !c->statements.empty() && always_returns(c->statements.back());
    const auto* const i = as<IfStatement>(s);
    return i != nullptr && always_returns(i->then) && always_returns(i->otherwise);
}

const FunctionDeclaration* first_of(const FunctionDeclaration* f) {
    while (f->first != nullptr) f = f->first;
    return f;
}

// The function an expression names, by its first declaration.
const FunctionDeclaration* named_function(const Expression& e) {
    const auto* const r = as<ReferenceExpression>(&e);
    const auto* const f = r != nullptr ? as<FunctionDeclaration>(r->declaration) : nullptr;
    return f != nullptr ? first_of(f) : nullptr;
}

// ---- how much a function is

// The nodes Microsoft's compilers count, so that what they put in place and what they call is the same here (measured with 1.52c, 2.0 and 4.0).
class Weight {
public:
    explicit Weight(const TypeTable& types) : types_(types) {}

    int of(Statement& s) const {
        int sum = 0;
        for_all_in(s, [&](Expression& e) { sum += of_node(e); }, [&](Statement& one) { sum += of_node(one); });
        return sum;
    }

private:
    int of_node(const Expression& e) const {
        switch (e.kind) {
        case ExpressionKind::Member: return static_cast<const MemberExpression&>(e).through_pointer ? 2 : 0;
        case ExpressionKind::Unary: {
            const UnaryOperator op = static_cast<const UnaryExpression&>(e).op;
            return op == UnaryOperator::AddressOf || op == UnaryOperator::Dereference || op == UnaryOperator::Plus ? 0 : op >= UnaryOperator::PreIncrement ? 2 : 1;
        }
        case ExpressionKind::Binary: {
            // (a number of elements is made one of bytes)
            const auto& b = static_cast<const BinaryExpression&>(e);
            const auto* const p = as<PointerType>(b.left->type.type);
            const bool counts = p != nullptr && b.right->type->is_integer() && b.right->kind != ExpressionKind::Integer && types_.size_of(p->to) > 1;
            return counts ? 3 : 1;
        }
        case ExpressionKind::Conditional: return 3;
        case ExpressionKind::Call: return 2 + static_cast<int>(static_cast<const CallExpression&>(e).arguments.size());
        case ExpressionKind::Cast: {
            const auto& c = static_cast<const CastExpression&>(e);
            if (c.cast == CastKind::LvalueToValue || c.cast == CastKind::IntegerToFloating || c.cast == CastKind::FloatingToInteger || c.cast == CastKind::Floating || c.cast == CastKind::ToBoolean) return 1;
            return c.cast == CastKind::Integer && types_.size_of(c.type) != types_.size_of(c.operand->type) ? 1 : 0;
        }
        default: return 1;
        }
    }
    static int of_node(const Statement& s) {
        switch (s.kind) {
        case StatementKind::If: return static_cast<const IfStatement&>(s).otherwise != nullptr ? 4 : 2;
        case StatementKind::While: case StatementKind::DoWhile: case StatementKind::Switch: return 4;
        case StatementKind::For: return 5;
        case StatementKind::Case: case StatementKind::Default: return 2;
        case StatementKind::Expression: case StatementKind::Return: case StatementKind::Goto: case StatementKind::Assembly: return 1;
        case StatementKind::Declaration: {
            int sum = 0;
            for (Declaration* const d : static_cast<const DeclarationStatement&>(s).declarations)
                if (const auto* const v = in_frame(d); v != nullptr && v->initializer != nullptr) sum += 3;
            return sum;
        }
        default: return 0;
        }
    }

    const TypeTable& types_;
};

// ---- a body once more

// Its variables and labels are its own; a static variable stays the one it is.
class Copy {
public:
    Copy(Arena& arena, Position at) : arena_(arena), at_(at) {}

    std::unordered_map<const Declaration*, Expression*> instead;        // parameters whose argument stands in their place

    VariableDeclaration* variable(const VariableDeclaration* of) {
        VariableDeclaration*& made = variables_[of];
        if (made == nullptr) {
            made = arena_.make<VariableDeclaration>();
            static_cast<ValueDeclaration&>(*made) = *of;
            made->kind = DeclarationKind::Variable;
            made->scope = nullptr;
            made->storage = Storage::None;
            made->is_local = made->is_defined = made->is_implicit = true;
            made->has_address_taken = of->has_address_taken;
            if (of->initializer != nullptr) made->initializer = initializer(of->initializer);
        }
        return made;
    }

    Statement* statement(const Statement* s) {
        if (s == nullptr) return nullptr;
        Statement* const made = node_again(s);
        made->at = made->end = at_;
        const Visitor parts{[this](Expression*& e) { e = expression(e); }, [this](Statement*& one) { one = statement(one); }};
        if (auto* const d = as<DeclarationStatement>(made)) {
            std::erase_if(d->declarations, [](Declaration* one) { return in_frame(one) == nullptr; });
            for (Declaration*& one : d->declarations) one = variable(static_cast<VariableDeclaration*>(one));
            return made;        // (the first values came with the variables)
        }
        if (auto* const c = as<CompoundStatement>(made)) c->scope = nullptr;
        if (auto* const i = as<IfStatement>(made)) i->head_end = i->at_else = {};
        if (auto* const w = as<WhileStatement>(made)) w->head_end = {};
        if (auto* const f = as<ForStatement>(made)) f->head_end = {};
        if (auto* const g = as<GotoStatement>(made)) g->label = label(g->label);
        if (auto* const l = as<LabelStatement>(made)) l->label = label(l->label);
        if (auto* const a = as<AssemblyStatement>(made)) assembly(*a);
        for_each_in(*made, parts);
        if (made->kind == StatementKind::Case || made->kind == StatementKind::Default) cases_[s] = static_cast<CaseStatement*>(made);
        if (auto* const w = as<SwitchStatement>(made)) {
            w->head_end = {};
            for (CaseStatement*& c : w->cases) c = cases_.at(c);
        }
        return made;
    }

private:
    Expression* expression(const Expression* e) {
        // (what a parameter holds is what was given)
        if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue)
            if (const auto* const r = as<ReferenceExpression>(c->operand))
                if (const auto known = instead.find(r->declaration); known != instead.end()) return cplusplus::copy_of(arena_, known->second);
        // (of this node alone: its parts are made below)
        Expression* const made = cplusplus::node_again(arena_, e);
        made->at = at_;
        if (auto* const r = as<ReferenceExpression>(made))
            if (const auto* const v = in_frame(r->declaration)) r->declaration = variable(v);
        for_each_part(*made, [this](Expression*& part) { part = expression(part); });
        return simpler(made);
    }
    // (&x)->m is x.m
    static Expression* simpler(Expression* e) {
        auto* const m = as<MemberExpression>(e);
        const auto* const u = m != nullptr && m->through_pointer ? as<UnaryExpression>(m->object) : nullptr;
        if (u == nullptr || u->op != UnaryOperator::AddressOf || !u->operand->type->is_class() || !u->operand->is_lvalue) return e;
        const auto* const p = as<PointerType>(u->type.type);
        if (p == nullptr || p->to.type != u->operand->type.type || p->to.qualifiers.distance != u->operand->type.qualifiers.distance) return e;
        m->object = u->operand;
        m->through_pointer = false;
        return e;
    }
    Initializer* initializer(const Initializer* of) {
        auto* const made = arena_.make<Initializer>(*of);
        made->at = at_;
        if (made->value != nullptr) made->value = expression(made->value);
        for (Initializer::Element& e : made->elements) e.value = initializer(e.value);
        return made;
    }
    LabelDeclaration* label(const LabelDeclaration* of) {
        LabelDeclaration*& made = labels_[of];
        if (made == nullptr) made = arena_.make<LabelDeclaration>(*of);
        return made;
    }
    void assembly(AssemblyStatement& a) {
        for (AssemblyLine& line : a.lines) {
            line.at = at_;
            if (line.label != nullptr) line.label = label(line.label);
            for (AssemblyLine::Use& use : line.uses) {
                if (const auto* const v = in_frame(use.declaration)) use.declaration = variable(v);
                else if (const auto* const l = as<LabelDeclaration>(use.declaration)) use.declaration = label(l);
            }
        }
    }
    Statement* node_again(const Statement* s) {
        const auto again = [&]<class T>(const T* node) -> Statement* { return arena_.make<T>(*node); };
        switch (s->kind) {
        case StatementKind::Expression: return again(static_cast<const ExpressionStatement*>(s));
        case StatementKind::Declaration: return again(static_cast<const DeclarationStatement*>(s));
        case StatementKind::Compound: return again(static_cast<const CompoundStatement*>(s));
        case StatementKind::If: return again(static_cast<const IfStatement*>(s));
        case StatementKind::While: case StatementKind::DoWhile: return again(static_cast<const WhileStatement*>(s));
        case StatementKind::For: return again(static_cast<const ForStatement*>(s));
        case StatementKind::Switch: return again(static_cast<const SwitchStatement*>(s));
        case StatementKind::Case: case StatementKind::Default: return again(static_cast<const CaseStatement*>(s));
        case StatementKind::Goto: return again(static_cast<const GotoStatement*>(s));
        case StatementKind::Label: return again(static_cast<const LabelStatement*>(s));
        case StatementKind::Return: return again(static_cast<const ReturnStatement*>(s));
        case StatementKind::Assembly: return again(static_cast<const AssemblyStatement*>(s));
        default: return again(s);       // (the others have nothing in them, or their functions are never put in place)
        }
    }

    Arena& arena_;
    Position at_;
    std::unordered_map<const Declaration*, VariableDeclaration*> variables_;
    std::unordered_map<const LabelDeclaration*, LabelDeclaration*> labels_;
    std::unordered_map<const Statement*, CaseStatement*> cases_;
};

// ---- the expansion

class InlineExpansion {
public:
    explicit InlineExpansion(Unit& unit) : unit_(unit), make_(unit), c_(unit, make_), weight_(unit.types) {}

    void run() {
        const References before = references([](const FunctionDeclaration*) { return true; });
        for (ValueDeclaration* const d : unit_.defined)
            if (auto* const f = as<FunctionDeclaration>(d); f != nullptr && f->body != nullptr) candidate(*f, before);
        if (!candidates_.empty()) {
            for (ValueDeclaration* const d : unit_.defined)
                if (auto* const f = as<FunctionDeclaration>(d); f != nullptr && f->body != nullptr && !f->attributes.is_naked) function(*f);
        }
        const bool some_are_imported = leave_out_what_is_imported();
        if (some_are_imported || !expanded_.empty()) leave_out_what_nobody_names(before);
    }

private:
    using References = std::unordered_map<const FunctionDeclaration*, int>;

    // Measured: so much a function may grow in 1.52c; the later ones let it grow to three times of what it is when that is more.
    static constexpr int kGrowth16 = 400, kGrowth32 = 1000;
    // What /Ob2 takes by itself, unless it is static and called from one place.
    static constexpr int kSmall = 174;

    struct Candidate {
        FunctionDeclaration* function = nullptr;
        CompoundStatement* body = nullptr;                                  // as it was written, with variables of its own
        std::vector<const VariableDeclaration*> parameters;                 // of that body
        int weight = 0;
        std::unordered_map<const Declaration*, int> reads;                  // how often each variable is read
        std::unordered_set<const Declaration*> kept;                        // parameters that are changed, or are more than read
        std::unordered_set<const Declaration*> read_first;                  // read once, before the body changes anything
    };
    struct Around {
        const FunctionDeclaration* holder = nullptr;                        // the function a call is written in
        int depth = 0;                                                      // how many it was put in place through
        std::vector<const FunctionDeclaration*> chain;
    };

    bool is_16() const { return unit_.target.is_16(); }

    // ---- who names whom

    void count(Statement& s, References& all) const {
        for_all_in(s, [&](Expression& e) { count(e, all); }, [&](Statement& one) {
            if (const auto* const a = as<AssemblyStatement>(&one))
                for (const AssemblyLine& line : a->lines)
                    for (const AssemblyLine::Use& use : line.uses)
                        if (const auto* const f = as<FunctionDeclaration>(use.declaration)) ++all[first_of(f)];
        });
    }
    static void count(const Expression& e, References& all) {
        if (const FunctionDeclaration* const f = named_function(e)) ++all[f];
        if (const auto* const p = as<FramePlaceExpression>(&e); p != nullptr && p->function != nullptr) ++all[first_of(p->function)];
    }
    // By those functions that `counts` lets through, and by all variables.
    References references(const std::function<bool(const FunctionDeclaration*)>& counts) const {
        References all;
        const std::function<void(Expression*&)> deep = [&](Expression*& e) {
            count(*e, all);
            for_each_part(*e, deep);
        };
        for (ValueDeclaration* const d : unit_.defined) {
            if (auto* const v = as<VariableDeclaration>(d)) {
                for_each_value(v->initializer, deep);
                for_each_value(v->before, deep);
                continue;
            }
            auto* const f = as<FunctionDeclaration>(d);
            if (f == nullptr || f->body == nullptr || !counts(first_of(f))) continue;
            count(*f->body, all);
            if (f->frame == nullptr) continue;
            for (CompoundStatement* const c : f->frame->cleanups) count(*c, all);
            for (const CppFrame::Handler& h : f->frame->handlers) count(*h.body, all);
        }
        return all;
    }

    // The functions of an imported class were here for their bodies only: what is still a call goes to the other module.
    bool leave_out_what_is_imported() {
        std::unordered_set<const ValueDeclaration*> out;
        for (const ValueDeclaration* const d : unit_.defined) {
            const auto* const f = as<FunctionDeclaration>(d);
            if (f == nullptr || !f->attributes.is_import || f->is_defined) continue;
            out.insert(f);
            if (f->frame == nullptr) continue;
            out.insert(f->frame->table);
            out.insert(f->frame->parts.begin(), f->frame->parts.end());
        }
        std::erase_if(unit_.defined, [&](const ValueDeclaration* d) { return out.contains(d); });
        return !out.empty();
    }

    // One that was named before and that nothing leads to any more goes; a name in one that goes does not count.
    void leave_out_what_nobody_names(const References& before) {
        const auto may_go = [&](const FunctionDeclaration& f) {
            // (in 16 bits an inline function of an exported class is only there while somebody calls it, or when it is a
            // virtual one that is written)
            const bool is_there_anyway = !is_16() || (f.is_virtual && !f.is_implicit);
            const bool is_given_away = f.attributes.is_export && (is_there_anyway || !(f.is_inline || f.attributes.is_common));
            if (f.stays || f.frame != nullptr || is_given_away || f.storage == Storage::Extern || !before.contains(first_of(&f))) return false;
            return f.is_inline || f.attributes.is_common || (f.storage == Storage::Static && f.options.optimizes && expanded_.contains(first_of(&f)));
        };
        std::unordered_set<const FunctionDeclaration*> stays;
        for (const ValueDeclaration* const d : unit_.defined)
            if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && !may_go(*f)) stays.insert(first_of(f));
        for (std::size_t known = 0; known != stays.size();) {
            known = stays.size();
            for (const auto& [f, times] : references([&](const FunctionDeclaration* one) { return stays.contains(one); })) stays.insert(f);
        }
        std::erase_if(unit_.defined, [&](const ValueDeclaration* d) {
            const auto* const f = as<FunctionDeclaration>(d);
            return f != nullptr && !stays.contains(first_of(f));
        });
    }

    // ---- what may be put in place

    static bool is_based_on_a_variable(const Type* t) {
        const auto* const p = as<PointerType>(t);
        return p != nullptr && p->to.qualifiers.based != nullptr && p->to.qualifiers.based->kind == Based::Kind::Pointer;
    }

    // (measured: a function with a parameter that a constructor copies or a destructor ends is never expanded)
    static bool is_object(const Type* t) {
        const ClassDeclaration* const c = t->is_class() ? cplusplus::class_of(t) : nullptr;
        return c != nullptr && cplusplus::is_more_than_bytes(*c);
    }

    // Measured: `...`, __try, try and a function of 2.0's written the old way are never expanded; _asm is by 2.0 and 4.0 when they optimize. Those
    // that give back or save the stack of the function they stand in stay calls here, though Microsoft expands them.
    bool may_be_expanded(FunctionDeclaration& f) const {
        const FunctionType& type = *f.function_type();
        const Attributes& a = f.attributes;
        if (f.frame != nullptr || type.variadic || type.is_interrupt || a.is_naked || a.is_interrupt || a.saves_registers || a.loads_ds) return false;
        if (type.rules != nullptr || unit_.call_rules.contains(f.name)) return false;
        if (f.old_style && unit_.target.version == 900) return false;
        for (const ParameterDeclaration* const p : f.parameters)
            if (is_based_on_a_variable(p->type.type) || is_object(p->type.type)) return false;
        bool fits = true, has_assembly = false;
        for_all_in(*f.body, [&](Expression& e) {
            if (is_based_on_a_variable(e.type.type)) fits = false;
            if (e.kind == ExpressionKind::State || e.kind == ExpressionKind::RunCleanup || e.kind == ExpressionKind::FramePlace) fits = false;
            const auto* const r = as<ReferenceExpression>(&e);
            if (r == nullptr || r->declaration->kind != DeclarationKind::Function || r->declaration->name == nullptr) return;
            for (const std::string_view keeps_the_stack : {"_alloca", "alloca", "setjmp", "_setjmp", "_setjmpex", "_exception_code", "_exception_info", "_abnormal_termination"})
                if (*r->declaration->name == keeps_the_stack) fits = false;
        }, [&](Statement& s) {
            switch (s.kind) {
            case StatementKind::Error: case StatementKind::TryExcept: case StatementKind::TryFinally: case StatementKind::Leave: case StatementKind::TryCatch: case StatementKind::EndCatch:
                fits = false;
                break;
            case StatementKind::Assembly:
                has_assembly = true;
                for (const AssemblyLine& line : static_cast<AssemblyStatement&>(s).lines) fits &= !leaves_the_function(line.text);
                break;
            default: break;
            }
        });
        // (without a return the value is what the instructions left in the registers)
        if (has_assembly && (is_16() || !f.options.optimizes || (!type.result->is_void() && !always_returns(f.body)))) return false;
        return fits;
    }
    static bool leaves_the_function(std::string_view text) {
        text.remove_prefix(std::min(text.find_first_not_of(" \t"), text.size()));
        std::string word;
        for (const char c : text.substr(0, 4)) word += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        return word.starts_with("ret") || word.starts_with("iret");
    }

    void candidate(FunctionDeclaration& f, const References& named) {
        // (what is not inline 2.0 and 4.0 take only when they optimize)
        const bool by_itself = !f.is_inline && unit_.target.inline_level >= 2 && f.options.expands_by_itself && !f.is_implicit && (is_16() || f.options.optimizes);
        if ((!f.is_inline && !by_itself) || !may_be_expanded(f)) return;
        Candidate c;
        c.function = &f;
        c.weight = weight_.of(*f.body) + 10 + static_cast<int>(f.parameters.size());
        const auto known = named.find(first_of(&f));
        const bool is_called_once = f.storage == Storage::Static && known != named.end() && known->second == 1;
        if (by_itself && !is_called_once && c.weight > kSmall) return;
        Copy copy(unit_.arena, f.at);
        c.body = static_cast<CompoundStatement*>(copy.statement(f.body));
        for (const ParameterDeclaration* const p : f.parameters) c.parameters.push_back(copy.variable(p));
        std::unordered_map<const Declaration*, int> named_at_all;
        for_all_in(*c.body, [&](Expression& e) {
            if (const auto* const r = as<ReferenceExpression>(&e)) ++named_at_all[r->declaration];
            const auto* const cast = as<CastExpression>(&e);
            if (cast == nullptr || cast->cast != CastKind::LvalueToValue) return;
            if (const auto* const r = as<ReferenceExpression>(cast->operand)) ++c.reads[r->declaration];
        }, [](Statement&) {});
        for (const VariableDeclaration* const p : c.parameters)
            if (p->has_address_taken || p->type.qualifiers.is_volatile || !p->type->is_scalar() || named_at_all[p] != c.reads[p]) c.kept.insert(p);
        find_what_is_read_first(c);
        candidates_.emplace(first_of(&f), std::move(c));
    }

    static bool changes_something(const Expression& e) {
        const auto* const u = as<UnaryExpression>(&e);
        return e.kind == ExpressionKind::Call || e.kind == ExpressionKind::Assign || e.kind == ExpressionKind::State || e.kind == ExpressionKind::RunCleanup || (u != nullptr && u->op >= UnaryOperator::PreIncrement) ||
               e.type.qualifiers.is_volatile;
    }
    static bool only_reads(const Expression* e) {
        bool pure = !changes_something(*e);
        for_each_part(const_cast<Expression&>(*e), [&](Expression*& part) { pure = pure && only_reads(part); });
        return pure;
    }

    // Of a body whose first statement changes something last or not at all: the parameters that only this one reads, and once. What they are given
    // can be read there as well.
    static void find_what_is_read_first(Candidate& c) {
        const Statement* first = nullptr;
        for (const Statement* const s : c.body->statements) {
            if (s->kind == StatementKind::Empty) continue;
            first = s;
            break;
        }
        const auto* const statement = as<ExpressionStatement>(first);
        const auto* const result = as<ReturnStatement>(first);
        const Expression* e = statement != nullptr ? statement->expression : result != nullptr ? result->value : nullptr;
        for (const CastExpression* cast = as<CastExpression>(e); cast != nullptr; cast = as<CastExpression>(e)) e = cast->operand;
        if (e == nullptr) return;
        bool pure = true;
        std::unordered_map<const Declaration*, int> here;
        const std::function<void(Expression*&)> look = [&](Expression*& part) {
            pure = pure && !changes_something(*part);
            if (const auto* const r = as<ReferenceExpression>(part)) ++here[r->declaration];
            for_each_part(*part, look);
        };
        if (const auto* const r = as<ReferenceExpression>(e)) ++here[r->declaration];
        for_each_part(const_cast<Expression&>(*e), look);
        if (!pure || (as<UnaryExpression>(e) != nullptr && changes_something(*e))) return;
        for (const VariableDeclaration* const p : c.parameters)
            if (c.reads[p] == 1 && here[p] == 1) c.read_first.insert(p);
    }

    // ---- going through a function

    void function(FunctionDeclaration& f) {
        outermost_ = &f;
        spent_ = 0;
        may_grow_ = is_16() ? kGrowth16 : std::max(kGrowth32, 2 * (weight_.of(*f.body) + 10 + static_cast<int>(f.parameters.size())));
        around_ = {&f, 0, {first_of(&f)}};
        list(f.body->statements);
        if (f.frame == nullptr) return;
        for (CompoundStatement* const c : f.frame->cleanups) list(c->statements);
        for (const CppFrame::Handler& h : f.frame->handlers) list(h.body->statements);
    }

    void list(Statements& all) {
        Statements out;
        for (Statement* const s : all) statement(s, out);
        all = std::move(out);
    }
    void single(Statement*& s) {
        if (s == nullptr) return;
        Statements out;
        statement(s, out);
        if (out.size() == 1) {
            s = out[0];
        } else {
            c_.at_ = s->at;
            s = c_.compound(std::move(out));
        }
    }

    static bool is_nothing(const Expression* e) {
        const auto* const c = as<CastExpression>(e);
        return c != nullptr && c->cast == CastKind::ToVoid && c->operand->kind == ExpressionKind::Integer;
    }
    void add(Expression* e, Statements& to) {
        if (!is_nothing(e)) to.push_back(c_.statement(e));
    }

    void statement(Statement* s, Statements& out) {
        switch (s->kind) {
        case StatementKind::Expression: {
            auto* const e = static_cast<ExpressionStatement*>(s);
            const std::size_t before = out.size();
            e->expression = expression(e->expression, out, false);
            if (out.size() == before || !is_nothing(e->expression)) out.push_back(s);
            return;
        }
        case StatementKind::Declaration: return declaration(static_cast<DeclarationStatement*>(s), out);
        case StatementKind::Compound: list(static_cast<CompoundStatement*>(s)->statements); break;
        case StatementKind::If: {
            auto* const i = static_cast<IfStatement*>(s);
            i->test = expression(i->test, out);
            single(i->then);
            single(i->otherwise);
            break;
        }
        case StatementKind::While: {
            auto* const w = static_cast<WhileStatement*>(s);
            Statements before;
            w->test = expression(w->test, before);
            single(w->body);
            if (before.empty()) break;
            // for (;;) { ...; if (test) body else break; }
            auto* const f = unit_.arena.make<ForStatement>();
            f->at = w->at;
            f->end = w->end;
            f->head_end = w->head_end;
            f->body = tested_inside(w->test, w->body, before);
            out.push_back(f);
            return;
        }
        case StatementKind::DoWhile: {
            auto* const w = static_cast<WhileStatement*>(s);
            single(w->body);
            Statements before;
            w->test = expression(w->test, before);
            if (!before.empty()) w->body = with_behind(w->body, before);
            break;
        }
        case StatementKind::For: {
            auto* const f = static_cast<ForStatement*>(s);
            if (f->first != nullptr) {
                Statements first;
                statement(f->first, first);
                f->first = first.empty() ? nullptr : first.back();
                if (!first.empty()) out.insert(out.end(), first.begin(), first.end() - 1);
            }
            Statements before, behind;
            if (f->test != nullptr) f->test = expression(f->test, before);
            if (f->step != nullptr) f->step = expression(f->step, behind, false);
            single(f->body);
            if (!behind.empty()) f->body = with_behind(f->body, behind);
            if (!before.empty()) f->body = tested_inside(std::exchange(f->test, nullptr), f->body, before);
            break;
        }
        case StatementKind::Switch: {
            auto* const w = static_cast<SwitchStatement*>(s);
            w->value = expression(w->value, out);
            single(w->body);
            break;
        }
        case StatementKind::Case: case StatementKind::Default: single(static_cast<CaseStatement*>(s)->body); break;
        case StatementKind::Label: single(static_cast<LabelStatement*>(s)->body); break;
        case StatementKind::Return: {
            auto* const r = static_cast<ReturnStatement*>(s);
            if (r->value != nullptr) r->value = expression(r->value, out);
            break;
        }
        case StatementKind::TryExcept: {
            auto* const t = static_cast<TryExceptStatement*>(s);
            list(t->body->statements);
            // (it is worked out while the system looks for a handler: nothing can stand before it)
            Statements none;
            const bool could = std::exchange(may_stand_before_, false);
            t->filter = expression(t->filter, none);
            may_stand_before_ = could;
            list(t->handler->statements);
            break;
        }
        case StatementKind::TryFinally:
            list(static_cast<TryFinallyStatement*>(s)->body->statements);
            list(static_cast<TryFinallyStatement*>(s)->handler->statements);
            break;
        default: break;
        }
        out.push_back(s);
    }

    void declaration(DeclarationStatement* s, Statements& out) {
        // (what a first value has before it comes behind the variables before)
        DeclarationStatement* now = s;
        std::vector<Declaration*> all = std::exchange(s->declarations, {});
        for (Declaration* const d : all) {
            const auto* const v = in_frame(d);
            std::vector<Expression**> values;
            if (v != nullptr) for_each_value(v->initializer, [&](Expression*& e) { values.push_back(&e); });
            Statements before;
            operands(values, before);
            if (!before.empty()) {
                if (!now->declarations.empty()) {
                    out.push_back(now);
                    now = unit_.arena.make<DeclarationStatement>();
                    now->at = s->at;
                    now->end = s->end;
                }
                out.insert(out.end(), before.begin(), before.end());
            }
            now->declarations.push_back(d);
        }
        out.push_back(now);
    }

    Statement* tested_inside(Expression* test, Statement* body, Statements& before) {
        c_.at_ = test->at;
        auto* const i = static_cast<IfStatement*>(c_.when(test, body));
        i->otherwise = unit_.arena.make<Statement>(StatementKind::Break);
        i->otherwise->at = i->otherwise->end = test->at;
        before.push_back(i);
        return c_.compound(std::move(before));
    }

    // The body of a loop with something behind it, which `continue` goes to as well.
    Statement* with_behind(Statement* body, Statements& behind) {
        LabelDeclaration* target = nullptr;
        const std::function<void(Statement*&)> go = [&](Statement*& s) {
            if (s->kind == StatementKind::While || s->kind == StatementKind::DoWhile || s->kind == StatementKind::For) return;
            if (s->kind == StatementKind::Continue) {
                if (target == nullptr) target = new_label();
                s = jump(target, s->at);
                return;
            }
            for_each_in(*s, {[](Expression*&) {}, go});
        };
        go(body);
        c_.at_ = body->at;
        Statements all{body};
        if (target != nullptr) all.push_back(label(target, body->end));
        all.insert(all.end(), behind.begin(), behind.end());
        return c_.compound(std::move(all));
    }

    LabelDeclaration* new_label() {
        auto* const l = unit_.arena.make<LabelDeclaration>();
        l->name = unit_.arena.name("$I" + std::to_string(++labels_));
        l->is_defined = l->is_used = l->is_implicit = true;
        return l;
    }
    Statement* jump(LabelDeclaration* to, Position at) {
        auto* const g = unit_.arena.make<GotoStatement>();
        g->at = g->end = at;
        g->label = to;
        return g;
    }
    Statement* label(LabelDeclaration* l, Position at) {
        auto* const s = unit_.arena.make<LabelStatement>();
        s->at = s->end = at;
        s->label = l;
        s->body = unit_.arena.make<Statement>(StatementKind::Empty);
        s->body->at = s->body->end = at;
        return s;
    }

    // ---- expressions

    VariableDeclaration* variable(QualifiedType type) {
        VariableDeclaration* const v = c_.temporary(type.type, "$I");
        return v;
    }
    Expression* load(VariableDeclaration* v) { return c_.load(c_.name(v)); }

    // What stays what it is whatever is worked out in between.
    static bool is_fixed(const Expression* e) {
        switch (e->kind) {
        case ExpressionKind::Integer: case ExpressionKind::Floating: case ExpressionKind::Text: case ExpressionKind::Reference: return true;
        case ExpressionKind::Unary: return static_cast<const UnaryExpression*>(e)->op == UnaryOperator::AddressOf && is_fixed(static_cast<const UnaryExpression*>(e)->operand);
        case ExpressionKind::Member: return !static_cast<const MemberExpression*>(e)->through_pointer && is_fixed(static_cast<const MemberExpression*>(e)->object);
        case ExpressionKind::Cast: {
            const auto* const c = static_cast<const CastExpression*>(e);
            if (c->cast == CastKind::LvalueToValue || c->cast == CastKind::PointerBased) return false;
            return is_fixed(c->operand);
        }
        default: return false;
        }
    }

    // Works an operand out now: something is put before the rest of its expression.
    void work_out(Expression*& e, Statements& before) {
        // (an object made among the arguments has no other place; which argument comes first is the compiler's choice)
        if (is_fixed(e) || e->kind == ExpressionKind::ArgumentObject) return;
        c_.at_ = e->at;
        if (e->type->is_void()) {
            add(e, before);
            e = c_.nothing();
            return;
        }
        if (e->is_lvalue || e->type->is_function() || e->type->kind == TypeKind::Array) {
            // (a place: what leads to it is worked out; the types of a place stay)
            if (auto* const m = as<MemberExpression>(e)) return work_out(m->object, before);
            if (auto* const u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::Dereference) return work_out(u->operand, before);
            if (auto* const c = as<CastExpression>(e)) return work_out(c->operand, before);
            return;
        }
        if (auto* const m = as<MemberExpression>(e)) return work_out(m->object, before);
        VariableDeclaration* const v = variable(e->type);
        const QualifiedType type = e->type;
        add(c_.assign(c_.name(v), e), before);
        e = load(v);
        e->type = type;
    }

    // Operands in the order they are worked out.
    void operands(std::span<Expression** const> all, Statements& before) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            Statements own;
            *all[i] = expression(*all[i], own);
            if (own.empty()) continue;
            for (std::size_t k = 0; k < i; ++k) work_out(*all[k], before);
            before.insert(before.end(), own.begin(), own.end());
        }
    }

    // As it stands with the calls in it expanded; what cannot stand in an expression is put into `before`.
    Expression* expression(Expression* e, Statements& before, bool is_used = true) {
        switch (e->kind) {
        case ExpressionKind::Binary: {
            auto* const b = static_cast<BinaryExpression*>(e);
            if (b->op == BinaryOperator::Comma) {
                b->left = expression(b->left, before, false);
                Statements inner;
                b->right = expression(b->right, inner, is_used);
                if (inner.empty()) return b;
                c_.at_ = e->at;
                add(b->left, before);
                before.insert(before.end(), inner.begin(), inner.end());
                return b->right;
            }
            if (b->op != BinaryOperator::LogicalAnd && b->op != BinaryOperator::LogicalOr) break;
            b->left = expression(b->left, before);
            Statements inner;
            b->right = expression(b->right, inner);
            if (inner.empty()) return b;
            c_.at_ = e->at;
            VariableDeclaration* const v = variable(e->type);
            const auto is = [&](Expression* value) { return c_.statement(c_.assign(c_.name(v), value)); };
            inner.push_back(is(c_.choose(b->right, c_.number(1, e->type.type), c_.number(0, e->type.type), e->type.type)));
            const bool is_and = b->op == BinaryOperator::LogicalAnd;
            Statement* const known = is(c_.number(is_and ? 0 : 1, e->type.type));
            Statement* const other = c_.compound(std::move(inner));
            auto* const i = static_cast<IfStatement*>(c_.when(b->left, is_and ? other : known));
            i->otherwise = is_and ? known : other;
            before.push_back(i);
            return load(v);
        }
        case ExpressionKind::Conditional: {
            auto* const c = static_cast<ConditionalExpression*>(e);
            c->test = expression(c->test, before);
            const bool gives = is_used && !e->type->is_void();
            Statements then, otherwise;
            c->then = expression(c->then, then, gives);
            c->otherwise = expression(c->otherwise, otherwise, gives);
            if (then.empty() && otherwise.empty()) return c;
            c_.at_ = e->at;
            const bool is_place = e->is_lvalue;
            VariableDeclaration* const v = gives ? variable(is_place ? QualifiedType(make_.pointer_to(e)) : e->type) : nullptr;
            const auto side = [&](Expression* value, Statements& all) {
                if (v != nullptr) value = c_.assign(c_.name(v), is_place ? c_.address(value) : value);
                add(value, all);
                return c_.compound(std::move(all));
            };
            CompoundStatement* const a = side(c->then, then);
            CompoundStatement* const b = side(c->otherwise, otherwise);
            auto* const i = static_cast<IfStatement*>(c_.when(c->test, a));
            i->otherwise = b;
            before.push_back(i);
            return v == nullptr ? c_.nothing() : is_place ? c_.at(load(v)) : load(v);
        }
        case ExpressionKind::ArgumentObject: {
            // (there is no room for it before the arguments are pushed)
            auto* const a = static_cast<ArgumentObjectExpression*>(e);
            Statements none;
            const bool could = std::exchange(may_stand_before_, false);
            a->make = expression(a->make, none, false);
            may_stand_before_ = could;
            return a;
        }
        case ExpressionKind::Call: {
            auto* const c = static_cast<CallExpression*>(e);
            std::vector<Expression**> parts = in_order(*c);
            parts.push_back(&c->function);
            operands(parts, before);
            return called(c, before, is_used);
        }
        case ExpressionKind::Cast:
            if (auto* const c = static_cast<CastExpression*>(e); c->cast == CastKind::ToVoid) {
                c->operand = expression(c->operand, before, false);
                return c->operand->type->is_void() ? c->operand : c;
            }
            break;
        default: break;
        }
        std::vector<Expression**> parts;
        for_each_part(*e, [&](Expression*& part) { parts.push_back(&part); });
        operands(parts, before);
        return e;
    }

    // The arguments as a call has them worked out: the last one first, as they are pushed; pascal's the first one first.
    std::vector<Expression**> in_order(CallExpression& c) const {
        std::vector<Expression**> all;
        for (Expression*& a : c.arguments) all.push_back(&a);
        const Type* of = c.function->type.type;
        if (const auto* const p = as<PointerType>(of)) of = p->to.type;
        const auto* const type = as<FunctionType>(of);
        const Convention how = type == nullptr || type->convention == Convention::Default ? unit_.target.convention : type->convention;
        if (how != Convention::Pascal && !(is_16() && how == Convention::Fastcall)) std::ranges::reverse(all);
        return all;
    }

    // ---- a call

    const Candidate* candidate_of(const CallExpression& c) const {
        const Expression* f = c.function;
        // (*f)(x) is f(x)
        for (;;) {
            const auto* const u = as<UnaryExpression>(f);
            const auto* const cast = as<CastExpression>(f);
            if (u != nullptr && u->op == UnaryOperator::Dereference) f = u->operand;
            else if (cast != nullptr && cast->cast == CastKind::FunctionToPointer) f = cast->operand;
            else break;
        }
        const FunctionDeclaration* const named = c.is_virtual ? nullptr : named_function(*f);
        const auto known = candidates_.find(named);
        if (known == candidates_.end()) return nullptr;
        const Candidate& k = known->second;
        // (in 1.52c the pragmas hold for the function that grows, later for the one the call is written in)
        const FunctionDeclaration::Options& options = (is_16() ? outermost_ : around_.holder)->options;
        if (around_.depth >= options.inline_depth || spent_ + k.weight > may_grow_) return nullptr;
        if (!options.expands_recursion && std::ranges::find(around_.chain, named) != around_.chain.end()) return nullptr;
        if (c.arguments.size() != k.parameters.size()) return nullptr;
        for (std::size_t i = 0; i < c.arguments.size(); ++i) {
            const QualifiedType given = c.arguments[i]->type, wanted = k.parameters[i]->type;
            if (given.type != wanted.type && !(given->is_pointer() && wanted->is_pointer() && unit_.types.size_of(given) == unit_.types.size_of(wanted))) return nullptr;
        }
        return &k;
    }

    // Whether an argument may be worked out where its parameter is read, and how many nodes that is.
    std::optional<int> size_in_place(const Expression* e) const {
        switch (e->kind) {
        case ExpressionKind::Integer: case ExpressionKind::Floating: case ExpressionKind::Text: return 1;
        case ExpressionKind::Reference: return 1;
        case ExpressionKind::Unary: {
            const auto* const u = static_cast<const UnaryExpression*>(e);
            return u->op == UnaryOperator::AddressOf || u->op == UnaryOperator::Dereference ? size_in_place(u->operand) : std::nullopt;
        }
        case ExpressionKind::Member: {
            const auto* const m = static_cast<const MemberExpression*>(e);
            const auto inner = size_in_place(m->object);
            return inner ? std::optional(*inner + 1) : std::nullopt;
        }
        case ExpressionKind::Binary: {
            const auto* const b = static_cast<const BinaryExpression*>(e);
            if ((b->op != BinaryOperator::Add && b->op != BinaryOperator::Subtract) || b->right->kind != ExpressionKind::Integer) return std::nullopt;
            const auto inner = size_in_place(b->left);
            return inner ? std::optional(*inner + 1) : std::nullopt;
        }
        case ExpressionKind::Cast: {
            const auto* const c = static_cast<const CastExpression*>(e);
            switch (c->cast) {
            case CastKind::LvalueToValue: {
                // (only a variable nobody else can reach is still the same in the middle of the body)
                const auto* const r = as<ReferenceExpression>(c->operand);
                const VariableDeclaration* const v = r != nullptr ? in_frame(r->declaration) : nullptr;
                return v != nullptr && !v->has_address_taken && !v->type.qualifiers.is_volatile && v->type->is_scalar() ? std::optional(1) : std::nullopt;
            }
            case CastKind::ArrayToPointer: case CastKind::FunctionToPointer: case CastKind::Pointer: case CastKind::NullPointer: case CastKind::Qualifiers: return size_in_place(c->operand);
            case CastKind::Integer: {
                const auto inner = size_in_place(c->operand);
                return inner ? std::optional(*inner + 1) : std::nullopt;
            }
            default: return std::nullopt;
            }
        }
        default: return std::nullopt;
        }
    }
    static bool has_text(const Expression* e) {
        bool found = e->kind == ExpressionKind::Text;
        for_each_part(const_cast<Expression&>(*e), [&](Expression*& part) { found |= has_text(part); });
        return found;
    }

    Expression* called(CallExpression* call, Statements& before, bool is_used) {
        const Candidate* const k = candidate_of(*call);
        if (k == nullptr) return call;
        const int spent = spent_;
        spent_ += k->weight;
        const Position at = call->at;
        c_.at_ = at;
        Copy copy(unit_.arena, at);
        // The parameters: variables with what is given, in the order of the call.
        Statements firsts;
        const std::vector<Expression**> arguments = in_order(*call);
        std::size_t last_change = 0;        // behind the last argument that does more than read
        for (std::size_t i = 0; i < arguments.size(); ++i)
            if (!only_reads(*arguments[i])) last_change = i + 1;
        for (std::size_t at_argument = 0; at_argument < arguments.size(); ++at_argument) {
            Expression** const argument = arguments[at_argument];
            const auto i = static_cast<std::size_t>(argument - call->arguments.data());
            const VariableDeclaration* const p = k->parameters[i];
            // (an object made for the parameter is made in the variable that stands for it)
            if (auto* const object = as<ArgumentObjectExpression>(*argument)) {
                VariableDeclaration* const v = copy.variable(p);
                v->has_address_taken = true;
                Expression* const start = c_.assign(object->where, c_.pointer(c_.address(c_.name(v)), object->where->type.type));
                firsts.push_back(c_.statement(c_.comma(start, effect(object->make))));
                continue;
            }
            const auto known = k->reads.find(p);
            const int reads = known != k->reads.end() ? known->second : 0;
            const bool is_same = are_same((*argument)->type.type, p->type.type) || (p->type->is_pointer() && !is_based_on_a_variable((*argument)->type.type));
            const std::optional<int> size = size_in_place(*argument);
            if (!k->kept.contains(p) && size && is_same && (reads <= 1 || (*size <= 3 && !has_text(*argument)))) {
                copy.instead[p] = c_.pointer(*argument, p->type.type);
                continue;
            }
            if (!k->kept.contains(p) && is_same && k->read_first.contains(p) && at_argument >= last_change) {
                copy.instead[p] = c_.pointer(*argument, p->type.type);
                continue;
            }
            firsts.push_back(c_.statement(c_.assign(c_.name(copy.variable(p)), *argument)));
        }
        auto* const body = static_cast<CompoundStatement*>(copy.statement(k->body));
        const Around outer = around_;
        around_.holder = k->function;
        ++around_.depth;
        around_.chain.push_back(first_of(k->function));
        const bool could = std::exchange(may_stand_before_, true);
        list(body->statements);
        may_stand_before_ = could;
        around_ = outer;
        c_.at_ = at;
        const bool gives = is_used && !call->type->is_void();
        Expression* made = nullptr;
        if (!may_stand_before_ || is_short(body->statements)) made = as_expression(firsts, body->statements, gives ? call->type.type : nullptr);
        if (made == nullptr && !may_stand_before_) {
            spent_ = spent;
            return call;
        }
        expanded_.insert(first_of(k->function));
        outermost_->drops_float |= k->function->drops_float;
        if (made != nullptr) return made;
        VariableDeclaration* const result = gives ? variable(call->type) : nullptr;
        LabelDeclaration* end = nullptr;
        give_results(body->statements, result, end, true);
        before.insert(before.end(), firsts.begin(), firsts.end());
        before.push_back(body);
        if (end != nullptr) before.push_back(label(end, at));
        return result != nullptr ? load(result) : c_.nothing();
    }

    // Few enough to stand in the middle of an expression; more go before it.
    static bool is_short(const Statements& all) {
        int choices = 0;
        for (const Statement* const s : all) choices += s->kind == StatementKind::If;
        return choices <= 1 && all.size() <= 5;
    }

    // A body without loops and jumps as one expression, null when it is none. `gives`: the type of what comes out, null when nobody wants it.
    Expression* as_expression(const Statements& firsts, const Statements& body, const Type* gives) {
        if (gives != nullptr && !gives->is_scalar()) {
            // (a record stays what the only statement gives)
            const auto* const r = firsts.empty() && body.size() == 1 ? as<ReturnStatement>(body[0]) : nullptr;
            return r != nullptr ? r->value : nullptr;
        }
        Statements all = firsts;
        all.insert(all.end(), body.begin(), body.end());
        return flow(all, 0, gives);
    }
    Expression* effect(Expression* e) { return e->type->is_void() ? e : make_.cast_node(CastKind::ToVoid, c_.basic(TypeKind::Void), e); }
    Expression* then(Expression* first, Expression* rest, const Type* gives) {
        if (rest == nullptr || first == nullptr) return nullptr;
        return gives == nullptr && is_nothing(rest) ? effect(first) : is_nothing(first) ? rest : c_.comma(first, rest);
    }
    static void append(Statements& to, Statement* s) {
        if (s == nullptr) return;
        if (const auto* const c = as<CompoundStatement>(s)) to.insert(to.end(), c->statements.begin(), c->statements.end());
        else to.push_back(s);
    }
    Expression* flow(const Statements& all, std::size_t from, const Type* gives) {
        if (from == all.size()) {
            // (nothing is given back where something is wanted: any value will do)
            if (gives == nullptr) return c_.nothing();
            return gives->is_floating() ? static_cast<Expression*>(make_.floating(gives, Real(), c_.at_)) : gives->is_integer() || gives->is_pointer() ? c_.pointer(c_.number(0), gives) : nullptr;
        }
        const Statement* const s = all[from];
        const auto rest = [&] { return Statements(all.begin() + static_cast<std::ptrdiff_t>(from) + 1, all.end()); };
        switch (s->kind) {
        case StatementKind::Empty: return flow(all, from + 1, gives);
        case StatementKind::Expression: {
            Expression* const e = static_cast<const ExpressionStatement*>(s)->expression;
            if (!e->type->is_void() && !e->type->is_scalar()) return nullptr;
            return then(e, flow(all, from + 1, gives), gives);
        }
        case StatementKind::Declaration: {
            Expression* first = nullptr;
            for (Declaration* const d : static_cast<const DeclarationStatement*>(s)->declarations) {
                auto* const v = static_cast<VariableDeclaration*>(d);
                if (v->initializer == nullptr) continue;
                if (v->initializer->kind != Initializer::Kind::Value || !v->type->is_scalar()) return nullptr;
                first = c_.comma(first, c_.assign(c_.name(v), v->initializer->value));
            }
            Expression* const more = flow(all, from + 1, gives);
            return first != nullptr ? then(first, more, gives) : more;
        }
        case StatementKind::Compound: {
            Statements flat = static_cast<const CompoundStatement*>(s)->statements;
            const Statements behind = rest();
            flat.insert(flat.end(), behind.begin(), behind.end());
            return flow(flat, 0, gives);
        }
        case StatementKind::Return: {
            Expression* const e = static_cast<const ReturnStatement*>(s)->value;
            if (gives == nullptr) return e == nullptr ? c_.nothing() : effect(e);
            return e == nullptr ? flow({}, 0, gives) : e;
        }
        case StatementKind::If: {
            const auto* const i = static_cast<const IfStatement*>(s);
            Statements a, b;
            append(a, i->then);
            append(b, i->otherwise);
            const Type* const type = gives != nullptr ? gives : c_.basic(TypeKind::Void);
            const auto choose = [&](const Type* side) {
                Expression *const x = flow(a, 0, side), *const y = flow(b, 0, side);
                return x == nullptr || y == nullptr ? nullptr : c_.choose(i->test, x, y, side != nullptr ? type : c_.basic(TypeKind::Void));
            };
            if (!has_return(i->then) && !has_return(i->otherwise)) {
                Expression* const chosen = choose(nullptr);
                return chosen != nullptr ? then(chosen, flow(all, from + 1, gives), gives) : nullptr;
            }
            // (what follows belongs to the side that goes on)
            const bool then_ends = always_returns(i->then), otherwise_ends = always_returns(i->otherwise);
            if (!then_ends && !otherwise_ends) return nullptr;
            const Statements behind = rest();
            if (!then_ends) a.insert(a.end(), behind.begin(), behind.end());
            else if (!otherwise_ends) b.insert(b.end(), behind.begin(), behind.end());
            return choose(gives);
        }
        default: return nullptr;
        }
    }

    // `return x` made `result = x` and a jump to the end; none where control comes there by itself.
    void give_results(Statements& all, VariableDeclaration* result, LabelDeclaration*& end, bool is_last) {
        Statements out;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const bool ends = is_last && i + 1 == all.size();
            if (const auto* const r = as<ReturnStatement>(all[i])) {
                if (r->value != nullptr) {
                    c_.at_ = r->at;
                    add(result != nullptr && !r->value->type->is_void() ? c_.assign(c_.name(result), r->value) : r->value, out);
                }
                if (ends) continue;
                if (end == nullptr) end = new_label();
                out.push_back(jump(end, r->at));
                continue;
            }
            Statement* s = all[i];
            const bool passes_on = s->kind == StatementKind::Compound || s->kind == StatementKind::If || s->kind == StatementKind::Label;
            for_each_in(*s, {[](Expression*&) {}, [&](Statement*& one) {
                if (auto* const c = as<CompoundStatement>(one)) return give_results(c->statements, result, end, ends && passes_on);
                Statements alone{one};
                give_results(alone, result, end, ends && passes_on);
                if (alone.size() == 1) one = alone[0];
                else one = c_.compound(std::move(alone));
            }});
            out.push_back(s);
        }
        all = std::move(out);
    }

    Unit& unit_;
    Expressions make_;
    CNodes c_;
    Weight weight_;
    std::unordered_map<const FunctionDeclaration*, Candidate> candidates_;
    std::unordered_set<const FunctionDeclaration*> expanded_;
    FunctionDeclaration* outermost_ = nullptr;      // the function that grows
    int spent_ = 0, may_grow_ = 0;
    Around around_;
    bool may_stand_before_ = true;                  // statements, before the one an expression is in
    int labels_ = 0;
};

}  // namespace

void for_every_expression(Statement& s, const std::function<void(Expression&)>& visit) {
    for_all_in(s, visit, [](Statement&) {});
}
void for_every_statement(Statement& s, const std::function<void(Statement&)>& visit) {
    for_all_in(s, [](Expression&) {}, visit);
}

void expand_inline(Unit& unit) {
    if (unit.target.inline_level != 0) InlineExpansion(unit).run();
}

}  // namespace cb::build::front
