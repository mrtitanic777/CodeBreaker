#include "build/front/literals.hpp"
#include "build/front/parser.hpp"

namespace cb::build::front {
namespace {

struct Strength {
    BinaryOperator op;
    int strength;       // 0: no operator
};
Strength strength(Mark m) {
    switch (m) {
    case Mark::OrOr: return {BinaryOperator::LogicalOr, 1};
    case Mark::AndAnd: return {BinaryOperator::LogicalAnd, 2};
    case Mark::Pipe: return {BinaryOperator::Or, 3};
    case Mark::Caret: return {BinaryOperator::Xor, 4};
    case Mark::Ampersand: return {BinaryOperator::And, 5};
    case Mark::Equal: return {BinaryOperator::Equal, 6};
    case Mark::NotEqual: return {BinaryOperator::NotEqual, 6};
    case Mark::Less: return {BinaryOperator::Less, 7};
    case Mark::Greater: return {BinaryOperator::Greater, 7};
    case Mark::LessEqual: return {BinaryOperator::LessEqual, 7};
    case Mark::GreaterEqual: return {BinaryOperator::GreaterEqual, 7};
    case Mark::ShiftLeft: return {BinaryOperator::ShiftLeft, 8};
    case Mark::ShiftRight: return {BinaryOperator::ShiftRight, 8};
    case Mark::Plus: return {BinaryOperator::Add, 9};
    case Mark::Minus: return {BinaryOperator::Subtract, 9};
    case Mark::Star: return {BinaryOperator::Multiply, 10};
    case Mark::Slash: return {BinaryOperator::Divide, 10};
    case Mark::Percent: return {BinaryOperator::Remainder, 10};
    default: return {BinaryOperator::Add, 0};
    }
}

std::optional<BinaryOperator> assigning(Mark m) {
    switch (m) {
    case Mark::PlusAssign: return BinaryOperator::Add;
    case Mark::MinusAssign: return BinaryOperator::Subtract;
    case Mark::StarAssign: return BinaryOperator::Multiply;
    case Mark::SlashAssign: return BinaryOperator::Divide;
    case Mark::PercentAssign: return BinaryOperator::Remainder;
    case Mark::AmpersandAssign: return BinaryOperator::And;
    case Mark::PipeAssign: return BinaryOperator::Or;
    case Mark::CaretAssign: return BinaryOperator::Xor;
    case Mark::ShiftLeftAssign: return BinaryOperator::ShiftLeft;
    case Mark::ShiftRightAssign: return BinaryOperator::ShiftRight;
    default: return std::nullopt;
    }
}

}  // namespace

Expression* Parser::parse_expression() {
    Expression* e = parse_assignment();
    while (at(Mark::Comma)) {
        const Position position = take().at;
        Expression* const right = parse_assignment();
        Expression* made = cpp_ != nullptr ? cpp_->binary(*this, BinaryOperator::Comma, e, right, position) : nullptr;
        e = made != nullptr ? made : expressions_.binary(BinaryOperator::Comma, e, right, position);
    }
    return e;
}

Expression* Parser::parse_assignment() {
    Expression* const to = parse_conditional();
    if (peek().kind != TokenKind::Mark) return to;
    const std::optional<BinaryOperator> op = assigning(peek().mark);
    if (!op && !at(Mark::Assign)) return to;
    const Position position = take().at;
    Expression* const from = parse_assignment();
    if (cpp_ != nullptr)
        if (Expression* made = cpp_->assign(*this, op, to, from, position)) return made;
    return op ? expressions_.assign_with(*op, to, from, position) : expressions_.assign(to, from, position);
}

Expression* Parser::parse_conditional() {
    Expression* const test = parse_binary(0);
    if (!at(Mark::Question)) return test;
    const Position position = take().at;
    Expression* const then = parse_expression();
    expect(Mark::Colon);
    Expression* const otherwise = unit_.target.is_cpp() ? parse_assignment() : parse_conditional();
    if (cpp_ != nullptr)
        if (Expression* made = cpp_->conditional(*this, test, then, otherwise, position)) return made;
    return expressions_.conditional(test, then, otherwise, position);
}

Expression* Parser::parse_binary(int above) {
    Expression* left = parse_cast();
    while (peek().kind == TokenKind::Mark) {
        if (at(Mark::Based)) {      // s:>o binds stronger than all these
            const Position position = take().at;
            left = expressions_.segment_offset(left, parse_cast(), position);
            continue;
        }
        if (cpp_ != nullptr && (at(Mark::DotStar) || at(Mark::ArrowStar))) {     // so do these
            const bool through_pointer = at(Mark::ArrowStar);
            const Position position = take().at;
            Expression* const pointer = parse_cast();
            left = cpp_->member_of_pointer(*this, left, pointer, through_pointer, position);
            continue;
        }
        const auto [op, s] = strength(peek().mark);
        if (s <= above) break;
        const Position position = take().at;
        Expression* const right = parse_binary(s);
        Expression* const made = cpp_ != nullptr ? cpp_->binary(*this, op, left, right, position) : nullptr;
        left = made != nullptr ? made : expressions_.binary(op, left, right, position);
    }
    return left;
}

bool Parser::at_type_in_parentheses() const { return at(Mark::LeftParenthesis) && is_type_behind(1); }
bool Parser::is_type_behind(std::size_t ahead) const {
    if (!starts_type(ahead)) return false;
    return cpp_ == nullptr || word(ahead) == Word::None || !peek(ahead + 1).is(Mark::LeftParenthesis) || !cpp_->makes_object(*this, ahead + 1);
}

Expression* Parser::parse_cast() {
    if (!at_type_in_parentheses()) return parse_unary();
    const Position position = take().at;
    const QualifiedType to = parse_type_name();
    expect(Mark::RightParenthesis);
    Expression* const operand = parse_cast();
    Expression* e = cpp_ != nullptr ? cpp_->cast(*this, to, operand, position) : nullptr;
    if (e == nullptr) {
        e = expressions_.cast(to, operand, position);
        if (auto* c = as<CastExpression>(e); c != nullptr && c->operand != nullptr && c != operand) c->is_written = true;
    }
    if (e->kind != ExpressionKind::Error && operand->type) Warnings(unit_).of_cast(operand, to, e, position, function_);
    return e;
}

Expression* Parser::parse_unary() {
    const Token t = peek();
    const auto applied = [&](UnaryOperator op, Expression* operand) {
        Expression* const made = cpp_ != nullptr ? cpp_->unary(*this, op, operand, t.at) : nullptr;
        return made != nullptr ? made : expressions_.unary(op, operand, t.at);
    };
    if (t.kind == TokenKind::Mark) {
        // (Microsoft's C takes a cast there without brackets round it)
        const auto place = [&] { return cpp_ != nullptr ? parse_unary() : parse_cast(); };
        switch (t.mark) {
        case Mark::Increment: next(); return applied(UnaryOperator::PreIncrement, place());
        case Mark::Decrement: next(); return applied(UnaryOperator::PreDecrement, place());
        case Mark::Ampersand: next(); return applied(UnaryOperator::AddressOf, parse_cast());
        case Mark::Star: next(); return applied(UnaryOperator::Dereference, parse_cast());
        case Mark::Plus: next(); return applied(UnaryOperator::Plus, parse_cast());
        case Mark::Minus: next(); return applied(UnaryOperator::Minus, parse_cast());
        case Mark::Tilde: next(); return applied(UnaryOperator::Complement, parse_cast());
        case Mark::Not: next(); return applied(UnaryOperator::Not, parse_cast());
        default: break;
        }
    }
    if (accept(Word::Sizeof)) {
        if (at_type_in_parentheses()) {
            next();
            const QualifiedType of = parse_type_name();
            expect(Mark::RightParenthesis);
            return expressions_.size_of(of, t.at);
        }
        // (a function named only here is not needed)
        const bool was = expressions_.set_only_measures(true);
        Expression* const e = parse_unary();
        expressions_.set_only_measures(was);
        return e->kind == ExpressionKind::Error ? e : expressions_.size_of(e->type, t.at);
    }
    return parse_postfix(parse_primary());
}

std::vector<Expression*> Parser::parse_arguments() {
    std::vector<Expression*> out;
    if (accept(Mark::RightParenthesis)) return out;
    do out.push_back(parse_assignment());
    while (accept(Mark::Comma));
    expect(Mark::RightParenthesis);
    return out;
}

Expression* Parser::parse_postfix(Expression* e) {
    for (;;) {
        const Token t = peek();
        if (t.kind != TokenKind::Mark) return e;
        switch (t.mark) {
        case Mark::LeftBracket: {
            next();
            Expression* const i = parse_expression();
            expect(Mark::RightBracket);
            Expression* const made = cpp_ != nullptr ? cpp_->index(*this, e, i, t.at) : nullptr;
            e = made != nullptr ? made : expressions_.index(e, i, t.at);
            break;
        }
        case Mark::LeftParenthesis: {
            next();
            std::vector<Expression*> arguments = parse_arguments();
            Expression* const made = cpp_ != nullptr ? cpp_->call(*this, e, arguments, t.at) : nullptr;
            e = made != nullptr ? made : expressions_.call(e, std::move(arguments), t.at);
            break;
        }
        case Mark::Dot: case Mark::Arrow: {
            next();
            const bool through_pointer = t.mark == Mark::Arrow;
            if (cpp_ != nullptr)
                if (Expression* made = cpp_->member(*this, e, through_pointer)) {
                    e = made;
                    break;
                }
            if (!at_name()) {
                syntax_error();
                return expressions_.error(t.at);
            }
            e = expressions_.member(e, through_pointer, take().text, t.at);
            break;
        }
        case Mark::Increment: case Mark::Decrement: {
            next();
            const UnaryOperator op = t.mark == Mark::Increment ? UnaryOperator::PostIncrement : UnaryOperator::PostDecrement;
            Expression* const made = cpp_ != nullptr ? cpp_->unary(*this, op, e, t.at) : nullptr;
            e = made != nullptr ? made : expressions_.unary(op, e, t.at);
            break;
        }
        default: return e;
        }
    }
}

Expression* Parser::parse_primary() {
    if (cpp_ != nullptr)
        if (Expression* e = cpp_->primary(*this)) return e;
    const Token t = peek();
    switch (t.kind) {
    case TokenKind::Number: {
        next();
        const Number n = read_number(unit_, *t.text, t.at);
        if (n.type == TypeKind::Error) return expressions_.error(t.at);
        const Type* const type = unit_.types.basic(n.type);
        if (n.is_floating()) return expressions_.floating(type, n.floating, t.at);
        return expressions_.integer(type, n.integer, t.at);
    }
    case TokenKind::Character: {
        next();
        const Characters c = read_characters(unit_, *t.text, t.at);
        const TypeKind kind = c.is_wide ? TypeKind::UnsignedShort : unit_.target.is_cpp() && c.bytes.size() == 1 ? TypeKind::Char : TypeKind::Int;
        return expressions_.integer(unit_.types.basic(kind), static_cast<std::uint64_t>(value_of(unit_, c, t.at)), t.at);
    }
    case TokenKind::Text: {
        Characters all;
        while (peek().kind == TokenKind::Text) {
            const Token part = take();
            Characters c = read_characters(unit_, *part.text, part.at);
            if (part.at == t.at && all.bytes.empty()) all.is_wide = c.is_wide;
            else if (c.is_wide != all.is_wide) unit_.diagnostics.error(part.at, 2308, "concatenating mismatched wide strings");
            all.bytes += c.bytes;
        }
        if (texts_.insert(all.bytes).second) numbered();
        return expressions_.text(std::move(all.bytes), all.is_wide, t.at);
    }
    case TokenKind::Mark:
        if (t.mark == Mark::LeftParenthesis) {
            next();
            Expression* const e = parse_expression();
            expect(Mark::RightParenthesis);
            e->in_parentheses = true;
            return e;
        }
        break;
    case TokenKind::Name:
        if (at(Word::SegmentName)) {
            next();
            expect(Mark::LeftParenthesis);
            const Token name = take();
            expect(Mark::RightParenthesis);
            auto* e = make<SegmentNameExpression>(t.at);
            e->segment = unit_.arena.name(name.kind == TokenKind::Text ? read_characters(unit_, *name.text, name.at).bytes : "");
            e->type = unit_.types.basic(TypeKind::Segment);
            unit_.segment(e->segment);
            return e;
        }
        if (at_name()) {
            Declaration* d = find(t.text);
            if (d == nullptr && !unit_.target.is_cpp() && peek(1).is(Mark::LeftParenthesis)) {     // a function nobody declared
                FunctionType type;
                type.result = unit_.types.basic(TypeKind::Int);
                type.has_prototype = false;
                auto* f = make<FunctionDeclaration>(t.at);
                f->name = t.text;
                f->type = unit_.types.function(type);
                f->storage = Storage::Extern;
                f->is_implicit = true;
                f->order = numbered();
                unit_.file_scope->add(f);
                unit_.diagnostics.warning(t.at, 4013, 3, "'" + *t.text + "' undefined; assuming extern returning int");
                d = f;
            }
            if (d == nullptr) {
                next();
                unit_.diagnostics.error(t.at, 2065, "'" + *t.text + "' : undeclared identifier");
                return expressions_.error(t.at);
            }
            if (ValueDeclaration::is(d->kind) || d->kind == DeclarationKind::Enumerator) {
                next();
                Expression* const e = expressions_.reference(d, t.at);
                if (auto* r = as<ReferenceExpression>(e); r != nullptr && d->kind == DeclarationKind::Function) {
                    const auto it = intrinsics_.find(d->name);
                    r->in_place = it != intrinsics_.end() ? it->second : unit_.target.intrinsics;
                }
                return e;
            }
        }
        break;
    default: break;
    }
    syntax_error();
    // (a mark that ends something is left for whom it belongs to)
    if (!at(Mark::Semicolon) && !at(Mark::RightParenthesis) && !at(Mark::RightBrace) && !at(Mark::RightBracket) && !at(Mark::Comma)) next();
    return expressions_.error(t.at);
}

std::int64_t Parser::parse_constant() {
    const Position position = peek().at;
    const Expression* const e = parse_conditional();
    if (e->kind == ExpressionKind::Error) return 1;
    if (const auto v = expressions_.constant(e)) return *v;
    unit_.diagnostics.error(position, 2057, "expected constant expression");
    return 1;
}

}  // namespace cb::build::front
