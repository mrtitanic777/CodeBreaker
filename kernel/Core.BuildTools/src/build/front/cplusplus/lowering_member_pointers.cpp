// Pointers to members made numbers, addresses and records of them (see lowering.hpp, member_pointers.hpp).
#include <algorithm>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/lowering.hpp"

namespace cb::build::front::cplusplus {

bool Lowering::is_function_pointer(const MemberPointerType& type) {
    return type.to->is_function();
}

// The value of these words: the only one, or a variable that holds them.
Expression* Lowering::of_words(std::vector<Expression*> words, QualifiedType type) {
    const Type* const as_c = c_.type(type).type;
    if (!as_c->is_class()) return c_.pointer(words[0], as_c);
    VariableDeclaration* const v = c_.temporary(as_c);
    Expression* all = nullptr;
    for (std::size_t i = 0; i < words.size(); ++i)
        all = c_.comma(all, c_.assign(c_.member(c_.name(v), CNodes::field(as_c, i)), words[i]));
    return c_.load(c_.at(c_.comma(all, c_.address(c_.name(v)))));
}

std::vector<Again> Lowering::words_of_value(Expression* e, const MemberPointerType& type, Expression*& first) {
    const Type* const as_c = c_.type(&type).type;
    // A member written out is taken apart at once.
    if (auto* const p = as<PointerToMemberExpression>(e)) {
        std::vector<Again> out;
        for (Expression* const w : member_pointer_words(*p)) out.push_back(c_.once(w, first));
        return out;
    }
    Expression* const v = value(e);
    if (!as_c->is_class()) return {c_.once(v, first)};
    const Again whole = c_.once(c_.address(static_cast<CastExpression*>(v)->operand), first);
    std::vector<Again> out;
    for (std::size_t i = 0; i < class_of(as_c)->in_order.size(); ++i)
        out.push_back([this, whole, as_c, i] { return c_.load(c_.member(c_.at(whole()), CNodes::field(as_c, i))); });
    return out;
}

std::vector<Expression*> Lowering::null_words(const MemberPointerType& type) {
    const ClassDeclaration* const c = class_of(type.of);
    const Inheritance form = c != nullptr ? c->inheritance : Inheritance::Unspecified;
    const bool of_function = is_function_pointer(type);
    std::vector<Expression*> out;
    if (of_function) {
        const Type* const code = c_.code_pointer(static_cast<const FunctionType*>(type.to.type)->distance);
        out.push_back(c_.pointer(c_.number(0), code));
    }
    for (const std::int32_t w : words_of(null_member_pointer(c, form, of_function), form, of_function))
        out.push_back(c_.number(w));
    return out;
}

std::vector<Expression*> Lowering::member_pointer_words(const PointerToMemberExpression& e) {
    const auto& type = *static_cast<const MemberPointerType*>(e.type.type);
    const ClassDeclaration& c = *class_of(type.of);
    std::vector<Expression*> out;
    MemberPointerValue v;
    if (auto* const f = as<FunctionDeclaration>(e.member)) {
        const Type* const code = c_.code_pointer(static_cast<const FunctionType*>(type.to.type)->distance);
        if (!f->is_virtual) need(*f);
        out.push_back(f->is_virtual ? virtual_call(*f, code) : address_in(*f, code));
        v = pointer_to_member(c, *f, c.inheritance, unit_.target);
    } else {
        auto& field = *static_cast<FieldDeclaration*>(e.member);
        const std::vector<FieldDeclaration*> way = way_to_field(c, field);
        std::uint32_t offset = 0;
        for (const FieldDeclaration* const one : way) offset += one->offset;
        v = pointer_to_member(c, way.size() > 1 ? c : *field.of, offset, c.inheritance, unit_.target);
    }
    for (const std::int32_t w : words_of(v, c.inheritance, is_function_pointer(type))) out.push_back(c_.number(w));
    return out;
}

Expression* Lowering::member_pointer(PointerToMemberExpression* e) {
    return of_words(member_pointer_words(*e), e->type);
}

Expression* Lowering::is_no_null(Expression* e) {
    const auto& type = *static_cast<const MemberPointerType*>(e->type.type);
    Expression* first = nullptr;
    const std::vector<Again> words = words_of_value(e, type, first);
    if (is_function_pointer(type)) return c_.comma(first, words[0]());
    return c_.comma(first, c_.binary(BinaryOperator::NotEqual, words.back()(), null_words(type).back()));
}

Expression* Lowering::same_member_pointers(BinaryExpression* e) {
    const auto& type = *static_cast<const MemberPointerType*>(e->left->type.type);
    const bool equal = e->op == BinaryOperator::Equal;
    Expression* first = nullptr;
    const std::vector<Again> a = words_of_value(e->left, type, first), b = words_of_value(e->right, type, first);
    const BinaryOperator joined = equal ? BinaryOperator::LogicalAnd : BinaryOperator::LogicalOr;
    // Of functions the address says whether they are null; what stands behind a null one says nothing.
    const bool of_function = is_function_pointer(type) && a.size() > 1;
    Expression* all = nullptr;
    for (std::size_t i = of_function ? 1 : 0; i < a.size(); ++i) {
        Expression* const one = c_.binary(e->op, a[i](), b[i]());
        all = all == nullptr ? one : c_.binary(joined, all, one);
    }
    if (of_function) {
        Expression* const nothing = c_.pointer(c_.number(0), a[0]()->type.type);
        Expression* const is = c_.binary(equal ? BinaryOperator::Equal : BinaryOperator::NotEqual, a[0](), nothing);
        all = c_.binary(equal ? BinaryOperator::LogicalOr : BinaryOperator::LogicalAnd, is, all);
        all = c_.binary(joined, c_.binary(e->op, a[0](), b[0]()), all);
    }
    return c_.comma(first, all);
}

Expression* Lowering::place_of_member(const Again& self, const MemberPointerType& type,
                                      const std::vector<Again>& words) {
    const ClassDeclaration* const c = class_of(type.of);
    const Inheritance form = c != nullptr ? c->inheritance : Inheritance::Unspecified;
    std::size_t next = is_function_pointer(type) ? 1 : 0;
    if (next >= words.size()) return self();
    const Again offset = words[next++];
    if (form != Inheritance::Virtual && form != Inheritance::Unspecified) return c_.plus(self(), offset());
    // By way of the table of virtual bases: where its pointer is, and how far the base is from there.
    Again pointer; // to the pointer
    VirtualBasePointer own;
    if (c != nullptr) own = virtual_base_pointer(*c).value_or(VirtualBasePointer{.distance = c->distance});
    if (form == Inheritance::Virtual) {
        pointer = [this, self, at = own.offset] { return c_.plus(self(), at); };
    } else {
        const Again table = words[next++];
        pointer = [this, self, table] { return c_.plus(self(), table()); };
    }
    const Again entry = words[next];
    Expression* const table = c_.load(c_.part(pointer(), 0, pointer_to_table(c_.word(), own.distance)));
    Expression* const by = c_.load(c_.part(c_.plus(table, entry()), 0, c_.word()));
    Expression* const there = c_.plus(c_.plus(pointer(), by), offset());
    if (form == Inheritance::Virtual) return there;
    // (without a table the offset is from the object's start)
    return c_.choose(entry(), there, c_.plus(self(), offset()), there->type.type);
}

// A pointer to a base's member made one to the class's.
Expression* Lowering::member_pointer_cast(CastExpression* e) {
    const auto& from = *static_cast<const MemberPointerType*>(e->operand->type.type);
    const auto& to = *static_cast<const MemberPointerType*>(e->type.type);
    const ClassDeclaration *const a = class_of(from.of), *const b = class_of(to.of);
    const bool of_function = is_function_pointer(from);
    // (a member that is written is that of the other class from the start)
    if (auto* const p = as<PointerToMemberExpression>(e->operand); p != nullptr && b != nullptr) {
        const ClassDeclaration* const owner = of_function ? static_cast<const FunctionDeclaration*>(p->member)->of
                                                          : static_cast<const FieldDeclaration*>(p->member)->of;
        if (owner == b || is_base(*owner, *b)) {
            p->type = e->type;
            return member_pointer(p);
        }
    }
    Expression* first = nullptr;
    const std::vector<Again> words = words_of_value(e->operand, from, first);
    const auto as_they_are = [&] {
        std::vector<Expression*> out;
        for (const Again& w : words) out.push_back(w());
        return out;
    };
    const auto finished = [&](std::vector<Expression*> out) {
        Expression* const v = of_words(std::move(out), e->type);
        if (first == nullptr) return v;
        if (!v->type->is_class()) return c_.comma(first, v);
        return c_.load(c_.at(c_.comma(first, c_.address(static_cast<CastExpression*>(v)->operand))));
    };
    if (a == b || a == nullptr || b == nullptr) return finished(as_they_are());
    const bool goes_down = is_base(*a, *b);
    if (!goes_down) {
        // Back to a base: what was added is taken off again. (Only for bases at a fixed place.)
        const Place at = place_of_base(*a, *b);
        std::vector<Expression*> out = as_they_are();
        const std::size_t offset = of_function ? 1 : 0;
        if (offset < out.size() && at.in == nullptr && at.offset != 0)
            out[offset] = c_.binary(BinaryOperator::Subtract, out[offset], c_.number(at.offset));
        out.resize(null_words(to).size());
        return finished(std::move(out));
    }
    const std::vector<MemberPointerChange> changes =
        change_member_pointer(*a, a->inheritance, *b, b->inheritance, unit_.target);
    const std::size_t numbers = of_function ? 1 : 0;
    const bool has_entry = a->inheritance == Inheritance::Virtual || a->inheritance == Inheritance::Unspecified;
    // Each word of the new one, by the old one's entry.
    std::vector<Expression*> out;
    if (of_function) out.push_back(words[0]());
    const std::size_t wanted = words_of(changes[0].becomes, b->inheritance, of_function).size();
    for (std::size_t i = 0; i < wanted; ++i) {
        const auto of = [&](const MemberPointerChange& change) {
            return words_of(change.becomes, b->inheritance, of_function)[i];
        };
        Expression* w = c_.number(of(changes[0]));
        if (has_entry)
            for (std::size_t n = 1; n < changes.size(); ++n)
                if (of(changes[n]) != of(changes[0]))
                    w = c_.choose(c_.binary(BinaryOperator::Equal, words.back()(), c_.number(changes[n].entry)),
                                  c_.number(of(changes[n])), w, c_.word());
        const bool has_offset = i == 0 && words.size() > numbers;
        if (has_offset) {
            const auto* const nothing = as<IntegerExpression>(w);
            if (nothing != nullptr && nothing->value == 0)
                w = words[numbers]();
            else
                w = c_.binary(BinaryOperator::Add, words[numbers](), w);
        }
        out.push_back(w);
    }
    // Null stays null.
    if (!of_function) {
        const std::vector<Expression*> null = null_words(to);
        const std::int64_t was =
            static_cast<std::int64_t>(static_cast<IntegerExpression*>(null_words(from).back())->value);
        const auto is_offset = [&](std::size_t i) { return i == 0 && out[0]->kind != ExpressionKind::Cast; };
        for (std::size_t i = 0; i < out.size(); ++i)
            if (is_offset(i) || i + 1 == out.size() || null.size() > 1)
                out[i] = c_.choose(c_.binary(BinaryOperator::Equal, words.back()(), c_.number(was)), null[i], out[i],
                                   c_.word());
    }
    return finished(std::move(out));
}

} // namespace cb::build::front::cplusplus
