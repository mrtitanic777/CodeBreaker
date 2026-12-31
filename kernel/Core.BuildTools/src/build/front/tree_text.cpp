#include "build/front/tree_text.hpp"

#include <format>

namespace cb::build::front {
namespace {

const char* name_of(UnaryOperator op) {
    switch (op) {
    case UnaryOperator::Plus: return "+";
    case UnaryOperator::Minus: return "-";
    case UnaryOperator::Not: return "!";
    case UnaryOperator::Complement: return "~";
    case UnaryOperator::AddressOf: return "&";
    case UnaryOperator::Dereference: return "*";
    case UnaryOperator::PreIncrement: return "++x";
    case UnaryOperator::PreDecrement: return "--x";
    case UnaryOperator::PostIncrement: return "x++";
    case UnaryOperator::PostDecrement: return "x--";
    }
    return "";
}

const char* name_of(BinaryOperator op) {
    static constexpr const char* kNames[] = {"*", "/", "%", "+", "-", "<<", ">>", "<", "<=", ">", ">=", "==", "!=", "&", "^", "|", "&&", "||", ","};
    return kNames[static_cast<std::size_t>(op)];
}

std::string name_of(const Declaration* d) { return d != nullptr && d->name != nullptr ? *d->name : "<unnamed>"; }

std::string cast_text(const CastExpression* c) {
    const std::string inner = text_of(c->operand);
    switch (c->cast) {
    case CastKind::LvalueToValue: return "(value " + inner + ")";
    case CastKind::ArrayToPointer: case CastKind::FunctionToPointer: return "(address " + inner + ")";
    case CastKind::ToVoid: return "(void " + inner + ")";
    case CastKind::UserDefined: return "(converted " + inner + ")";
    case CastKind::DerivedToBase: return "(base '" + text_of(c->type) + "' " + inner + ")";
    case CastKind::BaseToDerived: return "(derived '" + text_of(c->type) + "' " + inner + ")";
    default: return "(as '" + text_of(c->type) + "' " + inner + ")";
    }
}

std::string list(const std::vector<Expression*>& all) {
    std::string out;
    for (const Expression* e : all) out += " " + text_of(e);
    return out;
}

}  // namespace

std::string text_of(const Expression* e) {
    if (e == nullptr) return "-";
    switch (e->kind) {
    case ExpressionKind::Error: return "error";
    case ExpressionKind::Integer: {
        const std::uint64_t v = static_cast<const IntegerExpression*>(e)->value;
        std::string out = std::to_string(static_cast<std::int64_t>(v));
        if (e->type->kind != TypeKind::Int) out += "'" + text_of(e->type) + "'";
        return out;
    }
    case ExpressionKind::Floating: return std::format("{}'{}'", static_cast<const FloatingExpression*>(e)->value.to_double(), text_of(e->type));
    case ExpressionKind::Text: {
        std::string out = "\"";
        for (const char c : static_cast<const TextExpression*>(e)->bytes) out += c == '\0' ? '.' : c;
        return out + "\"";
    }
    case ExpressionKind::Reference: return name_of(static_cast<const ReferenceExpression*>(e)->declaration);
    case ExpressionKind::Overloaded: return "(overloaded " + name_of(static_cast<const OverloadedExpression*>(e)->functions) + ")";
    case ExpressionKind::Member: {
        const auto* m = static_cast<const MemberExpression*>(e);
        return std::string("(") + (m->through_pointer ? "-> " : ". ") + text_of(m->object) + " " + name_of(m->member) + ")";
    }
    case ExpressionKind::Unary: {
        const auto* u = static_cast<const UnaryExpression*>(e);
        return std::string("(") + name_of(u->op) + " " + text_of(u->operand) + ")";
    }
    case ExpressionKind::Binary: {
        const auto* b = static_cast<const BinaryExpression*>(e);
        return std::string("(") + name_of(b->op) + " " + text_of(b->left) + " " + text_of(b->right) + ")";
    }
    case ExpressionKind::Assign: {
        const auto* a = static_cast<const AssignExpression*>(e);
        if (!a->has_operator) return "(= " + text_of(a->to) + " " + text_of(a->value) + ")";
        return std::string("(") + name_of(a->op) + "= '" + text_of(a->worked_out_as) + "' " + text_of(a->to) + " " + text_of(a->value) + ")";
    }
    case ExpressionKind::Conditional: {
        const auto* c = static_cast<const ConditionalExpression*>(e);
        return "(? " + text_of(c->test) + " " + text_of(c->then) + " " + text_of(c->otherwise) + ")";
    }
    case ExpressionKind::Call: {
        const auto* c = static_cast<const CallExpression*>(e);
        return std::string(c->is_virtual ? "(virtual " : "(call ") + text_of(c->function) + list(c->arguments) + ")";
    }
    case ExpressionKind::Cast: return cast_text(static_cast<const CastExpression*>(e));
    case ExpressionKind::SizeOf: return "(sizeof)";
    case ExpressionKind::SegmentOffset: {
        const auto* s = static_cast<const SegmentOffsetExpression*>(e);
        return "(:> " + text_of(s->segment) + " " + text_of(s->offset) + ")";
    }
    case ExpressionKind::SegmentName: return "(segname " + *static_cast<const SegmentNameExpression*>(e)->segment + ")";
    case ExpressionKind::This: return "this";
    case ExpressionKind::PointerToMember: return "(member " + name_of(static_cast<const PointerToMemberExpression*>(e)->member) + ")";
    case ExpressionKind::MemberOfPointer: {
        const auto* m = static_cast<const MemberOfPointerExpression*>(e);
        return std::string("(") + (m->through_pointer ? "->* " : ".* ") + text_of(m->object) + " " + text_of(m->pointer) + ")";
    }
    case ExpressionKind::New: {
        const auto* n = static_cast<const NewExpression*>(e);
        return "(new '" + text_of(n->made) + "'" + (n->count != nullptr ? "[" + text_of(n->count) + "]" : "") + list(n->placement) + (n->value != nullptr ? " " + text_of(n->value) : "") + ")";
    }
    case ExpressionKind::Delete: {
        const auto* d = static_cast<const DeleteExpression*>(e);
        return std::string(d->is_array ? "(delete[] " : "(delete ") + text_of(d->pointer) + ")";
    }
    case ExpressionKind::Throw: return "(throw " + text_of(static_cast<const ThrowExpression*>(e)->value) + ")";
    case ExpressionKind::TypeId: {
        const auto* t = static_cast<const TypeIdExpression*>(e);
        return "(typeid " + (t->expression != nullptr ? text_of(t->expression) : "'" + text_of(t->of) + "'") + ")";
    }
    case ExpressionKind::Construct: return "(construct '" + text_of(e->type) + "'" + list(static_cast<const ConstructExpression*>(e)->arguments) + ")";
    case ExpressionKind::Temporary: return "(temporary " + text_of(static_cast<const TemporaryExpression*>(e)->value) + ")";
    case ExpressionKind::WithTemporaries: return "(with " + text_of(static_cast<const WithTemporariesExpression*>(e)->value) + ")";
    case ExpressionKind::Dependent: return "(dependent)";
    case ExpressionKind::State: return "(state " + std::to_string(static_cast<const StateExpression*>(e)->state) + ")";
    case ExpressionKind::RunCleanup: return "(cleanup " + std::to_string(static_cast<const RunCleanupExpression*>(e)->index) + ")";
    case ExpressionKind::ArgumentObject: {
        const auto* a = static_cast<const ArgumentObjectExpression*>(e);
        return "(argument " + text_of(a->where) + " " + text_of(a->make) + ")";
    }
    case ExpressionKind::FramePlace: {
        const auto* p = static_cast<const FramePlaceExpression*>(e);
        if (p->of == FramePlaceExpression::Of::Local) return "(place " + name_of(p->local) + ")";
        return std::string(p->of == FramePlaceExpression::Of::Cleanup ? "(place cleanup " : "(place handler ") + std::to_string(p->index) + ")";
    }
    }
    return "";
}

std::string text_of(const Initializer* i) {
    if (i == nullptr) return "-";
    if (i->kind == Initializer::Kind::Value) return text_of(i->value);
    std::string out = "{";
    for (const Initializer::Element& e : i->elements) {
        if (out.size() > 1) out += ", ";
        out += (e.member != nullptr ? "." + name_of(e.member) : std::to_string(e.index)) + "=" + text_of(e.value);
    }
    return out + "}";
}

std::string text_of(const Statement* s) {
    if (s == nullptr) return "-";
    switch (s->kind) {
    case StatementKind::Error: return "error;";
    case StatementKind::Empty: return ";";
    case StatementKind::Expression: return text_of(static_cast<const ExpressionStatement*>(s)->expression) + ";";
    case StatementKind::Declaration: {
        std::string out;
        for (const Declaration* d : static_cast<const DeclarationStatement*>(s)->declarations) {
            if (!out.empty()) out += " ";
            const auto* v = as<VariableDeclaration>(d);
            out += v != nullptr ? text_of(v->type, *v->name) + (v->initializer != nullptr ? " = " + text_of(v->initializer) : "") : "declare " + name_of(d);
            out += ";";
        }
        return out;
    }
    case StatementKind::Compound: {
        std::string out = "{";
        for (const Statement* one : static_cast<const CompoundStatement*>(s)->statements) out += " " + text_of(one);
        return out + " }";
    }
    case StatementKind::If: {
        const auto* i = static_cast<const IfStatement*>(s);
        return "if " + text_of(i->test) + " " + text_of(i->then) + (i->otherwise != nullptr ? " else " + text_of(i->otherwise) : "");
    }
    case StatementKind::While: return "while " + text_of(static_cast<const WhileStatement*>(s)->test) + " " + text_of(static_cast<const WhileStatement*>(s)->body);
    case StatementKind::DoWhile: return "do " + text_of(static_cast<const WhileStatement*>(s)->body) + " while " + text_of(static_cast<const WhileStatement*>(s)->test) + ";";
    case StatementKind::For: {
        const auto* f = static_cast<const ForStatement*>(s);
        return "for (" + text_of(f->first) + " " + text_of(f->test) + "; " + text_of(f->step) + ") " + text_of(f->body);
    }
    case StatementKind::Switch: return "switch " + text_of(static_cast<const SwitchStatement*>(s)->value) + " " + text_of(static_cast<const SwitchStatement*>(s)->body);
    case StatementKind::Case: return "case " + text_of(static_cast<const CaseStatement*>(s)->value) + ": " + text_of(static_cast<const CaseStatement*>(s)->body);
    case StatementKind::Default: return "default: " + text_of(static_cast<const CaseStatement*>(s)->body);
    case StatementKind::Break: return "break;";
    case StatementKind::Continue: return "continue;";
    case StatementKind::Goto: return "goto " + name_of(static_cast<const GotoStatement*>(s)->label) + ";";
    case StatementKind::Label: return name_of(static_cast<const LabelStatement*>(s)->label) + ": " + text_of(static_cast<const LabelStatement*>(s)->body);
    case StatementKind::Return: {
        const Expression* const value = static_cast<const ReturnStatement*>(s)->value;
        return value != nullptr ? "return " + text_of(value) + ";" : "return;";
    }
    case StatementKind::Assembly: {
        std::string out = "asm {";
        for (const AssemblyLine& l : static_cast<const AssemblyStatement*>(s)->lines) out += (l.label != nullptr ? " " + name_of(l.label) + ":" : "") + " " + l.text + ";";
        return out + " }";
    }
    case StatementKind::TryExcept: {
        const auto* t = static_cast<const TryExceptStatement*>(s);
        return "try " + text_of(t->body) + " except " + text_of(t->filter) + " " + text_of(t->handler);
    }
    case StatementKind::TryFinally: return "try " + text_of(static_cast<const TryFinallyStatement*>(s)->body) + " finally " + text_of(static_cast<const TryFinallyStatement*>(s)->handler);
    case StatementKind::Leave: return "leave;";
    case StatementKind::EndCatch: return "endcatch " + name_of(static_cast<const EndCatchStatement*>(s)->target) + ";";
    case StatementKind::TryCatch: {
        const auto* t = static_cast<const TryCatchStatement*>(s);
        std::string out = "try " + text_of(t->body);
        for (const CatchClause& c : t->clauses) out += " catch " + (c.catches_all ? "..." : text_of(c.variable->type, c.variable->name != nullptr ? std::string_view(*c.variable->name) : "")) + " " + text_of(c.handler);
        return out;
    }
    }
    return "";
}

}  // namespace cb::build::front
