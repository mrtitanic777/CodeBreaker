// Objects: made, copied, destroyed, and seen as their bases (see lowering.hpp).
#include <algorithm>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/lowering.hpp"

namespace cb::build::front::cplusplus {

namespace {

QualifiedType innermost(QualifiedType type, std::uint32_t& count) {
    count = 1;
    while (const auto* const a = as<ArrayType>(type.type)) {
        count *= a->count.value_or(0);
        type = a->element;
    }
    return type;
}

} // namespace

bool Lowering::has_destructor(QualifiedType type) const {
    std::uint32_t count = 0;
    const ClassDeclaration* const c = class_of(innermost(type, count));
    return c != nullptr && destructor_of(*c) != nullptr;
}

// ---- bases

Place Lowering::of_whole(const ClassDeclaration& c, std::uint32_t offset) const {
    for (const VirtualBasePlace& v : c.virtual_bases)
        if (offset >= v.offset && offset < v.offset + std::max(v.type->without_virtual_bases.size, 1u))
            return {v.type, offset - v.offset};
    return {nullptr, offset};
}

// How far a virtual base is from the start of an object of the class.
Expression* Lowering::virtual_base_distance(const Again& self, const ClassDeclaration& c,
                                            const ClassDeclaration& base) {
    const VirtualBasePointer pointer = virtual_base_pointer(c).value_or(VirtualBasePointer{});
    const std::uint32_t at = pointer.offset;
    const auto found = std::ranges::find(c.virtual_bases, &base, &VirtualBasePlace::type);
    const auto entry = (found - c.virtual_bases.begin() + 1) * unit_.target.int_size();
    const Type* const table = pointer_to_table(c_.word(), pointer.distance);
    Expression* const word = c_.load(c_.part(c_.load(c_.part(self(), at, table)), entry, c_.word()));
    return at == 0 ? word : c_.binary(BinaryOperator::Add, word, c_.number(at));
}

Expression* Lowering::at_place(const Again& self, const ClassDeclaration& c, const Place& p, bool is_whole) {
    if (p.in == nullptr) return c_.plus(self(), p.offset);
    if (is_whole) return c_.plus(self(), static_cast<std::int64_t>(virtual_base_offset(c, *p.in)) + p.offset);
    return c_.plus(c_.plus(self(), virtual_base_distance(self, c, *p.in)), p.offset);
}

Expression* Lowering::to_base(Expression* pointer, const std::vector<const ClassDeclaration*>& path, bool may_be_null) {
    // The steps on the way: a place in each class, one behind the other, as few as there can be.
    struct Step {
        const ClassDeclaration* from;
        Place place;
    };
    std::vector<Step> steps;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const ClassDeclaration &from = *path[i - 1], &to = *path[i];
        const auto base = std::ranges::find_if(from.bases, [&](const BaseClass& b) { return class_of(b.type) == &to; });
        const bool is_virtual = base != from.bases.end() && base->is_virtual;
        if (is_virtual)
            steps.push_back({&from, {&to, 0}});
        else if (!steps.empty())
            steps.back().place.offset += base != from.bases.end() ? base->offset : 0;
        else
            steps.push_back({&from, {nullptr, base != from.bases.end() ? base->offset : 0}});
    }
    if (steps.empty()) return pointer;
    QualifiedType target = path.back()->type;
    target.qualifiers = static_cast<const PointerType*>(pointer->type.type)->to.qualifiers;
    const Type* const to = c_.pointer_to(target);
    if (steps.size() == 1 && steps[0].place == Place{}) return c_.pointer(pointer, to);
    Expression* first = nullptr;
    const auto moved = [&](Again from) {
        Expression* at = nullptr;
        for (const Step& s : steps) {
            if (at != nullptr) {
                Expression* before = nullptr;
                from = c_.once(at, before);
                first = nullptr;
                at = c_.comma(before, at_place(from, *s.from, s.place));
            } else {
                at = at_place(from, *s.from, s.place);
            }
        }
        return c_.pointer(at, to);
    };
    const bool twice = may_be_null || std::ranges::any_of(steps, [](const Step& s) { return s.place.in != nullptr; });
    if (!twice) return c_.pointer(c_.plus(pointer, steps[0].place.offset), to);
    const Again from = c_.once(pointer, first);
    Expression* const before = first;
    Expression* const there = moved(from);
    if (!may_be_null) return c_.comma(before, there);
    return c_.comma(before, c_.choose(from(), there, c_.pointer(c_.number(0), to), to));
}

Expression* Lowering::from_base(Expression* pointer, const std::vector<const ClassDeclaration*>& path, bool may_be_null,
                                const Type* to) {
    std::int64_t offset = 0;
    for (std::size_t i = 1; i < path.size(); ++i)
        for (const BaseClass& b : path[i]->bases)
            if (class_of(b.type) == path[i - 1]) offset += b.offset;
    if (offset == 0) return c_.pointer(pointer, to);
    if (!may_be_null) return c_.pointer(c_.plus(pointer, -offset), to);
    Expression* first = nullptr;
    const Again from = c_.once(pointer, first);
    return c_.comma(first,
                    c_.choose(from(), c_.pointer(c_.plus(from(), -offset), to), c_.pointer(c_.number(0), to), to));
}

// The pointers to the tables of virtual functions, as an object of just this class has them, and the words that say how
// far a virtual base is from where it would be then.
void Lowering::set_tables(const Again& self, const ClassDeclaration& c, Statements& out) {
    for (const VirtualTable& t : virtual_tables(c, unit_.target)) {
        VariableDeclaration* const v = virtual_table(c, t);
        const Type* const entry = static_cast<const ArrayType*>(v->type.type)->element.type;
        const Type* const to = pointer_to_table(entry, t.distance);
        Expression* const place = c_.part(at_place(self, c, of_whole(c, t.offset)), 0, to);
        out.push_back(c_.statement(c_.assign(place, c_.pointer(c_.address(c_.name(v)), to))));
    }
    for (const VirtualBasePlace& v : c.virtual_bases) {
        if (!v.has_displacement) continue;
        const int word = unit_.target.int_size();
        Expression* const place = c_.part(at_place(self, c, {v.type, 0}), -word, c_.word());
        out.push_back(c_.statement(c_.assign(
            place, c_.binary(BinaryOperator::Subtract, virtual_base_distance(self, c, *v.type), c_.number(v.offset)))));
    }
}

// ---- made and destroyed

Expression* Lowering::copied(const Again& to, QualifiedType type, Expression* from) {
    // (bytes; an array as a record of its size)
    if (!type->is_class()) {
        const Type* const block = c_.block(unit_.types.size_of(type), unit_.types.alignment_of(type));
        return c_.assign(c_.part(to(), 0, block), c_.load(c_.part(c_.address(from), 0, block)));
    }
    return c_.assign(c_.at(to()), c_.load(from));
}

Expression* Lowering::construct(const Again& where, QualifiedType type, ConstructExpression* e, bool as_base) {
    std::uint32_t count = 1;
    const QualifiedType element = innermost(type, count);
    if (e->constructor == nullptr) {
        if (!e->zeroes) return nullptr;
        VariableDeclaration* const zeroes = own_data(
            "$Z" + std::to_string(unit_.types.size_of(type)) + "_" + std::to_string(unit_.types.alignment_of(type)),
            c_.block(unit_.types.size_of(type), unit_.types.alignment_of(type)));
        zeroes->storage = Storage::Static;
        return c_.assign(c_.part(where(), 0, zeroes->type.type), c_.load(c_.name(zeroes)));
    }
    FunctionDeclaration& f = *e->constructor;
    if (is_trivial(f)) {
        if (e->arguments.empty()) return nullptr;
        Expression* const from = place(e->arguments[0]);
        // (a base's bytes: not what lies behind it)
        const ClassDeclaration& c = *class_of(element);
        if (as_base && !c.virtual_bases.empty()) return copied(where, c.type, from);
        return copied(where, element, from);
    }
    if (type->kind == TypeKind::Array) {
        const bool is_safe = unit_.target.exceptions && has_destructor(element);
        FunctionDeclaration* one = &f;
        const bool is_simple_one = f.function_type()->parameters.empty() && f.of->virtual_bases.empty();
        if (!is_simple_one) one = closure(f, false);
        return all_elements(is_safe ? Iterator::SafeConstruct : Iterator::Construct, where(), element,
                            c_.number(count, unit_.types.basic(TypeKind::Int)), one,
                            is_safe ? destructor_of_whole(*class_of(element)) : nullptr);
    }
    need(f);
    Expression* last = nullptr;
    std::vector<Expression*> arguments;
    if (now_.guards_state && are_arguments_guarded(e->arguments, nullptr))
        arguments = guarded_arguments(e->arguments, last);
    else
        for (Expression* const a : e->arguments) arguments.push_back(argument(a));
    const Header h = header_of(f);
    if (h.makes_virtual_bases) arguments.push_back(c_.number(as_base ? 0 : 1));
    arguments = arranged(h, where(), nullptr, std::move(arguments));
    if (last != nullptr) add_behind(arguments, h, last);
    return c_.call(&f, std::move(arguments), h.type->result.type);
}

// What destroys an object that is no part of another: its virtual bases, too.
FunctionDeclaration* Lowering::destructor_of_whole(const ClassDeclaration& c) {
    FunctionDeclaration* const f = destructor_of(c);
    return f != nullptr && !c.virtual_bases.empty() ? whole_destructor(c) : f;
}

Expression* Lowering::destroy(const Again& where, QualifiedType type, bool as_base) {
    std::uint32_t count = 1;
    const QualifiedType element = innermost(type, count);
    const ClassDeclaration* const c = class_of(element);
    FunctionDeclaration* f = c != nullptr ? destructor_of(*c) : nullptr;
    if (f == nullptr) return nullptr;
    const bool is_whole = !as_base && !c->virtual_bases.empty();
    if (is_whole) f = whole_destructor(*c);
    if (type->kind == TypeKind::Array)
        return all_elements(unit_.target.exceptions ? Iterator::SafeDestroy : Iterator::Destroy, where(), element,
                            c_.number(count), f, nullptr);
    if (is_whole) return c_.call(f, {c_.pointer(where(), f->function_type()->parameters[0].type)});
    need(*f);
    return c_.call(f, arranged(header_of(*f), c_.plus(where(), this_offset(*f)), nullptr, {}),
                   c_.basic(TypeKind::Void));
}

} // namespace cb::build::front::cplusplus
