// Going through the trees of expressions (see tree_walk.hpp).
#include "build/front/cplusplus/tree_walk.hpp"

namespace cb::build::front::cplusplus {

void for_each_part(Expression& e, const std::function<void(Expression*&)>& visit) {
    const auto one = [&](Expression*& part) {
        if (part != nullptr) visit(part);
    };
    const auto all = [&](std::vector<Expression*>& parts) {
        for (Expression*& part : parts) one(part);
    };
    switch (e.kind) {
    case ExpressionKind::Error:
    case ExpressionKind::Integer:
    case ExpressionKind::Floating:
    case ExpressionKind::Text:
    case ExpressionKind::Reference:
    case ExpressionKind::SegmentName:
    case ExpressionKind::This:
    case ExpressionKind::PointerToMember:
    case ExpressionKind::State:
    case ExpressionKind::RunCleanup:
    case ExpressionKind::FramePlace:
    case ExpressionKind::SizeOf: // (never worked out)
        return;
    case ExpressionKind::Overloaded: return one(static_cast<OverloadedExpression&>(e).object);
    case ExpressionKind::Member: return one(static_cast<MemberExpression&>(e).object);
    case ExpressionKind::Unary: return one(static_cast<UnaryExpression&>(e).operand);
    case ExpressionKind::Binary:
        one(static_cast<BinaryExpression&>(e).left);
        return one(static_cast<BinaryExpression&>(e).right);
    case ExpressionKind::Assign:
        one(static_cast<AssignExpression&>(e).value);
        return one(static_cast<AssignExpression&>(e).to);
    case ExpressionKind::Conditional:
        one(static_cast<ConditionalExpression&>(e).test);
        one(static_cast<ConditionalExpression&>(e).then);
        return one(static_cast<ConditionalExpression&>(e).otherwise);
    case ExpressionKind::Call:
        all(static_cast<CallExpression&>(e).arguments);
        return one(static_cast<CallExpression&>(e).function);
    case ExpressionKind::Cast: return one(static_cast<CastExpression&>(e).operand);
    case ExpressionKind::SegmentOffset:
        one(static_cast<SegmentOffsetExpression&>(e).segment);
        return one(static_cast<SegmentOffsetExpression&>(e).offset);
    case ExpressionKind::MemberOfPointer:
        one(static_cast<MemberOfPointerExpression&>(e).object);
        return one(static_cast<MemberOfPointerExpression&>(e).pointer);
    case ExpressionKind::New:
        one(static_cast<NewExpression&>(e).count);
        all(static_cast<NewExpression&>(e).placement);
        return one(static_cast<NewExpression&>(e).value);
    case ExpressionKind::Delete: return one(static_cast<DeleteExpression&>(e).pointer);
    case ExpressionKind::Throw: return one(static_cast<ThrowExpression&>(e).value);
    case ExpressionKind::TypeId: return one(static_cast<TypeIdExpression&>(e).expression);
    case ExpressionKind::Construct: return all(static_cast<ConstructExpression&>(e).arguments);
    case ExpressionKind::Temporary: return one(static_cast<TemporaryExpression&>(e).value);
    case ExpressionKind::WithTemporaries: return one(static_cast<WithTemporariesExpression&>(e).value);
    case ExpressionKind::ArgumentObject:
        one(static_cast<ArgumentObjectExpression&>(e).where);
        return one(static_cast<ArgumentObjectExpression&>(e).make);
    case ExpressionKind::Dependent:
        one(static_cast<DependentExpression&>(e).object);
        return all(static_cast<DependentExpression&>(e).parts);
    }
}

Expression* node_again(Arena& arena, const Expression* e) {
    const auto again = [&]<class T>(const T* node) -> Expression* { return arena.make<T>(*node); };
    switch (e->kind) {
    case ExpressionKind::Error: return again(e);
    case ExpressionKind::Integer: return again(static_cast<const IntegerExpression*>(e));
    case ExpressionKind::Floating: return again(static_cast<const FloatingExpression*>(e));
    case ExpressionKind::Text: return again(static_cast<const TextExpression*>(e));
    case ExpressionKind::Reference: return again(static_cast<const ReferenceExpression*>(e));
    case ExpressionKind::Overloaded: return again(static_cast<const OverloadedExpression*>(e));
    case ExpressionKind::Member: return again(static_cast<const MemberExpression*>(e));
    case ExpressionKind::Unary: return again(static_cast<const UnaryExpression*>(e));
    case ExpressionKind::Binary: return again(static_cast<const BinaryExpression*>(e));
    case ExpressionKind::Assign: return again(static_cast<const AssignExpression*>(e));
    case ExpressionKind::Conditional: return again(static_cast<const ConditionalExpression*>(e));
    case ExpressionKind::Call: return again(static_cast<const CallExpression*>(e));
    case ExpressionKind::Cast: return again(static_cast<const CastExpression*>(e));
    case ExpressionKind::SizeOf: return again(static_cast<const SizeOfExpression*>(e));
    case ExpressionKind::SegmentOffset: return again(static_cast<const SegmentOffsetExpression*>(e));
    case ExpressionKind::SegmentName: return again(static_cast<const SegmentNameExpression*>(e));
    case ExpressionKind::This: return again(static_cast<const ThisExpression*>(e));
    case ExpressionKind::PointerToMember: return again(static_cast<const PointerToMemberExpression*>(e));
    case ExpressionKind::MemberOfPointer: return again(static_cast<const MemberOfPointerExpression*>(e));
    case ExpressionKind::New: return again(static_cast<const NewExpression*>(e));
    case ExpressionKind::Delete: return again(static_cast<const DeleteExpression*>(e));
    case ExpressionKind::Throw: return again(static_cast<const ThrowExpression*>(e));
    case ExpressionKind::TypeId: return again(static_cast<const TypeIdExpression*>(e));
    case ExpressionKind::Construct: return again(static_cast<const ConstructExpression*>(e));
    case ExpressionKind::Temporary: return again(static_cast<const TemporaryExpression*>(e));
    case ExpressionKind::WithTemporaries: return again(static_cast<const WithTemporariesExpression*>(e));
    case ExpressionKind::Dependent: return again(static_cast<const DependentExpression*>(e));
    case ExpressionKind::State: return again(static_cast<const StateExpression*>(e));
    case ExpressionKind::RunCleanup: return again(static_cast<const RunCleanupExpression*>(e));
    case ExpressionKind::FramePlace: return again(static_cast<const FramePlaceExpression*>(e));
    case ExpressionKind::ArgumentObject: return again(static_cast<const ArgumentObjectExpression*>(e));
    }
    return nullptr;
}

Expression* copy_of(Arena& arena, const Expression* e) {
    if (e == nullptr) return nullptr;
    // (its temporaries belong to the expression the copy is in)
    if (const auto* const with = as<WithTemporariesExpression>(e)) return copy_of(arena, with->value);
    Expression* const made = node_again(arena, e);
    for_each_part(*made, [&](Expression*& part) { part = copy_of(arena, part); });
    return made;
}

} // namespace cb::build::front::cplusplus
