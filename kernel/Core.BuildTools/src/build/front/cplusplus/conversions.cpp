// How a value of one type becomes one of another in C++ (see semantics.hpp).
#include <algorithm>
#include <format>
#include <functional>
#include <iterator>
#include <utility>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/semantics.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front::cplusplus {

namespace {

bool is_error(const Expression* e) {
    return e->kind == ExpressionKind::Error || !e->type || e->type->is_error();
}

// Whether what is const or volatile stays so.
bool keeps(Qualifiers from, Qualifiers to) {
    return (to.is_const || !from.is_const) && (to.is_volatile || !from.is_volatile);
}
bool adds(Qualifiers from, Qualifiers to) {
    return (to.is_const && !from.is_const) || (to.is_volatile && !from.is_volatile);
}

int worse(int a, int b) {
    return a < b ? -1 : a > b ? 1 : 0;
}

} // namespace

bool is_quiet(const Expression* e) {
    switch (e->kind) {
    case ExpressionKind::Integer:
    case ExpressionKind::Reference:
    case ExpressionKind::This:
    case ExpressionKind::Text: return true;
    case ExpressionKind::Cast: return is_quiet(static_cast<const CastExpression*>(e)->operand);
    case ExpressionKind::Member: return is_quiet(static_cast<const MemberExpression*>(e)->object);
    case ExpressionKind::Unary: {
        const auto* const u = static_cast<const UnaryExpression*>(e);
        return u->op <= UnaryOperator::Dereference && is_quiet(u->operand);
    }
    case ExpressionKind::Binary: {
        const auto* const b = static_cast<const BinaryExpression*>(e);
        return is_quiet(b->left) && is_quiet(b->right);
    }
    default: return false;
    }
}

bool Semantics::is_null(const Expression* e) const {
    if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::Integer) e = c->operand;
    const auto* const i = as<IntegerExpression>(e);
    return i != nullptr && i->value == 0 && !e->type->is_pointer() && e->type->kind != TypeKind::Enum;
}

Expression* Semantics::wrong(Position at, int number, std::string text) {
    unit_.diagnostics.error(at, number, std::move(text));
    return make_.error(at);
}

Expression* Semantics::imagined(QualifiedType type, Position at) {
    auto* const e = unit_.arena.make<ReferenceExpression>();
    const auto* const r = as<ReferenceType>(type.type);
    e->type = r != nullptr ? r->to : type;
    e->is_lvalue = r != nullptr;
    e->at = at;
    return e;
}

// ---- how well it fits

int Semantics::compare(const Way& a, const Way& b) {
    if (a.fit != b.fit) return worse(static_cast<int>(a.fit), static_cast<int>(b.fit));
    if (a.fit == Fit::User) {
        if (a.through != b.through) return 0;
        if (a.after != b.after) return worse(static_cast<int>(a.after), static_cast<int>(b.after));
        return worse(a.after_steps, b.after_steps);
    }
    if (a.to_void != b.to_void) return a.to_void ? 1 : -1;
    if (a.steps != b.steps) return worse(a.steps, b.steps);
    if (a.makes_far != b.makes_far) return a.makes_far ? 1 : -1;
    return worse(a.adds_qualifiers ? 1 : 0, b.adds_qualifiers ? 1 : 0);
}

Semantics::Way Semantics::way(Expression* e, QualifiedType to, bool functions_too) {
    if (is_error(e) || to->is_error()) return {.fit = Fit::Exact};
    if (const auto* const r = as<ReferenceType>(to.type)) {
        const Way w = way_to_reference(e, r->to, functions_too);
        // (a near reference does not reach what is made on a stack that lies elsewhere)
        const bool is_lost = stack_is_far(unit_.target) && !r->to->is_function() && is_near_object(r->to);
        return is_lost && makes_temporary(e, w) ? Way{} : w;
    }
    return way_to_value(e, to.type, functions_too);
}

bool Semantics::makes_temporary(const Expression* e, const Way& w) const {
    if (w.fit == Fit::User)
        return w.through->special == SpecialMember::Constructor ||
               as<ReferenceType>(w.through->function_type()->result.type) == nullptr;
    return w.as_temporary && as<AssignExpression>(e) == nullptr;
}

Expression* Semantics::on_the_stack(Expression* made) {
    const auto* const c = as<ConstructExpression>(made);
    if (!stack_is_far(unit_.target) || c == nullptr || c->constructor == nullptr) return made;
    QualifiedType there = made->type;
    there.qualifiers.distance = Distance::Far;
    if (reaches(*c->constructor, there)) return made;
    return wrong(made->at, 2512, "'" + text_of_class(*c->constructor->of) + "' : no appropriate constructor available");
}

Semantics::Way Semantics::way_of_pointers(QualifiedType from, QualifiedType to) const {
    Way w;
    if (!keeps(from.qualifiers, to.qualifiers)) return w;
    w.adds_qualifiers = adds(from.qualifiers, to.qualifiers);
    const auto far = [&](QualifiedType t) {
        const auto* const f = as<FunctionType>(t.type);
        return f != nullptr ? unit_.target.of_code(f->distance) : unit_.target.of_data(written_distance(t.qualifiers));
    };
    // (an offset alone, and what lies in a segment that is named, go together only with their like)
    const Based *const base = from.qualifiers.based, *const wanted = to.qualifiers.based;
    const bool loses_base = base != nullptr && base->kind == Based::Kind::Void && wanted == nullptr;
    const bool wants_base = wanted != nullptr && wanted->kind == Based::Kind::Segment && base == nullptr;
    if (loses_base || wants_base) return w;
    const bool farther = unit_.target.is_16() && far(from) != far(to);
    if (farther && far(to) == Distance::Near) return w; // (that must be written)
    if (same(from, to)) {
        w.fit = farther ? Fit::Standard : Fit::Exact;
    } else if (make_.same_to_4(from, to)) {
        w.fit = Fit::Standard;
    } else if (to->is_void()) { // (a function too)
        w.fit = Fit::Standard;
        w.to_void = true;
    } else if (const ClassDeclaration* const a = class_of(from), * const b = class_of(to);
               a != nullptr && b != nullptr && a != b) {
        const WayToBase path = way_to_base(*a, *b);
        if (path.path.empty()) return w;
        w.fit = Fit::Standard;
        w.steps = static_cast<int>(path.path.size()) - 1;
    }
    return w;
}

// The type of a member as a pointer to it has it: a function's const and volatile belong to that, and one that says
// nothing of how it is called is called as members are, not as other functions.
bool Semantics::same_member(QualifiedType a, QualifiedType b) const {
    const auto *const f = as<FunctionType>(a.type), *const g = as<FunctionType>(b.type);
    if (f != nullptr && g != nullptr &&
        (f->of_this.is_const != g->of_this.is_const || f->of_this.is_volatile != g->of_this.is_volatile))
        return false;
    if (f == nullptr || g == nullptr) return same(a, b) || are_same(a.type, b.type);
    const auto as_member = [&](const FunctionType* one) {
        if (one->convention != Convention::Default) return one;
        FunctionType type = *one;
        type.convention = one->variadic          ? Convention::Cdecl
                          : unit_.target.is_16() ? Convention::Pascal
                                                 : Convention::Thiscall;
        return unit_.types.function(type);
    };
    // (how parameters are written in the result is not looked at)
    const FunctionType *const x = as_member(f), *const y = as_member(g);
    return same(x, y) || (are_same(x, y) && take_the_same(*x, *y));
}

Semantics::Way Semantics::way_to_value(Expression* e, const Type* to, bool functions_too) {
    // A name of several functions fits the one type one of them has.
    if (const auto* const several = as<OverloadedExpression>(e)) {
        const auto* const pointer = as<PointerType>(to);
        const auto* const member = as<MemberPointerType>(to);
        const Type* const wanted = pointer != nullptr  ? pointer->to.type
                                   : member != nullptr ? member->to.type
                                                       : nullptr;
        for (const FunctionDeclaration* f : functions_of(several->functions))
            if (wanted != nullptr && (member != nullptr ? same_member(f->type, wanted) : same(f->type, wanted))) {
                const ClassDeclaration* const of = member != nullptr ? class_of(member->of) : f->of;
                if (of == f->of) return {.fit = Fit::Exact};
                if (of != nullptr && f->of != nullptr && is_base(*f->of, *of))
                    return {.fit = Fit::Standard, .steps = 1};
            }
        return {};
    }
    if (const ClassDeclaration* const target = class_of(to)) {
        const ClassDeclaration* const from = class_of(e->type);
        if (from == target) return {.fit = Fit::Exact};
        if (from != nullptr) {
            const WayToBase path = way_to_base(*from, *target);
            if (!path.path.empty()) return {.fit = Fit::Standard, .steps = static_cast<int>(path.path.size()) - 1};
        }
        return functions_too ? way_through_functions(e, to) : Way{};
    }
    if (e->type->is_class()) return functions_too ? way_through_functions(e, to) : Way{};

    // What an array or a function is as a value.
    const Type* from = e->type.type;
    if (const auto* const array = as<ArrayType>(from)) {
        QualifiedType element = array->element;
        element.qualifiers.is_const |= e->type.qualifiers.is_const;
        element.qualifiers.is_volatile |= e->type.qualifiers.is_volatile;
        if (e->type.qualifiers.distance != Distance::Default) element.qualifiers.distance = e->type.qualifiers.distance;
        if (element.qualifiers.based == nullptr) element.qualifiers.based = e->type.qualifiers.based;
        from = unit_.types.pointer_to(element);
    } else if (from->is_function()) {
        from = unit_.types.pointer_to(from);
    }
    const auto *const a = as<MemberPointerType>(from), *const b = as<MemberPointerType>(to);
    if (a != nullptr && b != nullptr && !same_member(a->to, b->to)) return {};
    if (same(from, to)) return {.fit = Fit::Exact};
    if (to->is_arithmetic() && from->is_arithmetic()) {
        if (to->kind == TypeKind::Enum) return {};
        const bool promotes = from->is_integer() ? unit_.types.promoted(from) == to
                                                 : from->kind == TypeKind::Float && to->kind == TypeKind::Double;
        return {.fit = promotes ? Fit::Promotion : Fit::Standard};
    }
    if (is_null(e) && (to->is_pointer() || to->kind == TypeKind::MemberPointer)) return {.fit = Fit::Standard};
    if (to->is_pointer() && from->is_pointer())
        return way_of_pointers(static_cast<const PointerType*>(from)->to, static_cast<const PointerType*>(to)->to);
    if (to->kind == TypeKind::Bool && (from->is_pointer() || from->kind == TypeKind::MemberPointer))
        return {.fit = Fit::Standard};
    if (a != nullptr && b != nullptr) {
        // (the other way round than an object: what every base has, the class has)
        const ClassDeclaration *const base = class_of(a->of), *const derived = class_of(b->of);
        if (base == derived) return {.fit = Fit::Exact};
        if (base != nullptr && derived != nullptr && is_base(*base, *derived))
            return {.fit = Fit::Standard, .steps = 1};
    }
    if ((to->kind == TypeKind::Segment && from->is_integer()) || (from->kind == TypeKind::Segment && to->is_integer()))
        return {.fit = Fit::Standard};
    return {};
}

Semantics::Way Semantics::way_to_reference(Expression* e, QualifiedType to, bool functions_too) {
    const bool is_lvalue = e->is_lvalue || e->type->is_function() || is_still_place(e);
    const ClassDeclaration *const target = class_of(to), *const from = class_of(e->type);
    Way w;
    w.adds_qualifiers = adds(e->type.qualifiers, to.qualifiers);
    if (e->kind == ExpressionKind::Overloaded) {
        for (const FunctionDeclaration* f : functions_of(static_cast<const OverloadedExpression*>(e)->functions))
            if (same(f->type, to)) w.fit = Fit::Exact;
        return w;
    }
    const bool fits_directly = same(e->type, to);
    const WayToBase path =
        target != nullptr && from != nullptr && !fits_directly ? way_to_base(*from, *target) : WayToBase{};
    if ((fits_directly || !path.path.empty()) && keeps(e->type.qualifiers, to.qualifiers)) {
        w.fit = fits_directly ? Fit::Exact : Fit::Standard;
        w.steps = path.path.empty() ? 0 : static_cast<int>(path.path.size()) - 1;
        const Distance place = distance_of_place(e), wanted = unit_.target.of_data(distance_of_object(to));
        if (unit_.target.is_16() && !to->is_function()) {
            // (a near reference has no segment, and Microsoft makes no copy for it)
            const bool is_place = is_lvalue || as<AssignExpression>(e) != nullptr;
            if (is_place && wanted == Distance::Near && place != Distance::Near) return {};
            w.makes_far = wanted != Distance::Near && place == Distance::Near;
        }
        if (is_lvalue) return w;
        // (Microsoft lets a function change an object nobody has a name for)
        w.as_temporary = true;
        return to.qualifiers.is_const || target != nullptr ? w : Way{};
    }
    if (fits_directly && target == nullptr && !to.qualifiers.is_const) return {};
    if (from != nullptr && functions_too)
        if (const Way through = way_through_functions(e, unit_.types.reference_to(to)); through.is_possible())
            return through;
    if (!to.qualifiers.is_const) return {};
    w = way_to_value(e, to.type, functions_too);
    w.as_temporary = true;
    return w;
}

// How far the object is that as_lvalue() finds: an assignment has the type of the value alone.
Distance Semantics::distance_of_place(const Expression* e) const {
    if (!e->is_lvalue) {
        if (const auto* const a = as<AssignExpression>(e)) return distance_of_place(a->to);
        if (const auto* const u = as<UnaryExpression>(e);
            u != nullptr && (u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PreDecrement))
            return distance_of_place(u->operand);
        if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue)
            return distance_of_place(c->operand);
        if (const auto* const b = as<BinaryExpression>(e); b != nullptr && b->op == BinaryOperator::Comma)
            return distance_of_place(b->right);
        if (const auto* const c = as<ConditionalExpression>(e)) {
            const Distance then = distance_of_place(c->then);
            return then != Distance::Near ? then : distance_of_place(c->otherwise);
        }
        if (stack_is_far(unit_.target)) return Distance::Far; // (made there)
    }
    return unit_.target.of_data(distance_of_object(e->type));
}

QualifiedType Semantics::parameter_for(const FunctionDeclaration& f, std::size_t i, const Expression* argument) const {
    const QualifiedType declared = f.function_type()->parameters[i];
    const auto* const r = as<ReferenceType>(declared.type);
    if (!unit_.target.is_16() || r == nullptr || !is_trivial(f) || !is_near_object(r->to) ||
        distance_of_place(argument) == Distance::Near)
        return declared;
    QualifiedType far = r->to;
    far.qualifiers.distance = Distance::Far;
    return unit_.types.reference_to(far);
}

// What as_lvalue() can make a place again: a = b, ++a, (a, b), and t ? a : b of one type.
bool Semantics::is_still_place(const Expression* e) const {
    if (e->type->is_class()) return false;
    if (const auto* const a = as<AssignExpression>(e)) return is_quiet(a->to);
    if (const auto* const u = as<UnaryExpression>(e))
        return (u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PreDecrement) && is_quiet(u->operand);
    const auto place = [](const Expression* side) -> const Expression* {
        const auto* const held = as<CastExpression>(side);
        return held != nullptr && held->cast == CastKind::LvalueToValue ? held->operand : nullptr;
    };
    if (const auto* const b = as<BinaryExpression>(e))
        return b->op == BinaryOperator::Comma && place(b->right) != nullptr;
    const auto* const c = as<ConditionalExpression>(e);
    if (c == nullptr) return false;
    const Expression *const x = place(c->then), *const y = place(c->otherwise);
    return x != nullptr && y != nullptr && same(x->type, y->type);
}

// By one constructor of the class that is wanted, or one conversion function of the class that is there.
Semantics::Way Semantics::way_through_functions(Expression* e, QualifiedType to) {
    Way best;
    const auto consider = [&](FunctionDeclaration* f, const Way& inner, int extra) {
        if (!inner.is_possible()) return;
        Way w{.fit = Fit::User, .through = f, .after = inner.fit, .after_steps = inner.steps * 2 + extra};
        if (!best.is_possible()) {
            best = w;
            return;
        }
        const int order = w.after != best.after ? worse(static_cast<int>(w.after), static_cast<int>(best.after))
                                                : worse(w.after_steps, best.after_steps);
        if (order < 0) best = w;
        if (order == 0 && best.through != f) best.is_ambiguous = true;
    };
    const auto* const reference = as<ReferenceType>(to.type);
    const QualifiedType wanted = reference != nullptr ? reference->to : to;
    if (ClassDeclaration* const target = class_of(wanted)) {
        if (complete) complete(*target);
        const bool may_be_made = reference == nullptr || wanted.qualifiers.is_const;
        if (may_be_made && target->members != nullptr) {
            for (FunctionDeclaration* f : functions_of(target->members->find(constructor_name(unit_.arena)))) {
                const FunctionType& type = *f->function_type();
                if (f->is_explicit || (type.parameters.empty() && !type.variadic)) continue;
                if (type.parameters.size() > 1 && f->parameters[1]->default_value == nullptr) continue;
                const Way inner = type.parameters.empty() ? Way{.fit = Fit::Open} : way(e, type.parameters[0], false);
                consider(f, inner, inner.adds_qualifiers ? 1 : 0);
            }
        }
    }
    if (class_of(e->type) != nullptr) {
        const Way w = way_by_conversions(e, to);
        if (w.is_possible()) consider(w.through, Way{.fit = w.after, .steps = w.after_steps}, 0);
        if (w.is_ambiguous && best.through == w.through) best.is_ambiguous = true;
    }
    return best;
}

// Whether the function may make this object something else: before 4.0 the object's const does not count for it.
bool Semantics::may_convert(QualifiedType object, const FunctionDeclaration& f) const {
    return unit_.target.version < 1000 || keeps(object.qualifiers, f.function_type()->of_this);
}

// To become const is less than to become a base, whichever that is. Before 4.0 it does not matter.
int Semantics::changes_of_object(QualifiedType object, const FunctionDeclaration& f) const {
    if (unit_.target.version < 1000) return 0;
    return (f.of != class_of(object) ? 2 : 0) + (adds(object.qualifiers, f.function_type()->of_this) ? 1 : 0);
}

// The conversion functions of a class and its bases, but for one that a derived class writes again. Of two for the same
// type 4.0 looks at both, those before it at the last.
std::vector<FunctionDeclaration*> Semantics::conversions_of(QualifiedType object) const {
    std::vector<FunctionDeclaration*> all;
    std::vector<const ClassDeclaration*> classes{class_of(object)};
    for (std::size_t i = 0; i < classes.size(); ++i) {
        const ClassDeclaration& c = *classes[i];
        for (const BaseClass& b : c.bases)
            if (const ClassDeclaration* const base = class_of(b.type); base != nullptr && std::ranges::find(classes, base) == classes.end()) classes.push_back(base);
        if (c.members == nullptr) continue;
        for (FunctionDeclaration* const f : functions_of(c.members->find(conversion_name(unit_.arena)))) {
            if (!may_convert(object, *f)) continue;
            const auto known = std::ranges::find_if(all, [&](const FunctionDeclaration* one) {
                return same(one->function_type()->result, f->function_type()->result, true);
            });
            if (known == all.end() || ((*known)->of == f->of && unit_.target.version >= 1000)) all.push_back(f);
            else if ((*known)->of == f->of) *known = f;
        }
    }
    return all;
}

// Which conversion function makes the best of an object. 4.0 looks first at how much the object must change for it,
// then at how its result fits; those before it take one whose result fits exactly, and no other is better than the next.
Semantics::Way Semantics::way_by_conversions(Expression* e, QualifiedType to, bool is_beside) {
    if (complete) complete(*class_of(e->type));
    const bool is_40 = unit_.target.version >= 1000;
    const auto* const reference = as<ReferenceType>(to.type);
    const QualifiedType wanted = reference != nullptr ? reference->to : to;
    const auto* const pointer = as<PointerType>(wanted.type);
    const bool is_to_void = pointer != nullptr && pointer->to->is_void();
    const bool all_the_same = unit_.target.version < 900 && is_to_void && !is_beside;
    const auto rank = [&](const Way& w, QualifiedType result) {
        const int adds_const = w.adds_qualifiers ? 1 : 0;
        const bool is_exact = w.fit == Fit::Exact && (!w.adds_qualifiers || w.as_temporary);
        // (a value for a value, a reference for a reference)
        if (is_exact && !all_the_same) return (as<ReferenceType>(result.type) != nullptr) == (reference != nullptr) ? 0 : 1;
        if (!is_40) return 2;
        if (is_to_void) return 1000 + adds_const;
        if (w.fit == Fit::Exact) return 2;
        if (w.steps > 0) return 10 + 2 * w.steps + adds_const;
        return wanted->kind == TypeKind::Int && result->is_floating() ? 4 : 3;
    };
    struct Found {
        FunctionDeclaration* function;
        Way way;
        int of_object, of_result;
        bool operator<(const Found& other) const {
            return of_object != other.of_object ? of_object < other.of_object : of_result < other.of_result;
        }
    };
    std::vector<Found> all;
    for (FunctionDeclaration* const f : conversions_of(e->type)) {
        const QualifiedType result = f->function_type()->result;
        const Way w = way(imagined(result, e->at), to, false);
        if (w.is_possible()) all.push_back({f, w, changes_of_object(e->type, *f), rank(w, result)});
    }
    if (all.empty()) return {};
    const Found& best = *std::ranges::min_element(all, std::less<>());
    const bool is_ambiguous = std::ranges::any_of(all, [&](const Found& one) { return &one != &best && !(best < one); });
    return {.fit = Fit::User, .is_ambiguous = is_ambiguous, .through = best.function, .after = best.way.fit, .after_steps = best.way.steps * 2 + best.of_object};
}

// ---- making it so

Expression* Semantics::to_base(Expression* e, const ClassDeclaration& base, bool checks_access) {
    const bool is_pointer = e->type->is_pointer();
    const QualifiedType whole = is_pointer ? static_cast<const PointerType*>(e->type.type)->to : e->type;
    const ClassDeclaration* const from = class_of(whole);
    if (from == nullptr || from == &base) return e;
    const WayToBase path = way_to_base(*from, base);
    if (path.is_ambiguous)
        return wrong(e->at, 2594,
                     std::format("ambiguous conversions from '{}' to '{}'", text_of_class(*from), text_of_class(base)));
    const ClassDeclaration* const here = inside();
    if (checks_access && !path.is_accessible && (here == nullptr || (here != from && !is_base(*from, *here))) &&
        !is_friend(*from))
        unit_.diagnostics.error(e->at, 2243,
                                std::format("conversion from '{}' to '{}' exists, but is inaccessible",
                                            text_of_class(*from), text_of_class(base)));
    const QualifiedType to{base.type, whole.qualifiers};
    CastExpression* const c =
        make_.cast_node(CastKind::DerivedToBase, is_pointer ? QualifiedType(unit_.types.pointer_to(to)) : to, e);
    c->path = path.path;
    c->is_lvalue = !is_pointer;
    return c;
}

Expression* Semantics::as_lvalue(Expression* e) {
    if (e->is_lvalue || is_error(e)) return e;
    // (one that must not be worked out twice: the lowering keeps where it is)
    const auto same_place = [&](const Expression* place) {
        e->type = place->type;
        e->is_lvalue = true;
        return e;
    };
    const auto after = [&](Expression* place) {
        auto* const both = unit_.arena.make<BinaryExpression>();
        both->op = BinaryOperator::Comma;
        both->left = e;
        both->right = place;
        both->type = place->type;
        both->is_lvalue = true;
        both->at = e->at;
        return both;
    };
    if (const auto* const a = as<AssignExpression>(e))
        return is_quiet(a->to) ? after(copy_of(unit_.arena, a->to)) : same_place(a->to);
    if (const auto* const u = as<UnaryExpression>(e);
        u != nullptr && (u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PreDecrement))
        return is_quiet(u->operand) ? after(copy_of(unit_.arena, u->operand)) : same_place(u->operand);
    if (auto* const b = as<BinaryExpression>(e); b != nullptr && b->op == BinaryOperator::Comma) {
        const auto* const held = as<CastExpression>(b->right);
        if (held != nullptr && held->cast == CastKind::LvalueToValue) {
            b->right = held->operand;
            b->type = b->right->type;
            b->is_lvalue = true;
        }
        return b;
    }
    if (auto* const c = as<ConditionalExpression>(e)) {
        // (both sides are places of one type: the address of one of them)
        const auto place = [](Expression* side) -> Expression* {
            const auto* const held = as<CastExpression>(side);
            return held != nullptr && held->cast == CastKind::LvalueToValue ? held->operand : nullptr;
        };
        Expression *const x = place(c->then), *const y = place(c->otherwise);
        if (x == nullptr || y == nullptr || !same(x->type, y->type)) return e;
        c->then = make_.unary(UnaryOperator::AddressOf, x, x->at);
        c->otherwise = make_.unary(UnaryOperator::AddressOf, y, y->at);
        QualifiedType both = x->type;
        both.qualifiers.is_const |= y->type.qualifiers.is_const;
        both.qualifiers.is_volatile |= y->type.qualifiers.is_volatile;
        c->type = unit_.types.pointer_to(both);
        return make_.unary(UnaryOperator::Dereference, c, c->at);
    }
    return e;
}

Expression* Semantics::as_object(Expression* e) {
    e = as_lvalue(e);
    if (e->is_lvalue || e->type->is_function()) return e;
    e = on_the_stack(e);
    if (is_error(e)) return e;
    auto* const t = unit_.arena.make<TemporaryExpression>();
    t->value = e;
    t->type = e->type;
    t->type.qualifiers.distance = unit_.target.stack_is_elsewhere ? Distance::Far : Distance::Default;
    t->is_lvalue = true;
    t->at = e->at;
    if (const ClassDeclaration* const c = class_of(e->type)) {
        t->destructor = destructor_of(*c);
        if (t->destructor != nullptr) {
            t->destructor->is_used = true;
            check_access(*t->destructor, c, c, e->at);
        }
    }
    return t;
}

// By the function that was found.
Expression* Semantics::made_through(Expression* e, QualifiedType to, const Way& w) {
    if (w.through->special == SpecialMember::Constructor) {
        auto* const c = unit_.arena.make<ConstructExpression>();
        w.through->is_used = true;
        check_access(*w.through, w.through->of, w.through->of, e->at);
        c->constructor = w.through;
        const std::vector<QualifiedType>& parameters = w.through->function_type()->parameters;
        std::vector<Expression*> arguments{parameters.empty() ? make_.unprototyped(e)
                                                              : convert(e, parameters[0], For::Argument)};
        c->arguments = with_defaults(*w.through, std::move(arguments), 1);
        c->type = w.through->of->type;
        c->at = e->at;
        return c;
    }
    Expression* const made = converted_by(w.through, e);
    return is_error(made) ? made : converted(made, to, way(made, to, false));
}

Expression* Semantics::converted(Expression* e, QualifiedType to, const Way& w, bool checks_access) {
    if (is_error(e)) return e;
    if (const auto* const r = as<ReferenceType>(to.type)) {
        if (w.fit == Fit::User && !w.as_temporary && w.through->special != SpecialMember::Constructor)
            return made_through(e, to, w);
        const bool direct = same(e->type, r->to) ||
                            (class_of(e->type) != nullptr && class_of(r->to) != nullptr && w.fit <= Fit::Standard);
        if (!direct || (w.as_temporary && !e->type->is_class())) {
            // An object of the type that is wanted, made of the value.
            Way inner = w;
            inner.as_temporary = false;
            Expression* const value =
                w.fit == Fit::User ? made_through(e, r->to.type, inner) : converted(e, r->to.type, inner);
            e = as_object(value);
        } else {
            e = as_object(e);
        }
        const ClassDeclaration* const base = class_of(r->to);
        if (base != nullptr && class_of(e->type) != base) e = to_base(e, *base, checks_access);
        if (is_error(e)) return e;
        if (e->type->is_function()) {
            warn_of_other_records(e->type, r->to, e->at);
            return e;
        }
        // (a far reference to a near object takes its segment along)
        const bool becomes_far = unit_.target.is_16() && is_near_object(e->type) && !is_near_object(r->to);
        if (e->type.qualifiers == r->to.qualifiers && !becomes_far) return e;
        QualifiedType as_type = e->type;
        if (becomes_far) as_type.qualifiers.distance = Distance::Far;
        as_type.qualifiers.is_const |= r->to.qualifiers.is_const;
        as_type.qualifiers.is_volatile |= r->to.qualifiers.is_volatile;
        CastExpression* const c = make_.cast_node(CastKind::Qualifiers, as_type, e);
        c->is_lvalue = true;
        return c;
    }
    const Type* const type = to.type;
    if (auto* const several = as<OverloadedExpression>(e)) {
        const auto* const pointer = as<PointerType>(type);
        for (FunctionDeclaration* f : functions_of(several->functions)) {
            const QualifiedType wanted = pointer != nullptr ? pointer->to
                                         : type->kind == TypeKind::MemberPointer
                                             ? static_cast<const MemberPointerType*>(type)->to
                                             : QualifiedType();
            if (!wanted || !(pointer != nullptr ? same(f->type, wanted) : same_member(f->type, wanted))) continue;
            if (pointer != nullptr) {
                warn_of_other_records(f->type, wanted, e->at);
                return make_.value(make_.reference(f, e->at));
            }
            Expression* const made = member(nullptr, f, f->of, e->at, true);
            return is_error(made) || same(made->type, to) ? made : make_.cast_node(CastKind::MemberPointer, type, made);
        }
        return make_.error(e->at);
    }
    if (ClassDeclaration* const c = class_of(type)) {
        if (w.fit == Fit::User) return made_through(e, to, w);
        // A copy of an object of the class or of one that has it as a base.
        if (class_of(e->type) == c && !e->is_lvalue && e->kind != ExpressionKind::Conditional) return e;
        Expression* const from = e;
        return construct(to, {from}, e->at);
    }
    if (w.fit == Fit::User) return made_through(e, to, w);
    if (type->kind == TypeKind::MemberPointer) {
        e = make_.value(e);
        if (are_same(e->type.type, type)) return e;
        CastExpression* const c =
            make_.cast_node(is_null(e) ? CastKind::NullPointer : CastKind::MemberPointer, type, e);
        return c;
    }
    e = make_.value(e);
    if (are_same(e->type.type, type)) return e;
    if (type->is_pointer() && e->type->is_pointer()) {
        const ClassDeclaration* const base = class_of(static_cast<const PointerType*>(type)->to);
        const ClassDeclaration* const from = class_of(static_cast<const PointerType*>(e->type.type)->to);
        if (base != nullptr && from != nullptr && base != from) e = to_base(e, *base, checks_access);
        if (is_error(e)) return e;
        warn_of_other_records(static_cast<const PointerType*>(e->type.type)->to, static_cast<const PointerType*>(type)->to, e->at);
    }
    return make_.cast(type, e, e->at);
}

// A function of extern "C" and one of C++ give a record back in two ways (16 bits), and a call goes by the pointer's type. Visual C++ 1.52c takes
// it, says nothing, and calls it wrongly.
void Semantics::warn_of_other_records(QualifiedType from, QualifiedType to, Position at) {
    const auto* const a = as<FunctionType>(from.type);
    const auto* const b = as<FunctionType>(to.type);
    if (a == nullptr || b == nullptr || a->record_as_in_c == b->record_as_in_c) return;
    const ClassDeclaration* const record = class_of(a->result);
    if (record == nullptr || is_more_than_bytes(*record)) return;
    unit_.diagnostics.warning(at, 4191, 1,
                              "a function that gives back '" + text_of_class(*record) +
                                  "' is called wrongly through a pointer of the other linkage");
}

Expression* Semantics::convert(Expression* e, QualifiedType to, For why) {
    if (is_error(e) || to->is_error()) return e;
    if (to->is_void()) return make_.cast(to, e, e->at);
    const Way w = way(e, to);
    if (w.is_ambiguous)
        return wrong(e->at, 2667, std::format("ambiguous conversion from '{}' to '{}'", text_of(e->type), text_of(to)));
    if (w.is_possible()) {
        QualifiedType wanted = to;
        if (const auto* const r = as<ReferenceType>(to.type)) wanted = r->to;
        if (e->type->is_arithmetic() && wanted->is_arithmetic())
            Warnings(unit_).of_conversion(make_.value(e), wanted,
                                          why == For::Return       ? "return"
                                          : why == For::Assignment ? "="
                                          : why == For::Argument   ? "function"
                                                                   : "initializing");
        const bool on_stack = why == For::Argument || why == For::Return ||
                              (why == For::Initializer && to.qualifiers.distance == Distance::Far);
        Expression* const converted_one = converted(e, to, w);
        Expression* const made = on_stack && to->is_class() ? on_the_stack(converted_one) : converted_one;
        // The constructor that makes an argument nobody wrote one for stays in the object file, whether a call of it is
        // left or not (measured with 2.0 and 4.0).
        if (why == For::Argument && made != e && to->is_class() && !unit_.target.is_16())
            if (const auto* const one = as<ConstructExpression>(made);
                one != nullptr && one->constructor != nullptr && !is_trivial(*one->constructor))
                one->constructor->stays = true;
        return made;
    }
    if (e->kind == ExpressionKind::Overloaded)
        return wrong(e->at, 2563,
                     "mismatch in formal parameter list: none of the functions of this name has the type '" +
                         text_of(to) + "'");
    const auto* const r = as<ReferenceType>(to.type);
    if (r != nullptr && !e->is_lvalue && !r->to.qualifiers.is_const && same(e->type, r->to))
        return wrong(e->at, 2607, "'initializing' : cannot implicitly convert a value to a non-const reference");
    const char* const place = why == For::Return ? "return" : why == For::Assignment ? "=" : "initializing";
    const auto *const from_pointer = as<PointerType>(e->type.type), *const to_pointer = as<PointerType>(to.type);
    if (why == For::Assignment && from_pointer != nullptr && to_pointer != nullptr && from_pointer->to->is_void() &&
        to_pointer->to->is_function())
        return wrong(e->at, 2446, std::format("'=' : no conversion from '{}' to '{}'", text_of(e->type), text_of(to)));
    return wrong(e->at, 2440,
                 std::format("'{}' : cannot convert from '{}' to '{}'", place, text_of(e->type), text_of(to)));
}

// ---- casts

Expression* Semantics::cast(QualifiedType to, Expression* e, Position at, CastWord how) {
    if (is_error(e) || to->is_error()) return e;
    if (to->is_void()) return make_.cast(to, e, at);
    const auto written = [](Expression* made) {
        if (auto* const c = as<CastExpression>(made)) c->is_written = true;
        return made;
    };
    if (const auto* const r = as<ReferenceType>(to.type)) {
        // (T&)x is *(T*)&x, but for a class and its bases.
        e = as_object(e);
        const auto* const pointer = unit_.types.pointer_to(r->to);
        if (how == CastWord::Written || how == CastWord::Static)
            if (const Way w = way(e, to, false); w.is_possible() && !w.as_temporary) return converted(e, to, w, false);
        Expression* const address = make_.unary(UnaryOperator::AddressOf, e, at);
        Expression* const changed = is_error(address) ? address : cast(pointer, address, at, how);
        return is_error(changed) ? changed : make_.unary(UnaryOperator::Dereference, changed, at);
    }
    if (how != CastWord::Reinterpret && how != CastWord::Const) {
        if (const Way w = way(e, to); w.is_possible() && !w.is_ambiguous) return written(converted(e, to, w, false));
        ClassDeclaration* const c = class_of(to);
        // (4.0: a cast to a class may use a conversion function that is not for a const object)
        if (c != nullptr && unit_.target.version >= 1000 && e->is_lvalue && class_of(e->type) != nullptr && class_of(e->type) != c && (e->type.qualifiers.is_const || e->type.qualifiers.is_volatile)) {
            QualifiedType free = e->type;
            free.qualifiers.is_const = free.qualifiers.is_volatile = false;
            return cast(to, cast(unit_.types.reference_to(free), e, at), at, how);
        }
        if (c != nullptr) return construct({c->type, {}}, {e}, at);
    }
    // What a pointer to a member is made into may have another class or another type of member, not both.
    const auto* const to_member = as<MemberPointerType>(to.type);
    if (auto* const several = as<OverloadedExpression>(e)) {
        const std::vector<FunctionDeclaration*> all = functions_of(several->functions);
        const auto f = std::ranges::find_if(all, [&](const FunctionDeclaration* one) {
            return to_member != nullptr && same_member(one->type, to_member->to);
        });
        if (f == all.end())
            return wrong(at, 2563,
                         "mismatch in formal parameter list: none of the functions of this name has the type '" +
                             text_of(to) + "'");
        e = member(nullptr, *f, (*f)->of, e->at, true);
        if (is_error(e)) return e;
    }
    if (e->type->is_class())
        return wrong(at, 2440,
                     std::format("'type cast' : cannot convert from '{}' to '{}'", text_of(e->type), text_of(to)));
    e = make_.value(e);
    const auto *const from = as<PointerType>(e->type.type), *const wanted = as<PointerType>(to.type);
    if (from != nullptr && wanted != nullptr && how != CastWord::Reinterpret && how != CastWord::Const) {
        const ClassDeclaration *const a = class_of(from->to), *const b = class_of(wanted->to);
        if (a != nullptr && b != nullptr && a != b) {
            QualifiedType pointee{b->type, wanted->to.qualifiers};
            // (Visual C++ never asks here whether the base may be reached)
            if (is_base(*b, *a)) return written(make_.cast(to, to_base(e, *b, false), at));
            if (is_base(*a, *b)) {
                const WayToBase path = way_to_base(*b, *a);
                const bool is_virtual = std::ranges::any_of(
                    b->virtual_bases, [&](const VirtualBasePlace& p) { return p.type == a || is_base(*a, *p.type); });
                if (path.is_ambiguous)
                    return wrong(
                        at, 2594,
                        std::format("ambiguous conversions from '{}' to '{}'", text_of_class(*a), text_of_class(*b)));
                if (is_virtual && how == CastWord::Static)
                    return wrong(
                        at, 2635,
                        std::format(
                            "cannot convert a '{}*' to a '{}*'; conversion from a virtual base class is implied",
                            text_of_class(*a), text_of_class(*b)));
                if (!is_virtual) {
                    CastExpression* const c =
                        make_.cast_node(CastKind::BaseToDerived, unit_.types.pointer_to(pointee), e);
                    c->path = {path.path.rbegin(), path.path.rend()};
                    c->is_written = true;
                    c->at = at;
                    return c;
                }
            }
        }
    }
    if (to->kind == TypeKind::MemberPointer || e->type->kind == TypeKind::MemberPointer) {
        if (to->kind != TypeKind::MemberPointer || (e->type->kind != TypeKind::MemberPointer && !is_null(e)))
            return wrong(at, 2440,
                         std::format("'type cast' : cannot convert from '{}' to '{}'", text_of(e->type), text_of(to)));
        if (const auto* const before = as<MemberPointerType>(e->type.type);
            before != nullptr && how != CastWord::Reinterpret) {
            const ClassDeclaration *const a = class_of(before->of), *const b = class_of(to_member->of);
            const bool fits = a == b ? before->to->is_function() == to_member->to->is_function()
                                     : a != nullptr && b != nullptr && (is_base(*a, *b) || is_base(*b, *a)) &&
                                           same_member(before->to.type, to_member->to.type);
            if (!fits) return wrong(at, 2642, "cast to pointer to member must be from related pointer to member");
        }
        CastExpression* const c =
            make_.cast_node(is_null(e) ? CastKind::NullPointer : CastKind::MemberPointer, to.type, e);
        c->is_written = true;
        c->at = at;
        return c;
    }
    return written(make_.cast(to, e, at));
}

std::vector<FunctionDeclaration*> Semantics::functions_to_scalars(const Expression* e) const {
    std::vector<FunctionDeclaration*> all;
    std::vector<const ClassDeclaration*> classes{class_of(e->type)};
    for (std::size_t i = 0; i < classes.size(); ++i) {
        for (const BaseClass& b : classes[i]->bases)
            if (const ClassDeclaration* const base = class_of(b.type)) classes.push_back(base);
        if (classes[i]->members == nullptr) continue;
        for (FunctionDeclaration* f : functions_of(classes[i]->members->find(conversion_name(unit_.arena)))) {
            const Type* result = f->function_type()->result.type;
            if (const auto* const r = as<ReferenceType>(result)) result = r->to.type;
            if (!result->is_scalar() || !may_convert(e->type, *f)) continue;
            // (of two that differ in const the one for this object; one a derived class writes again)
            const auto known = std::ranges::find_if(all, [&](const FunctionDeclaration* one) {
                return same(one->function_type()->result, f->function_type()->result);
            });
            if (known == all.end())
                all.push_back(f);
            else if ((*known)->of == f->of && adds(e->type.qualifiers, (*known)->function_type()->of_this))
                *known = f;
        }
    }
    return all;
}

Expression* Semantics::converted_by(FunctionDeclaration* f, Expression* e) {
    Expression* object = as_object(e);
    if (!is_error(object) && !keeps(object->type.qualifiers, f->function_type()->of_this)) {
        QualifiedType type = object->type;
        type.qualifiers.is_const = type.qualifiers.is_volatile = false;
        CastExpression* const c = make_.cast_node(CastKind::Qualifiers, type, object);
        c->is_lvalue = true;
        object = c;
    }
    return call(f, object, {}, e->at);
}

namespace {

QualifiedType made_by(const FunctionDeclaration* f) {
    const QualifiedType result = f->function_type()->result;
    const auto* const r = as<ReferenceType>(result.type);
    return r != nullptr ? r->to : result;
}

bool is_taken(Semantics::Takes what, const Type* type) {
    using enum Semantics::Takes;
    const auto* const pointer = as<PointerType>(type);
    switch (what) {
    case Any: return true;
    case Condition: return pointer == nullptr || !pointer->to.qualifiers.is_const;
    case Logical: return true;
    case Address: return pointer != nullptr && !pointer->to->is_void();
    case Number:
    case Switched: return type->is_arithmetic();
    case Integer: return type->is_integer();
    case Sum: return pointer == nullptr || !pointer->to->is_void();
    }
    return true;
}

} // namespace

// The one of several that an operator takes, or null. For 4.0 it is the one for which the object changes least,
// when what it makes could also be made what the others do (`may_differ`: or not).
FunctionDeclaration* Semantics::best_conversion(QualifiedType object, std::span<FunctionDeclaration* const> all, bool may_differ) {
    if (all.size() == 1) return all.front();
    if (unit_.target.version < 1000) return nullptr;
    const auto changes = [&](const FunctionDeclaration* f) { return changes_of_object(object, *f); };
    const auto best = std::ranges::min_element(all, {}, changes);
    const bool is_best = std::ranges::all_of(all, [&](const FunctionDeclaration* f) {
        return f == *best || (changes(f) > changes(*best) && (may_differ || way(imagined(made_by(*best), {}), made_by(f).type, false).is_possible()));
    });
    return is_best ? *best : nullptr;
}

Expression* Semantics::built_in_operand(Expression* e, Takes what) {
    if (is_error(e) || class_of(e->type) == nullptr) return e;
    std::vector<FunctionDeclaration*> all = conversions_of(e->type);
    std::erase_if(all, [](const FunctionDeclaration* f) { return !made_by(f)->is_scalar(); });
    std::vector<FunctionDeclaration*> taken;
    std::ranges::copy_if(all, std::back_inserter(taken), [&](const FunctionDeclaration* f) { return is_taken(what, made_by(f).type); });
    if (taken.empty() && what != Takes::Integer) taken = std::move(all);
    if (taken.empty()) return e;
    if (what == Takes::Logical || what == Takes::Switched) {
        // (a floating number only when nothing else is there that needs no more than it does)
        const auto changes = [&](const FunctionDeclaration* f) { return changes_of_object(e->type, *f); };
        const std::vector<FunctionDeclaration*> others = taken;
        std::erase_if(taken, [&](const FunctionDeclaration* f) {
            return made_by(f)->is_floating() && std::ranges::any_of(others, [&](const FunctionDeclaration* g) {
                return !made_by(g)->is_floating() && changes(g) <= changes(f);
            });
        });
    }
    FunctionDeclaration* const f = best_conversion(e->type, taken, what == Takes::Condition);
    if (f == nullptr)
        return wrong(e->at, 2593, std::format("'{}' : ambiguous conversion to a built-in type", text_of(e->type)));
    return converted_by(f, e);
}

// Beside a pointer an object becomes what that is, or something that it could be made.
Expression* Semantics::operand_beside(Expression* e, BinaryOperator op, const Expression* other, bool is_left) {
    if (is_error(e) || class_of(e->type) == nullptr) return e;
    const bool compares = op >= BinaryOperator::Less && op <= BinaryOperator::NotEqual;
    const bool adds_up = op == BinaryOperator::Add || op == BinaryOperator::Subtract;
    if (!compares && !adds_up) return built_in_operand(e, Takes::Number);
    const auto* const array = as<ArrayType>(other->type.type);
    const Type* const beside = array != nullptr ? unit_.types.pointer_to(array->element) : other->type.type;
    if (beside->is_arithmetic()) return built_in_operand(e, compares || (op == BinaryOperator::Subtract && !is_left) ? Takes::Number : Takes::Sum);
    if (!beside->is_pointer()) return built_in_operand(e);
    if (op == BinaryOperator::Add) return built_in_operand(e, Takes::Integer);
    if (!compares && !is_left) return built_in_operand(e);
    if (const Way w = way_by_conversions(e, beside, true); w.is_possible() && !w.is_ambiguous) return converted_by(w.through, e);
    else if (!w.is_possible()) {
        std::vector<FunctionDeclaration*> nearest;
        Way least;
        for (FunctionDeclaration* const f : conversions_of(e->type)) {
            const Way back = made_by(f)->is_pointer() ? way(imagined(beside, e->at), made_by(f).type, false) : Way{};
            if (!back.is_possible()) continue;
            const int order = nearest.empty() ? -1 : compare(back, least);
            if (order < 0) nearest.clear(), least = back;
            if (order <= 0) nearest.push_back(f);
        }
        if (!nearest.empty())
            if (FunctionDeclaration* const f = best_conversion(e->type, nearest, true)) return converted_by(f, e);
    }
    return built_in_operand(e);
}

Expression* Semantics::test(Expression* e, Takes what) {
    return make_.test(built_in_operand(e, what));
}

} // namespace cb::build::front::cplusplus
