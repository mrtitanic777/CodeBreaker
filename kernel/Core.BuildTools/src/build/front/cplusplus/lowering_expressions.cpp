// The expressions of C++ made C's (see lowering.hpp).
#include <algorithm>
#include <stdexcept>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/lowering.hpp"
#include "build/front/cplusplus/tree_walk.hpp"

namespace cb::build::front::cplusplus {

namespace {

constexpr std::uint32_t kHugeHead = 6; // so many bytes stand before huge things that have a destructor

bool is_object(const Expression* e) {
    return e->type->is_class() && !e->is_lvalue;
}

// What `=`, ++ and -- leave can be used as a place in C++ but not in C.
bool changes_its_place(const Expression* e) {
    if (e->kind == ExpressionKind::Assign) return true;
    const auto* const u = as<UnaryExpression>(e);
    return u != nullptr && (u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PreDecrement);
}
// Whether the place it names is a bit field.
bool ends_in_bit_field(const Expression* e) {
    for (;;) {
        if (is_bit_field(e)) return true;
        if (const auto* const c = as<ConditionalExpression>(e))
            return ends_in_bit_field(c->then) || ends_in_bit_field(c->otherwise);
        const auto* const b = as<BinaryExpression>(e);
        const auto* const c = as<CastExpression>(e);
        if (b != nullptr && b->op == BinaryOperator::Comma)
            e = b->right;
        else if (c != nullptr && c->cast == CastKind::Qualifiers)
            e = c->operand;
        else
            return false;
    }
}
Expression*& changed_by(Expression* e) {
    if (auto* const a = as<AssignExpression>(e)) return a->to;
    return static_cast<UnaryExpression*>(e)->operand;
}

} // namespace

// ---- places

Expression* Lowering::place(Expression* e) {
    c_.at_ = e->at;
    // (bytes read from a place are still there: no new object)
    if (auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue && is_object(e))
        return place(c->operand);
    if (is_object(e)) return as_temporary(e);
    switch (e->kind) {
    case ExpressionKind::Reference: {
        auto* const r = static_cast<ReferenceExpression*>(e);
        if (auto* const f = as<FunctionDeclaration>(r->declaration)) {
            need(*f);
            return c_.name(f);
        }
        auto* const v = as<VariableDeclaration>(r->declaration);
        if (v == nullptr) return e;
        need(*v);
        Expression* const it = c_.name(v);
        return as<ReferenceType>(v->type.type) != nullptr ? c_.at(c_.load(it)) : it;
    }
    case ExpressionKind::Member: {
        auto* const m = static_cast<MemberExpression*>(e);
        auto* const f = as<FieldDeclaration>(m->member);
        if (f == nullptr) return e;
        Expression* object = m->through_pointer ? c_.at(value(m->object)) : place(m->object);
        // (a pointer that is worked out with a comma or a choice stays one)
        if (object->kind == ExpressionKind::Unary) {
            auto* const u = static_cast<UnaryExpression*>(object);
            if (u->op == UnaryOperator::Dereference) u->type.qualifiers.based = m->object->type.qualifiers.based;
        }
        Expression* const it = c_.member(object, f);
        it->type.qualifiers.is_volatile |= object->type.qualifiers.is_volatile;
        return as<ReferenceType>(f->type.type) != nullptr ? c_.at(c_.load(it)) : it;
    }
    case ExpressionKind::Unary: {
        auto* const u = static_cast<UnaryExpression*>(e);
        if (u->op == UnaryOperator::Dereference) {
            u->operand = value(u->operand);
            u->type = u->type->is_function() ? u->type : c_.type(u->type);
            return u;
        }
        break;
    }
    case ExpressionKind::Cast: {
        auto* const c = static_cast<CastExpression*>(e);
        switch (c->cast) {
        case CastKind::DerivedToBase: return c_.at(to_base(c_.address(place(c->operand)), c->path, false));
        case CastKind::BaseToDerived:
            return c_.at(from_base(c_.address(place(c->operand)), c->path, false, c_.pointer_to(c->type)));
        case CastKind::Dynamic: return dynamic_cast_of(c);
        case CastKind::UserDefined: return place(c->operand);
        case CastKind::LvalueToValue: return place(c->operand);
        default: // (the same place as another type)
            if (Expression* const it = place(c->operand); is_bit_field(it))
                return it;
            else
                c->operand = it;
            return c_.at(c_.pointer(c_.address(c->operand), c_.pointer_to(c_.type(c->type))));
        }
    }
    case ExpressionKind::Conditional: {
        auto* const c = static_cast<ConditionalExpression*>(e);
        Expression* const t = test(c->test);
        ++conditional_;
        Expression* const a = c_.address(place(c->then));
        Expression* const b = c_.address(place(c->otherwise));
        --conditional_;
        return c_.at(c_.choose(t, a, c_.pointer(b, a->type.type), a->type.type));
    }
    case ExpressionKind::Binary: {
        auto* const b = static_cast<BinaryExpression*>(e);
        if (b->op != BinaryOperator::Comma) break;
        Expression* const first = effect(b->left);
        return c_.behind(first, place(b->right));
    }
    case ExpressionKind::Call: return c_.at(called(static_cast<CallExpression*>(e), nullptr));
    case ExpressionKind::MemberOfPointer: {
        auto* const m = static_cast<MemberOfPointerExpression*>(e);
        const auto& type = *static_cast<const MemberPointerType*>(m->pointer->type.type);
        Expression* first = nullptr;
        const Again self = c_.once(m->through_pointer ? value(m->object) : c_.address(place(m->object)), first);
        const std::vector<Again> words = words_of_value(m->pointer, type, first);
        QualifiedType t = c_.type(type.to);
        t.qualifiers.distance = m->type.qualifiers.distance;
        Expression* const at = c_.pointer(place_of_member(self, type, words), c_.pointer_to(t));
        Expression* const it = c_.at(c_.comma(first, at));
        return as<ReferenceType>(type.to.type) != nullptr ? c_.at(c_.load(it)) : it;
    }
    case ExpressionKind::Temporary: return temporary_place(static_cast<TemporaryExpression*>(e));
    case ExpressionKind::WithTemporaries: return whole(e, As::Place);
    case ExpressionKind::TypeId: return type_id(static_cast<TypeIdExpression*>(e));
    case ExpressionKind::Text: return e;
    default: break;
    }
    if (changes_its_place(e)) {
        Expression*& to = changed_by(e);
        Expression* first = nullptr;
        // (of a bit field the object is what has an address)
        Expression* const it = place(to);
        FieldDeclaration* const field =
            is_bit_field(it) ? static_cast<FieldDeclaration*>(static_cast<MemberExpression*>(it)->member) : nullptr;
        const Again where =
            c_.once(c_.address(field != nullptr ? static_cast<MemberExpression*>(it)->object : it), first);
        const Again there = [this, where, field, type = it->type] {
            if (field == nullptr) return c_.at(where());
            Expression* const again = c_.member(c_.at(where()), field);
            again->type = type;
            return again;
        };
        to = there();
        // (`to` is a place of C now)
        if (auto* const a = as<AssignExpression>(e)) {
            a->value = a->type->is_class() || !a->has_operator ? value(a->value) : value(a->value);
            a->type = to->type.type;
            a->is_lvalue = false;
        }
        e->is_lvalue = false;
        return c_.behind(c_.comma(first, e), there());
    }
    throw std::logic_error("a place of another kind");
}

// ---- values

Expression* Lowering::as_temporary(Expression* e) {
    auto* const t = unit_.arena.make<TemporaryExpression>();
    t->at = e->at;
    t->value = e;
    t->type = e->type;
    t->is_lvalue = true;
    const ClassDeclaration* const c = class_of(e->type);
    t->destructor = c != nullptr ? destructor_of(*c) : nullptr;
    return temporary_place(t);
}

Expression* Lowering::temporary_place(TemporaryExpression* e) {
    const QualifiedType type = c_.type(e->type.type);
    VariableDeclaration* v = nullptr;
    if (e->kept_by != nullptr) {
        const auto known = kept_.find(e->kept_by);
        if (known != kept_.end()) v = known->second;
    }
    const bool is_kept = v != nullptr;
    if (v == nullptr) v = c_.temporary(type);
    const Again where = [this, v] { return c_.address(c_.name(v)); };
    Expression* made = put(where, e->type.type, e->value);
    if (!is_kept && has_destructor(e->type) && full_ != nullptr) {
        unwound(e->type);
        VariableDeclaration* flag = nullptr;
        if (conditional_ > 0 || now_.guards_state) {
            flag = c_.temporary(c_.word());
            full_->before = c_.comma(full_->before, c_.assign(c_.name(flag), c_.number(0)));
            made = c_.comma(made, c_.assign(c_.name(flag), c_.number(1)));
            if (now_.guards_state) now_.guards.push_back({flag, destroy(where, e->type.type)});
        }
        full_->made.push_back({where, e->type.type, flag});
    }
    return c_.at(c_.comma(made, where()));
}

template <class Make> Expression* Lowering::with_temporaries(Expression*, const Make& make) {
    Full here;
    Full* const outer = std::exchange(full_, &here);
    const int conditional = std::exchange(conditional_, 0);
    Expression* e = make();
    full_ = outer;
    conditional_ = conditional;
    e = c_.comma(here.before, e);
    if (here.made.empty()) return e;
    Expression* ends = nullptr;
    for (auto m = here.made.rbegin(); m != here.made.rend(); ++m) {
        Expression* gone = destroy(m->place, m->type);
        if (m->flag != nullptr)
            gone = c_.when(c_.load(c_.name(m->flag)), c_.comma(c_.assign(c_.name(m->flag), c_.number(0)), gone));
        ends = c_.comma(ends, gone);
    }
    if (e == nullptr) return ends;
    if (e->type->is_void() || e->kind == ExpressionKind::Assign) return c_.comma(e, ends);
    VariableDeclaration* const kept = c_.temporary(e->type.type);
    return c_.comma(c_.comma(c_.assign(c_.name(kept), e), ends), c_.load(c_.name(kept)));
}

// Whether something in it is made that has to go again.
bool Lowering::makes_objects(const Expression* e) {
    bool found = false;
    const std::function<void(Expression*&)> look = [&](Expression*& part) {
        found |= part->kind == ExpressionKind::Temporary || part->kind == ExpressionKind::Construct ||
                 (part->type && part->type->is_class() && part->kind == ExpressionKind::Call);
        if (!found) for_each_part(*part, look);
    };
    auto* all = const_cast<Expression*>(e);
    look(all);
    return found;
}

Expression* Lowering::whole(Expression* e, As as) {
    if (auto* const w = front::as<WithTemporariesExpression>(e)) e = w->value;
    c_.at_ = e->at;
    switch (as) {
    case As::Effect: return with_temporaries(e, [&] { return effect(e); });
    case As::Test: return with_temporaries(e, [&] { return test(e); });
    case As::Place: return c_.at(with_temporaries(e, [&] { return c_.address(place(e)); }));
    case As::Value: break;
    }
    // (what is only read from a place stays there)
    if (const auto* const c = front::as<CastExpression>(e);
        c != nullptr && c->cast == CastKind::LvalueToValue && e->type->is_class() && !makes_objects(e))
        return value(e);
    if (c_.type(e->type)->is_class()) {
        // (a value of several words is in a variable, or is put into one that lives on)
        VariableDeclaration* const v = c_.temporary(e->type.type);
        const Again where = [this, v] { return c_.address(c_.name(v)); };
        Expression* const made = whole_put(where, e->type.type, e);
        return c_.load(c_.at(c_.comma(made, where())));
    }
    return with_temporaries(e, [&] { return value(e); });
}

Expression* Lowering::whole_put(const Again& where, QualifiedType type, Expression* e) {
    if (auto* const w = as<WithTemporariesExpression>(e)) e = w->value;
    c_.at_ = e->at;
    return with_temporaries(e, [&] {
        Expression* const made = put(where, type, e);
        // (a record that is put somewhere is no value)
        return made != nullptr && made->type->is_class() ? c_.comma(made, c_.nothing()) : made;
    });
}

// A base: its constructor makes no virtual bases of its own.
Expression* Lowering::put_base(const Again& where, const Type* type, Expression* e) {
    auto* const c = as<ConstructExpression>(e);
    if (c == nullptr) return whole_put(where, type, e);
    return with_temporaries(e, [&] { return construct(where, type, c, true); });
}

Expression* Lowering::test(Expression* e) {
    if (e->type->kind == TypeKind::MemberPointer) return is_no_null(e);
    return value(e);
}

Expression* Lowering::effect(Expression* e) {
    c_.at_ = e->at;
    switch (e->kind) {
    case ExpressionKind::Cast: {
        auto* const c = static_cast<CastExpression*>(e);
        const bool reads = c->cast == CastKind::LvalueToValue && c->operand->type.qualifiers.is_volatile;
        if (reads && !e->type->is_class()) return value(e);
        if (c->cast == CastKind::Dynamic) return value(e);
        return effect(c->operand);
    }
    case ExpressionKind::Integer:
    case ExpressionKind::Reference: return nullptr;
    case ExpressionKind::Assign: return assigned(static_cast<AssignExpression*>(e), false);
    case ExpressionKind::Binary: {
        auto* const b = static_cast<BinaryExpression*>(e);
        if (b->op == BinaryOperator::Comma) {
            Expression* const first = effect(b->left);
            return c_.comma(first, effect(b->right));
        }
        if (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr) break;
        if (b->type->is_class()) break;
        Expression* const first = effect(b->left);
        return c_.comma(first, effect(b->right));
    }
    case ExpressionKind::Conditional: {
        auto* const c = static_cast<ConditionalExpression*>(e);
        Expression* const t = test(c->test);
        ++conditional_;
        Expression* const a = effect(c->then);
        Expression* const b = effect(c->otherwise);
        --conditional_;
        if (a == nullptr && b == nullptr) return t;
        return c_.choose(t, a != nullptr ? a : c_.nothing(), b != nullptr ? b : c_.nothing(), c_.basic(TypeKind::Void));
    }
    case ExpressionKind::Unary: {
        auto* const u = static_cast<UnaryExpression*>(e);
        if (u->op >= UnaryOperator::PreIncrement) {
            u->operand = place(u->operand);
            u->type = u->operand->type.type;
            u->is_lvalue = false;
            return u;
        }
        return effect(u->operand);
    }
    case ExpressionKind::Member: return effect(static_cast<MemberExpression*>(e)->object);
    case ExpressionKind::WithTemporaries: return whole(e, As::Effect);
    case ExpressionKind::Call: {
        auto* const c = static_cast<CallExpression*>(e);
        if (is_object(e) || (!e->is_lvalue && c_.type(e->type)->is_class())) return c_.address(as_temporary(e));
        return called(c, nullptr);
    }
    case ExpressionKind::Temporary: return c_.address(temporary_place(static_cast<TemporaryExpression*>(e)));
    case ExpressionKind::Construct: return c_.address(as_temporary(e));
    default: break;
    }
    return value(e);
}

Expression* Lowering::value(Expression* e) {
    c_.at_ = e->at;
    if (is_object(e) || (e->type->kind == TypeKind::MemberPointer && e->is_lvalue)) return c_.load(place(e));
    const auto plain = [&] {
        e->type = c_.type(e->type.type);
        return e;
    };
    switch (e->kind) {
    case ExpressionKind::Integer:
    case ExpressionKind::Floating:
    case ExpressionKind::Text:
    case ExpressionKind::SegmentName: return plain();
    case ExpressionKind::This: return c_.pointer(c_.load(c_.name(now_.self)), e->type.type);
    case ExpressionKind::Reference:
    case ExpressionKind::Member:
    case ExpressionKind::Temporary: return place(e);
    case ExpressionKind::Unary: {
        auto* const u = static_cast<UnaryExpression*>(e);
        switch (u->op) {
        case UnaryOperator::AddressOf: return c_.pointer(c_.address(place(u->operand)), e->type.type);
        case UnaryOperator::Dereference: return place(e);
        case UnaryOperator::Not: u->operand = test(u->operand); return plain();
        case UnaryOperator::Plus:
        case UnaryOperator::Minus:
        case UnaryOperator::Complement: u->operand = value(u->operand); return plain();
        default: break;
        }
        u->operand = place(u->operand);
        u->is_lvalue = false;
        return plain();
    }
    case ExpressionKind::Binary: {
        auto* const b = static_cast<BinaryExpression*>(e);
        if (b->op == BinaryOperator::Comma) {
            Expression* const first = effect(b->left);
            Expression* const second = value(b->right);
            return c_.comma(first, second);
        }
        const bool jumps = b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr;
        if (jumps) {
            b->left = test(b->left);
            ++conditional_;
            b->right = test(b->right);
            --conditional_;
            return plain();
        }
        if (b->left->type->kind == TypeKind::MemberPointer) return same_member_pointers(b);
        b->left = value(b->left);
        b->right = value(b->right);
        return plain();
    }
    case ExpressionKind::Assign: return assigned(static_cast<AssignExpression*>(e), true);
    case ExpressionKind::Conditional: {
        auto* const c = static_cast<ConditionalExpression*>(e);
        if (c_.type(e->type)->is_class()) return c_.load(as_temporary(e));
        const bool gives = !e->type->is_void();
        c->test = test(c->test);
        ++conditional_;
        // (a throw gives no value: any will do)
        const auto side = [&](Expression* one) {
            if (gives && one->type->is_void())
                return c_.comma(effect(one), c_.pointer(c_.number(0), c_.type(e->type).type));
            Expression* const made = gives ? value(one) : effect(one);
            return made != nullptr ? made : c_.nothing();
        };
        c->then = side(c->then);
        c->otherwise = side(c->otherwise);
        --conditional_;
        return plain();
    }
    case ExpressionKind::Call:
        // (a pointer to a member can be a record)
        if (c_.type(e->type)->is_class()) return c_.load(as_temporary(e));
        return called(static_cast<CallExpression*>(e), nullptr);
    case ExpressionKind::Cast: {
        auto* const c = static_cast<CastExpression*>(e);
        const Type* const to = e->type.type;
        switch (c->cast) {
        case CastKind::LvalueToValue: {
            // (what was just assigned is the value itself)
            if (changes_its_place(c->operand) && !c_.type(c->type)->is_class()) return value(c->operand);
            // (one of two bit fields, which have no address)
            if (auto* const choice = as<ConditionalExpression>(c->operand);
                choice != nullptr && (ends_in_bit_field(choice->then) || ends_in_bit_field(choice->otherwise))) {
                choice->test = test(choice->test);
                ++conditional_;
                for (Expression** const side : {&choice->then, &choice->otherwise}) {
                    auto* const read = static_cast<CastExpression*>(node_again(unit_.arena, c));
                    read->operand = *side;
                    *side = value(read);
                }
                --conditional_;
                choice->type = c_.type(c->type.type);
                choice->is_lvalue = false;
                return choice;
            }
            c->operand = place(c->operand);
            return plain();
        }
        case CastKind::ArrayToPointer:
        case CastKind::FunctionToPointer: {
            c->operand = place(c->operand);
            // (an array behind a comma or a choice)
            if (auto* const u = as<UnaryExpression>(c->operand);
                u != nullptr && u->op == UnaryOperator::Dereference && c->cast == CastKind::ArrayToPointer)
                return c_.pointer(u->operand, to);
            return e;
        }
        case CastKind::ToVoid: {
            Expression* const done = effect(c->operand);
            return done != nullptr ? done : c_.nothing();
        }
        case CastKind::DerivedToBase: return to_base(value(c->operand), c->path, true);
        case CastKind::BaseToDerived: return from_base(value(c->operand), c->path, true, to);
        case CastKind::MemberPointer: return member_pointer_cast(c);
        case CastKind::NullPointer:
            if (const auto* const m = as<MemberPointerType>(to)) return of_words(null_words(*m), e->type);
            break;
        case CastKind::ToBoolean: {
            Expression* const t = test(c->operand);
            return c_.binary(BinaryOperator::NotEqual, t,
                             t->type->is_pointer() ? c_.pointer(c_.number(0), t->type.type)
                                                   : c_.number(0, t->type->is_integer() ? t->type.type : nullptr));
        }
        case CastKind::UserDefined: return value(c->operand);
        case CastKind::Dynamic: return dynamic_cast_of(c);
        case CastKind::Reinterpret: {
            Expression* const of = value(c->operand);
            const Type* const type = c_.type(to).type;
            if (of->type->is_class() || type->is_class())
                return c_.load(
                    c_.at(c_.pointer(c_.address(static_cast<CastExpression*>(of)->operand), c_.pointer_to(type))));
            return c_.pointer(of, type);
        }
        default: break;
        }
        c->operand = value(c->operand);
        return plain();
    }
    case ExpressionKind::SegmentOffset: {
        auto* const s = static_cast<SegmentOffsetExpression*>(e);
        s->segment = value(s->segment);
        s->offset = value(s->offset);
        return plain();
    }
    case ExpressionKind::PointerToMember: return member_pointer(static_cast<PointerToMemberExpression*>(e));
    case ExpressionKind::MemberOfPointer: return place(e);
    case ExpressionKind::New: return made_new(static_cast<NewExpression*>(e));
    case ExpressionKind::Delete: return deleted(static_cast<DeleteExpression*>(e));
    case ExpressionKind::Throw: return thrown(static_cast<ThrowExpression*>(e));
    case ExpressionKind::TypeId: return place(e);
    case ExpressionKind::WithTemporaries: return whole(e, As::Value);
    default: break;
    }
    throw std::logic_error("an expression of another kind");
}

Expression* Lowering::assigned(AssignExpression* e, bool is_used) {
    if (is_used && c_.type(e->type)->is_class()) return c_.load(place(e));
    e->to = place(e->to);
    // (a member that is an array or an object, copied by a function nobody wrote)
    if (e->type->kind == TypeKind::Array) {
        const Again to = [this, to = e->to] { return c_.address(to); };
        return copied(to, e->type, place(e->value));
    }
    e->value = value(e->value);
    if (e->to->type->is_pointer() && e->value->type->is_pointer() && !e->has_operator)
        e->value = c_.pointer(e->value, e->to->type.type);
    e->type = e->to->type.type;
    e->is_lvalue = false;
    return e;
}

// ---- objects where they are wanted

Expression* Lowering::put(const Again& where, QualifiedType type, Expression* e) {
    c_.at_ = e->at;
    const QualifiedType as_c = c_.type(type);
    if (as_c->kind != TypeKind::Array && !as_c->is_class()) return c_.assign(c_.at(where()), value(e));
    switch (e->kind) {
    case ExpressionKind::Construct: return construct(where, type, static_cast<ConstructExpression*>(e));
    case ExpressionKind::Call:
        if (e->is_lvalue) break;
        return called(static_cast<CallExpression*>(e), &where);
    case ExpressionKind::Conditional: {
        if (e->is_lvalue) break;
        auto* const c = static_cast<ConditionalExpression*>(e);
        Expression* const t = test(c->test);
        ++conditional_;
        const auto side = [&](Expression* one) {
            Expression* const made = one->type->is_void() ? effect(one) : put(where, type, one);
            return made != nullptr ? made : c_.nothing();
        };
        Expression* const a = side(c->then);
        Expression* const b = side(c->otherwise);
        --conditional_;
        return c_.choose(t, a, b, c_.basic(TypeKind::Void));
    }
    case ExpressionKind::Binary:
        if (e->is_lvalue) break;
        if (auto* const b = static_cast<BinaryExpression*>(e); b->op == BinaryOperator::Comma) {
            Expression* const first = effect(b->left);
            return c_.comma(first, put(where, type, b->right));
        }
        break;
    case ExpressionKind::WithTemporaries: return whole_put(where, type, e);
    case ExpressionKind::Throw: return thrown(static_cast<ThrowExpression*>(e));
    case ExpressionKind::Cast: {
        if (e->is_lvalue) break;
        auto* const c = static_cast<CastExpression*>(e);
        if (c->cast == CastKind::UserDefined || (c->cast == CastKind::Qualifiers && !c->operand->is_lvalue))
            return put(where, type, c->operand);
        if (c->cast == CastKind::LvalueToValue) return copied(where, as_c.type, place(c->operand));
        break;
    }
    default: break;
    }
    return e->is_lvalue ? copied(where, as_c.type, place(e)) : c_.assign(c_.at(where()), value(e));
}

// ---- calls

namespace {

// The function a call names, if it names one.
FunctionDeclaration* named_by(const CallExpression& e) {
    if (const auto* const m = as<MemberExpression>(e.function)) return as<FunctionDeclaration>(m->member);
    if (const auto* const r = as<ReferenceExpression>(e.function)) return as<FunctionDeclaration>(r->declaration);
    return nullptr;
}

} // namespace

// An inline function whose result is an object to unwind, or one that takes a constructor to copy and is passed on as
// an argument, stays in the object file, whether a call of it is left or not (measured with 2.0 and 4.0).
void Lowering::keep_what_makes(const CallExpression& e, bool is_argument) {
    const ClassDeclaration* const c = class_of(e.type);
    FunctionDeclaration* const f = c != nullptr && !unit_.target.is_16() ? named_by(e) : nullptr;
    if (f == nullptr) return;
    const FunctionDeclaration* const copies = is_argument ? copy_constructor_of(*c) : nullptr;
    if ((unit_.target.exceptions && has_destructor(e.type)) || (copies != nullptr && !is_trivial(*copies)))
        f->stays = true;
}

Expression* Lowering::argument(Expression* e) {
    if (e->is_lvalue || e->type->is_function()) return c_.address(place(e)); // (for a reference)
    if (!e->type->is_class()) return value(e);
    // An object of the function that is called, which destroys it.
    if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue)
        return value(e);
    unwound(e->type);
    if (const auto* const call = as<CallExpression>(e)) keep_what_makes(*call, true);
    if (is_more_than_bytes(*class_of(e->type))) return argument_object(e);
    // (made in a variable, its bytes then passed)
    VariableDeclaration* const v = c_.temporary(e->type.type);
    const Again where = [this, v] { return c_.address(c_.name(v)); };
    Expression* const made = put(where, e->type.type, e);
    return c_.load(c_.at(c_.comma(made, where())));
}

// An object that may know its own address is made where the function called finds it.
ArgumentObjectExpression* Lowering::argument_object(Expression* e) {
    QualifiedType object = e->type.type;
    if (unit_.target.stack_is_elsewhere || unit_.target.loads_ds) object.qualifiers.distance = Distance::Far;
    QualifiedType pointer = c_.pointer_to(object);
    pointer.qualifiers.is_volatile = true; // (nobody sees it being given its value)
    VariableDeclaration* const v = c_.temporary(pointer);
    v->has_address_taken = true;
    auto* const made = unit_.arena.make<ArgumentObjectExpression>();
    made->type = e->type.type;
    made->at = e->at;
    made->where = c_.name(v);
    made->make = put([this, v] { return c_.load(c_.name(v)); }, e->type.type, e);
    return made;
}

// All arguments of a call when one of them is an object to destroy and another may throw. They are worked out from the
// last one to the first, and a flag says of each object whether it is there and not the called function's yet.
// `handed_over`: what has to be done when all of them are there.
std::vector<Expression*> Lowering::guarded_arguments(const std::vector<Expression*>& given, Expression*& handed_over) {
    std::vector<Expression*> out(given.size());
    for (std::size_t i = given.size(); i-- > 0;) {
        if (!is_object_argument(given[i])) {
            out[i] = argument(given[i]);
            continue;
        }
        unwound(given[i]->type);
        if (const auto* const call = as<CallExpression>(given[i])) keep_what_makes(*call, true);
        ArgumentObjectExpression* const object = argument_object(given[i]);
        VariableDeclaration* const flag = c_.temporary(c_.word());
        if (full_ != nullptr) full_->before = c_.comma(full_->before, c_.assign(c_.name(flag), c_.number(0)));
        object->make = c_.comma(object->make, c_.assign(c_.name(flag), c_.number(1)));
        auto* const start =
            static_cast<ValueDeclaration*>(static_cast<ReferenceExpression*>(object->where)->declaration);
        const Again where = [this, start] { return c_.load(c_.name(start)); };
        now_.guards.push_back({flag, destroy(where, given[i]->type.type)});
        handed_over = c_.comma(handed_over, c_.assign(c_.name(flag), c_.number(0)));
        out[i] = object;
    }
    return out;
}

// What is done when all arguments of a call are worked out: it hangs on the one whose turn comes last. That is the
// first one, or, with registers, the first one in a register.
void Lowering::add_behind(std::vector<Expression*>& arguments, const Header& h, Expression* last) {
    auto at = arguments.begin();
    const Convention how = h.type->convention == Convention::Default ? unit_.target.convention : h.type->convention;
    if (how == Convention::Fastcall && !h.type->variadic) {
        const auto in_register = std::ranges::find_if(arguments, [&](const Expression* a) {
            return a->type->is_scalar() && !a->type->is_floating() && unit_.types.size_of(a->type) <= 4;
        });
        if (in_register != arguments.end()) at = in_register;
    }
    if (auto* const object = as<ArgumentObjectExpression>(*at)) {
        object->make = c_.comma(object->make, last);
        return;
    }
    Expression* first = nullptr;
    const Again value = c_.once(*at, first);
    *at = c_.comma(first, c_.comma(last, value()));
}

Expression* Lowering::called(CallExpression* e, const Again* where) {
    keep_what_makes(*e, false);
    const bool is_guarded = now_.guards_state && are_arguments_guarded(e->arguments, e->function);
    std::vector<Expression*> arguments;
    Expression *self = nullptr, *first = nullptr, *target = nullptr, *last = nullptr;
    FunctionDeclaration* f = nullptr;
    Header h;
    bool in_place = false;
    if (auto* const m = as<MemberExpression>(e->function);
        m != nullptr && m->member->kind == DeclarationKind::Function) {
        f = static_cast<FunctionDeclaration*>(m->member);
        h = header_of(*f);
        Expression* object = m->through_pointer ? value(m->object) : c_.address(place(m->object));
        // The object as the function gets it: a virtual one, as the base whose table it is in.
        const Place at = this_place(*f);
        // (`p->~C()` ends the whole object, its virtual bases as well; Visual C++ 2.0 forgets them)
        if (f->special == SpecialMember::Destructor && !e->is_virtual && !m->is_qualified &&
            !f->of->virtual_bases.empty() && unit_.target.version != 900) {
            const Again it = c_.once(object, first);
            return c_.comma(first, destroy(it, f->of->type));
        }
        if (e->is_virtual) {
            Again it = c_.once(object, first);
            if (at != Place{}) it = c_.once(at_place(it, *f->of, at), first);
            // (`p->~C()`: the one in the table is told to give no memory back; 2.0 forgets to tell it)
            if (f->special == SpecialMember::Destructor)
                return c_.comma(first, c_.comma(destroyed_by_table(*f, it, 0), c_.nothing()));
            const Type* const entry = c_.pointer_to(unit_.types.function(*h.type));
            const Type* const table = pointer_to_table(entry, table_distance(*f));
            Expression* const start = c_.load(c_.part(it(), 0, table));
            const auto slot = static_cast<std::int64_t>(f->vtable_slot) * unit_.types.size_of(entry);
            target = c_.load(c_.part(start, slot, entry));
            self = it();
        } else {
            // (a fixed distance, which the function takes off again, wherever a virtual base may really be)
            self = c_.plus(object, this_offset(*f));
        }
        self = c_.pointer(self, c_.pointer_like(self, f->of->type));
    } else if (auto* const p = as<MemberOfPointerExpression>(e->function)) {
        const auto& type = *static_cast<const MemberPointerType*>(p->pointer->type.type);
        const auto& function = *static_cast<const FunctionType*>(type.to.type);
        const ClassDeclaration& c = *class_of(type.of);
        h = header_of(function, &c, SpecialMember::None);
        const Again it = c_.once(p->through_pointer ? value(p->object) : c_.address(place(p->object)), first);
        const std::vector<Again> words = words_of_value(p->pointer, type, first);
        self = place_of_member(it, type, words);
        self = c_.pointer(self, c_.pointer_like(self, c.type));
        target = c_.pointer(words[0](), c_.pointer_to(unit_.types.function(*h.type)));
    } else if (auto* const r = as<ReferenceExpression>(e->function);
               r != nullptr && r->declaration->kind == DeclarationKind::Function) {
        f = static_cast<FunctionDeclaration*>(r->declaration);
        in_place = r->in_place;
        h = header_of(*f);
    } else {
        target = value(e->function);
        const Type* of = target->type.type;
        if (const auto* const pointer = as<PointerType>(of)) of = pointer->to.type;
        h = header_of(*static_cast<const FunctionType*>(of), nullptr, SpecialMember::None);
        if (target->type->is_function()) target = c_.address(target);
    }
    if (is_guarded) { // (the object and the function come last, as with Visual C++; before a virtual call, first)
        if (self != nullptr) self = c_.once(self, first)();
        if (target != nullptr) target = c_.once(target, first)();
        if (!e->is_virtual) last = std::exchange(first, nullptr);
        Expression* handed_over = nullptr;
        arguments = guarded_arguments(e->arguments, handed_over);
        last = c_.comma(last, handed_over);
    } else {
        for (Expression* const a : e->arguments) arguments.push_back(argument(a));
    }
    if (h.makes_virtual_bases) arguments.push_back(c_.number(1)); // (p->C::C(): all of it)
    Expression* hidden = nullptr;
    if (h.hidden) hidden = c_.pointer((*where)(), h.place);
    arguments = arranged(h, self, hidden, std::move(arguments));
    if (last != nullptr) add_behind(arguments, h, last);
    const Type* const result = h.type->result.type;
    Expression* made = nullptr;
    if (target != nullptr) {
        made = c_.call(target, std::move(arguments), result);
    } else {
        need(*f);
        made = c_.call(f, std::move(arguments), result);
        auto* const call = static_cast<CallExpression*>(made);
        static_cast<ReferenceExpression*>(call->function)->in_place = in_place;
        const std::string_view name = f->of == nullptr && f->name != nullptr ? std::string_view(*f->name) : "";
        if (!unit_.target.is_16() && call->arguments.size() == 1 && (name == "_setjmp" || name == "setjmp" || name == "_setjmpex"))
            now_.return_places.push_back({call, now_.state});
    }
    // (a small record in registers)
    if (where != nullptr && !h.hidden) made = c_.assign(c_.at((*where)()), made);
    return c_.comma(first, made);
}

// ---- new and delete

// Things that are huge: operator new takes their number and the size of one. When they have a destructor, as many more
// as hold six bytes stand before them; in these there are, last, how many things there are (a long) and before it how
// far the memory begins before that word.
Expression* Lowering::made_new_huge(NewExpression* e) {
    const Type *const pointer = e->type.type, *const number = c_.basic(TypeKind::Long);
    QualifiedType element = e->made;
    std::uint32_t inside = 1;
    while (const auto* const a = as<ArrayType>(element.type)) {
        inside *= a->count.value_or(1);
        element = a->element;
    }
    const std::uint32_t size = unit_.types.size_of(element);
    const std::uint32_t more = e->count != nullptr && has_destructor(element) ? (kHugeHead + size - 1) / size : 0;
    const std::uint32_t before = more * size;
    Expression* first = nullptr;
    Expression* things = e->count != nullptr ? value(e->count) : c_.number(1, number);
    things = c_.pointer(things, number);
    if (inside != 1) things = c_.binary(BinaryOperator::Multiply, things, c_.number(inside, number), number);
    const Again count = c_.once(things, first);
    e->allocate = &for_memory_of(e->made, *e->allocate);
    need(*e->allocate);
    const Header h = header_of(*e->allocate);
    const auto& types = h.type->parameters;
    Expression* const all =
        more != 0 ? c_.binary(BinaryOperator::Add, count(), c_.number(more, number), number) : count();
    std::vector<Expression*> arguments{c_.pointer(all, types[0].type), c_.number(size, types[1].type)};
    Expression* const memory = c_.pointer(
        c_.call(e->allocate, arranged(h, nullptr, nullptr, std::move(arguments)), h.type->result.type), pointer);
    if (e->value == nullptr && more == 0) return c_.comma(first, memory);

    VariableDeclaration* const p = c_.temporary(pointer);
    const Again start = [this, p] { return c_.load(c_.name(p)); };
    const Again where = [this, start, before, pointer] { return c_.pointer(c_.plus(start(), before), pointer); };
    Expression* made = nullptr;
    ++conditional_;
    if (more != 0) {
        const std::uint32_t head = before - kHugeHead;
        made = c_.comma(c_.assign(c_.part(start(), head, c_.word()), c_.number(head)),
                        c_.assign(c_.part(start(), before - 4, number), count()));
    }
    if (auto* const c = as<ConstructExpression>(e->value); c != nullptr && e->count != nullptr) {
        FunctionDeclaration* one = c->constructor;
        if (one != nullptr && !is_trivial(*one)) {
            if (!one->function_type()->parameters.empty() || !one->of->virtual_bases.empty())
                one = closure(*one, false);
            made = c_.comma(made, all_elements(Iterator::Construct, where(), element, count(), one, nullptr));
        }
    } else if (e->value != nullptr) {
        Expression* const one = put(where, e->made.type, e->value);
        if (one != nullptr) made = c_.comma(made, one->type->is_class() ? c_.comma(one, c_.nothing()) : one);
    }
    --conditional_;
    if (made == nullptr) return c_.comma(first, memory);
    Expression* const got = c_.comma(c_.comma(first, c_.assign(c_.name(p), memory)), start());
    return c_.choose(got, c_.comma(made, where()), c_.pointer(c_.number(0), pointer), pointer);
}

Expression* Lowering::made_new(NewExpression* e) {
    if (unit_.target.is_16() && e->allocate->of == nullptr && e->allocate->function_type()->parameters.size() == 1 &&
        memory_distance(e->made) == Distance::Huge)
        return made_new_huge(e);
    const Type* const pointer = e->type.type;
    const std::uint32_t size = unit_.types.size_of(e->made);
    const Type* const size_type = unit_.types.size_type();
    const bool has_count_before = e->count != nullptr && has_destructor(e->made);
    const std::uint32_t before = has_count_before ? static_cast<std::uint32_t>(unit_.target.int_size()) : 0;
    Expression* first = nullptr;
    Again count;
    Expression* bytes = c_.number(size, size_type);
    if (e->count != nullptr) {
        count = c_.once(value(e->count), first);
        bytes = size == 1 ? count() : c_.binary(BinaryOperator::Multiply, count(), bytes, size_type);
        if (before != 0) bytes = c_.binary(BinaryOperator::Add, bytes, c_.number(before, size_type), size_type);
        if (const auto* const n = as<IntegerExpression>(count()))
            bytes = c_.number(static_cast<std::int64_t>(n->value) * size + before, size_type);
    }
    e->allocate = &for_memory_of(e->made, *e->allocate);
    std::vector<Expression*> arguments{c_.pointer(bytes, c_.type(e->allocate->function_type()->parameters[0]).type)};
    for (Expression* const a : e->placement) arguments.push_back(argument(a));
    need(*e->allocate);
    const Header h = header_of(*e->allocate);
    Expression* const memory = c_.pointer(
        c_.call(e->allocate, arranged(h, nullptr, nullptr, std::move(arguments)), h.type->result.type), pointer);
    if (before != 0) {
        // (the table of the class may be another file's, which knows of no arrays: the function is made here)
        QualifiedType element = e->made;
        while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
        if (const ClassDeclaration& c = *class_of(element); destructor_of(c)->is_virtual)
            virtual_deleting_destructor(c);
    }
    if (e->value == nullptr && before == 0) return c_.comma(first, memory);

    VariableDeclaration* const p = c_.temporary(pointer);
    const Again start = [this, p] { return c_.load(c_.name(p)); };
    const Again where = [this, start, before, pointer] { return c_.pointer(c_.plus(start(), before), pointer); };
    Expression* made = nullptr;
    VariableDeclaration* guard = nullptr;
    if (e->release != nullptr && now_.guards_state) {
        guard = c_.temporary(pointer);
        full_->before = c_.comma(full_->before, c_.assign(c_.name(guard), c_.pointer(c_.number(0), pointer)));
        need(*e->release);
        const FunctionType& type = *header_of(*e->release).type;
        std::vector<Expression*> back{c_.pointer(c_.load(c_.name(guard)), type.parameters[0].type)};
        if (type.parameters.size() > 1) back.push_back(c_.number(size, type.parameters[1].type));
        now_.guards.push_back({guard, c_.call(e->release, std::move(back), c_.basic(TypeKind::Void))});
        made = c_.assign(c_.name(guard), start());
    }
    ++conditional_;
    if (before != 0) made = c_.comma(made, c_.assign(c_.part(start(), 0, c_.word()), c_.pointer(count(), c_.word())));
    if (auto* const c = as<ConstructExpression>(e->value); c != nullptr && count) {
        // (all elements by a function that takes nothing but the object)
        FunctionDeclaration* one = c->constructor;
        if (one != nullptr && !is_trivial(*one)) {
            if (!one->function_type()->parameters.empty() || !one->of->virtual_bases.empty())
                one = closure(*one, false);
            std::uint32_t inside = 1;
            QualifiedType element = e->made;
            while (const auto* const a = as<ArrayType>(element.type)) {
                inside *= a->count.value_or(1);
                element = a->element;
            }
            Expression* n = c_.pointer(count(), c_.word());
            if (inside != 1) n = c_.binary(BinaryOperator::Multiply, n, c_.number(inside));
            const bool is_safe = unit_.target.exceptions && has_destructor(element);
            made =
                c_.comma(made, all_elements(is_safe ? Iterator::SafeConstruct : Iterator::Construct, where(), element,
                                            n, one, is_safe ? destructor_of_whole(*class_of(element)) : nullptr));
        }
    } else if (e->value != nullptr) {
        Expression* const one = put(where, e->made.type, e->value);
        if (one != nullptr) made = c_.comma(made, one->type->is_class() ? c_.comma(one, c_.nothing()) : one);
    }
    --conditional_;
    if (guard != nullptr) made = c_.comma(made, c_.assign(c_.name(guard), c_.pointer(c_.number(0), pointer)));
    // Without memory nothing is made, and the result is 0.
    Expression* const got = c_.comma(c_.comma(first, c_.assign(c_.name(p), memory)), start());
    return c_.choose(got, c_.comma(made, where()), c_.pointer(c_.number(0), pointer), pointer);
}

std::vector<Expression*> Lowering::deleting_arguments(const FunctionType& type, Expression* object, std::int64_t how) {
    const bool self_last = unit_.target.is_16();
    const Type* const self = (self_last ? type.parameters.back() : type.parameters.front()).type;
    std::vector<Expression*> arguments{c_.pointer(object, self)};
    arguments.insert(self_last ? arguments.begin() : arguments.end(), c_.number(how, c_.basic(TypeKind::UnsignedInt)));
    return arguments;
}

Expression* Lowering::destroyed_by_table(const FunctionDeclaration& destructor, const Again& object, std::int64_t how) {
    const bool self_last = unit_.target.is_16();
    FunctionType type;
    type.result = c_.pointer_to(c_.basic(TypeKind::Void));
    const Type *const self = self_type(destructor), *const number = c_.basic(TypeKind::UnsignedInt);
    type.parameters = self_last ? std::vector<QualifiedType>{number, self} : std::vector<QualifiedType>{self, number};
    type.convention = self_last ? Convention::Pascal : Convention::Thiscall;
    type.distance = destructor.function_type()->distance;
    const Type* const entry = c_.pointer_to(unit_.types.function(type));
    Expression* const table = c_.load(c_.part(object(), 0, pointer_to_table(entry, table_distance(destructor))));
    const auto slot = static_cast<std::int64_t>(destructor.vtable_slot) * unit_.types.size_of(entry);
    return c_.call(c_.load(c_.part(table, slot, entry)), deleting_arguments(type, object(), how), type.result.type);
}

Expression* Lowering::deleted(DeleteExpression* e) {
    const QualifiedType thing = static_cast<const PointerType*>(e->pointer->type.type)->to;
    const ClassDeclaration* const c = class_of(thing);
    Expression* const pointer = value(e->pointer);
    const Type* const nothing = c_.basic(TypeKind::Void);
    if (e->release != nullptr) e->release = &for_memory_of(thing, *e->release);
    const auto give_back = [&](Expression* p) {
        need(*e->release);
        const FunctionType& type = *header_of(*e->release).type;
        std::vector<Expression*> arguments{c_.pointer(p, type.parameters[0].type)};
        if (type.parameters.size() > 1)
            arguments.push_back(c_.number(c != nullptr ? c->layout.size : 0, type.parameters[1].type));
        return c_.call(e->release, std::move(arguments), nothing);
    };
    if (e->destructor == nullptr) return give_back(pointer);
    if (unit_.target.is_16() && memory_distance(thing) == Distance::Huge) {
        // The one or all of them are destroyed here, and the memory given back from where it begins.
        Expression* before = nullptr;
        const Again p = c_.once(pointer, before);
        if (!e->is_array) {
            const Again object = [this, p, e, c] { return at_place(p, *c, this_place(*e->destructor)); };
            Expression* const gone =
                e->destructor->is_virtual ? destroyed_by_table(*e->destructor, object, 0) : destroy(p, c->type);
            return c_.comma(before, c_.when(p(), c_.comma(gone, give_back(p()))));
        }
        const Type* const number = c_.basic(TypeKind::Long);
        Expression* const all = all_elements(Iterator::Destroy, p(), c->type, c_.load(c_.part(p(), -4, number)),
                                             destructor_of_whole(*c), nullptr);
        Expression* const head = c_.load(c_.part(p(), -static_cast<std::int64_t>(kHugeHead), c_.word()));
        Expression* const back =
            c_.binary(BinaryOperator::Subtract, c_.number(-static_cast<std::int64_t>(kHugeHead)), head);
        return c_.comma(before,
                        c_.when(p(), c_.comma(all, give_back(c_.pointer(c_.plus(p(), back), pointer->type.type)))));
    }
    // The object's own function destroys it and gives its memory back: 1, of several objects 3.
    Expression* first = nullptr;
    const Again it = c_.once(pointer, first);
    FunctionDeclaration& d = *e->destructor;
    const Again object = [this, it, &d, c] { return at_place(it, *c, this_place(d)); };
    Expression* done = nullptr;
    const std::int64_t how = e->is_array ? 3 : e->is_global ? 0 : 1;
    if (d.is_virtual) {
        done = destroyed_by_table(d, object, how);
    } else {
        FunctionDeclaration* const f = deleting_destructor(*c, e->is_array);
        done = c_.call(f, deleting_arguments(*f->function_type(), object(), how));
    }
    if (e->is_global && !e->is_array) done = c_.comma(done, give_back(it()));
    return c_.comma(first, c_.when(it(), done));
}

} // namespace cb::build::front::cplusplus
