// The bodies of the members a class has without anybody writing them: constructors, copies, assignments and destructors
// (class_members.cpp declares them). They are made when they are called, as if they had been written.
#include <optional>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/cplusplus.hpp"

namespace cb::build::front::cplusplus {

namespace {

class Copying {
public:
    Copying(Unit& unit, Semantics& means, FunctionDeclaration& f)
        : unit_(unit), means_(means), make_(means.make()), f_(f), class_(*f.of) {}

    // Each base and member made of the other object's.
    void initializers() {
        for (const VirtualBasePlace& b : class_.virtual_bases) base(*class_of(b.type->type));
        for (const BaseClass& b : class_.bases)
            if (!b.is_virtual) base(*class_of(b.type));
        for (Declaration* const d : class_.in_order)
            if (auto* const field = as<FieldDeclaration>(d); field != nullptr && is_copied(*field)) {
                MemberInitializer m{.at = f_.at};
                m.member = field;
                m.value = first_value(member(that(), field), field->type);
                f_.initializers.push_back(m);
            }
    }

    // *this = __that, part by part.
    void assignments(CompoundStatement& body) {
        if (is_trivial(f_)) {
            add(body, bytes(means_.this_object(f_.at), that()));
        } else {
            for (const BaseClass& b : class_.bases) {
                const ClassDeclaration& of = *class_of(b.type);
                add(body,
                    assigned(means_.to_base(means_.this_object(f_.at), of, false), means_.to_base(that(), of, false)));
            }
            for (Declaration* const d : class_.in_order)
                if (auto* const field = as<FieldDeclaration>(d); field != nullptr && is_copied(*field))
                    member_assigned(body, *field);
        }
        auto* const back = unit_.arena.make<ReturnStatement>();
        back->at = f_.at;
        back->value = means_.this_object(f_.at);
        body.statements.push_back(back);
    }

private:
    static bool is_copied(const FieldDeclaration& field) { return field.name != nullptr || field.is_unnamed_record; }
    Expression* that() {
        Expression* const e = make_.reference(f_.parameters[0], f_.at);
        if (const auto* const r = as<ReferenceType>(e->type.type)) e->type = r->to;
        return e;
    }
    Expression* member(Expression* object, FieldDeclaration* field) {
        auto* const m = unit_.arena.make<MemberExpression>();
        m->at = f_.at;
        m->is_lvalue = true;
        m->object = object;
        m->member = field;
        const auto* const r = as<ReferenceType>(field->type.type);
        m->type = r != nullptr ? r->to : field->type;
        if (r == nullptr) {
            m->type.qualifiers.is_const |= object->type.qualifiers.is_const;
            m->type.qualifiers.is_volatile |= object->type.qualifiers.is_volatile;
        }
        return m;
    }
    Expression* element(Expression* array, std::uint32_t n) {
        return make_.index(array, make_.integer(unit_.types.basic(TypeKind::Int), n, f_.at), f_.at);
    }

    // A base or member as it is reached here.
    QualifiedType part(QualifiedType type) const {
        QualifiedType out = type.type;
        out.qualifiers.distance = f_.of->distance;
        return out;
    }
    void base(ClassDeclaration& of) {
        MemberInitializer m{.at = f_.at};
        m.base = of.type;
        // (a base that is abstract is no object of its own)
        const bool was_abstract = std::exchange(of.is_abstract, false);
        m.value = value(means_.construct(part(of.type), {means_.to_base(that(), of, false)}, f_.at));
        of.is_abstract = was_abstract;
        f_.initializers.push_back(m);
    }
    Initializer* value(Expression* e) {
        auto* const i = unit_.arena.make<Initializer>();
        i->at = f_.at;
        i->kind = Initializer::Kind::Value;
        i->value = e;
        return i;
    }
    // Whether bytes are not enough.
    static const ClassDeclaration* made_by_function(QualifiedType type) {
        while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
        const ClassDeclaration* const c = class_of(type);
        const FunctionDeclaration* const copy = c != nullptr ? copy_constructor_of(*c) : nullptr;
        return copy != nullptr && !is_trivial(*copy) ? c : nullptr;
    }
    Initializer* first_value(Expression* from, QualifiedType type) {
        if (type->kind == TypeKind::Reference) return value(from);
        const bool by_function = made_by_function(type) != nullptr;
        if (const auto* const a = as<ArrayType>(type.type); a != nullptr && by_function) {
            auto* const i = unit_.arena.make<Initializer>();
            i->at = f_.at;
            i->kind = Initializer::Kind::List;
            for (std::uint32_t n = 0; n < a->count.value_or(0); ++n)
                i->elements.push_back({n, nullptr, first_value(element(from, n), a->element)});
            return i;
        }
        if (by_function) return value(means_.construct(part(type), {from}, f_.at));
        return value(type->kind == TypeKind::Array ? from : loaded(from));
    }

    Expression* loaded(Expression* from) {
        CastExpression* const load = make_.cast_node(CastKind::LvalueToValue, from->type.type, from);
        load->at = f_.at;
        return load;
    }
    Expression* bytes(Expression* to, Expression* from) {
        auto* const a = unit_.arena.make<AssignExpression>();
        a->at = f_.at;
        a->is_lvalue = true;
        a->type = to->type;
        a->to = to;
        a->value = loaded(from);
        return a;
    }
    Expression* assigned(Expression* to, Expression* from) {
        FunctionDeclaration* const f = assignment_of(*class_of(to->type));
        if (f == nullptr || is_trivial(*f)) return bytes(to, from);
        return means_.call(f, to, {from}, f_.at, true);
    }
    void member_assigned(CompoundStatement& body, FieldDeclaration& field) {
        QualifiedType type = field.type;
        while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
        if (type->kind == TypeKind::Reference || (type.qualifiers.is_const && !type->is_class())) {
            unit_.diagnostics.error(f_.at, 2582,
                                    "'" + (class_.name != nullptr ? *class_.name : "") +
                                        "' : 'operator =' function is unavailable");
            return;
        }
        part_assigned(body, member(means_.this_object(f_.at), &field), member(that(), &field));
    }
    void part_assigned(CompoundStatement& body, Expression* to, Expression* from) {
        QualifiedType type = to->type;
        while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
        const ClassDeclaration* const c = class_of(type);
        const FunctionDeclaration* const f = c != nullptr ? assignment_of(*c) : nullptr;
        const auto* const array = as<ArrayType>(to->type.type);
        if (f == nullptr || is_trivial(*f)) return add(body, bytes(to, from));
        if (array == nullptr) return add(body, assigned(to, from));
        for (std::uint32_t n = 0; n < array->count.value_or(0); ++n)
            part_assigned(body, element(to, n), element(from, n));
    }
    void add(CompoundStatement& body, Expression* e) {
        auto* const s = unit_.arena.make<ExpressionStatement>();
        s->at = f_.at;
        s->expression = e;
        body.statements.push_back(s);
    }

    Unit& unit_;
    Semantics& means_;
    Expressions& make_;
    FunctionDeclaration& f_;
    const ClassDeclaration& class_;
};

} // namespace

void Cplusplus::make_implicit_body(Parser& p, FunctionDeclaration& f) {
    auto* const body = unit_.arena.make<CompoundStatement>();
    body->at = body->end = f.at;
    f.body = body;
    f.is_defined = true;
    Semantics& means = this->means(p);
    const FunctionDeclaration* const outer = means.set_function(&f);
    if (f.op == Operator::Assign) {
        Copying(unit_, means, f).assignments(*body);
    } else if (f.special == SpecialMember::Constructor) {
        if (f.parameters.empty())
            before_body(p, &f);
        else
            Copying(unit_, means, f).initializers();
    }
    means.set_function(outer);
}

} // namespace cb::build::front::cplusplus
