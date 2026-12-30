// Which function is called and how, members and who may use them (see semantics.hpp).
#include <algorithm>
#include <format>
#include <utility>

#include "build/front/cplusplus/semantics.hpp"

namespace cb::build::front::cplusplus {

namespace {

bool is_error(const Expression* e) {
    return e->kind == ExpressionKind::Error || !e->type || e->type->is_error();
}

std::string name_of(const Declaration& d) {
    const auto* const f = as<FunctionDeclaration>(&d);
    if (f != nullptr && f->of != nullptr) {
        const std::string c = text_of_class(*f->of), own = f->of->name != nullptr ? *f->of->name : "<unnamed>";
        if (f->special == SpecialMember::Constructor) return c + "::" + own;
        if (f->special == SpecialMember::Destructor) return c + "::~" + own;
        if (f->special == SpecialMember::Conversion) return c + "::operator " + text_of(f->function_type()->result);
        return c + "::" + *f->name;
    }
    return d.name != nullptr ? *d.name : "<unnamed>";
}

bool is_for_object(const FunctionDeclaration& f) {
    return f.of != nullptr && !f.is_static_member && f.special != SpecialMember::Constructor && f.op != Operator::New &&
           f.op != Operator::Delete;
}

// Whether the object is one of just its class: a variable or a temporary, or a member of one. (Seen as a base by a cast
// it is not.)
bool is_known_whole(const Expression* e) {
    for (;;) {
        if (const auto* const m = as<MemberExpression>(e)) {
            const auto* const field = as<FieldDeclaration>(m->member);
            return field != nullptr && !as<ReferenceType>(field->type.type);
        }
        if (const auto* const r = as<ReferenceExpression>(e)) {
            const auto* const v = as<ValueDeclaration>(r->declaration);
            return v != nullptr && as<ReferenceType>(v->type.type) == nullptr;
        }
        if (e->kind == ExpressionKind::Temporary) return true;
        const auto* const c = as<CastExpression>(e);
        if (c == nullptr || c->cast != CastKind::Qualifiers) return false;
        e = c->operand;
    }
}

} // namespace

const FunctionDeclaration* Semantics::function() const {
    if (function_ != nullptr) return function_;
    return parser_ != nullptr ? parser_->function() : nullptr;
}
const ClassDeclaration* Semantics::inside() const {
    if (const FunctionDeclaration* const f = function(); f != nullptr && f->of != nullptr) return f->of;
    for (const Scope* s = parser_ != nullptr ? parser_->scope() : nullptr; s != nullptr; s = s->outer())
        if (const auto* const c = as<ClassDeclaration>(s->owner())) return c;
    return nullptr;
}

// ---- access

bool Semantics::is_friend(const ClassDeclaration& of) const {
    const FunctionDeclaration* const f = function();
    const ClassDeclaration* const here = inside();
    return std::ranges::any_of(of.friends, [&](const Declaration* d) {
        if (d == nullptr) return false;
        if (d == here) return true;
        if (f == nullptr) return false;
        const auto* const as_function = as<FunctionDeclaration>(d);
        return d == f || (as_function != nullptr && as_function->link_name == nullptr && as_function->name == f->name &&
                          as_function->of == f->of && same(as_function->type, f->type));
    });
}

bool Semantics::may_use(const Declaration& member, const ClassDeclaration* found_in,
                        const ClassDeclaration* object_of) const {
    if (found_in == nullptr) return true;
    const ClassDeclaration* const here = inside();
    const auto given = regiven_.find(&member);
    if (given != regiven_.end())
        for (const auto& [c, access] : given->second) {
            if (object_of == nullptr || (object_of != c && !is_base(*c, *object_of))) continue;
            const bool within = here == c || is_friend(*c);
            const bool derived = here != nullptr && is_base(*c, *here);
            if (access == Access::Public || within || (access == Access::Protected && derived)) return true;
        }
    const bool own = here == found_in || is_friend(*found_in);
    if (member.access == Access::Private && !own) return false;
    if (member.access == Access::Protected && !own) {
        const bool derived = here != nullptr && is_base(*found_in, *here);
        if (!derived && (object_of == nullptr || object_of == found_in || !is_friend(*object_of))) return false;
    }
    if (object_of == nullptr || object_of == found_in || own) return true;
    if (here != nullptr && (here == object_of || is_base(*object_of, *here) || is_base(*found_in, *here))) return true;
    return is_friend(*object_of) || way_to_base(*object_of, *found_in).is_accessible;
}

void Semantics::check_access(const Declaration& member, const ClassDeclaration* found_in,
                             const ClassDeclaration* object_of, Position at) {
    if (may_use(member, found_in, object_of)) return;
    const bool by_itself = member.access == Access::Private || member.access == Access::Protected;
    if (by_itself)
        unit_.diagnostics.error(at, 2248,
                                std::format("'{}' : cannot access {} member declared in class '{}'", *member.name,
                                            member.access == Access::Private ? "private" : "protected",
                                            text_of_class(*found_in)));
    else
        unit_.diagnostics.error(
            at, 2247,
            std::format("'{}' not accessible because '{}' uses 'private' or 'protected' to inherit from '{}'",
                        name_of(member), text_of_class(*object_of), text_of_class(*found_in)));
}

// ---- the best of several

bool Semantics::is_near_this(const FunctionDeclaration& f) const {
    const Distance own = f.function_type()->of_this.distance;
    return unit_.target.of_data(own != Distance::Default ? own : f.of->distance) == Distance::Near;
}
Distance Semantics::written_distance(const Qualifiers& q) {
    if (q.based == nullptr || q.based->kind == Based::Kind::Void) return q.distance;
    // (as far as the pointer it is counted from leads; what lies in a segment that is named is far)
    const auto* const from =
        q.based->kind == Based::Kind::Pointer ? as<PointerType>(q.based->expression->type.type) : nullptr;
    return from != nullptr ? from->to.qualifiers.distance : Distance::Far;
}
QualifiedType Semantics::innermost_object(QualifiedType type) {
    Distance distance = written_distance(type.qualifiers);
    while (const auto* const a = as<ArrayType>(type.type)) {
        type = a->element;
        if (distance == Distance::Default) distance = written_distance(type.qualifiers);
    }
    QualifiedType object = type.type;
    object.qualifiers.distance = distance;
    return object;
}
Distance Semantics::distance_of_object(QualifiedType type) {
    type = innermost_object(type);
    const ClassDeclaration* const c = class_of(type);
    return c != nullptr && type.qualifiers.distance == Distance::Default ? c->distance : type.qualifiers.distance;
}
bool Semantics::is_near_object(QualifiedType type) const {
    return unit_.target.of_data(distance_of_object(type)) == Distance::Near;
}
bool Semantics::reaches(const FunctionDeclaration& f, QualifiedType object) const {
    // (what only copies bytes is no call and has no `this`)
    return !unit_.target.is_16() || is_trivial(f) || !is_near_this(f) || is_near_object(object);
}
bool Semantics::makes_far(const FunctionDeclaration& f, QualifiedType object) const {
    return unit_.target.is_16() && is_near_object(object) && !is_near_this(f);
}

Semantics::Way Semantics::way_of_object(Expression* object, const FunctionDeclaration& f) {
    if (!is_for_object(f)) return {.fit = Fit::Exact};
    if (object == nullptr) return {};
    const Qualifiers& self = f.function_type()->of_this;
    const Qualifiers& own = object->type.qualifiers;
    if ((own.is_const && !self.is_const) || (own.is_volatile && !self.is_volatile)) return {};
    // (a near `this` has no segment)
    if (!reaches(f, object->type)) return {};
    Way w;
    w.fit = Fit::Exact;
    w.adds_qualifiers = (self.is_const && !own.is_const) || (self.is_volatile && !own.is_volatile);
    w.makes_far = makes_far(f, object->type);
    const ClassDeclaration* const c = class_of(object->type);
    if (c != nullptr && f.of != c) {
        w.fit = Fit::Standard;
        w.steps = static_cast<int>(way_to_base(*c, *f.of).path.size()) - 1;
    }
    return w;
}

int Semantics::compare(const Candidate& a, const Candidate& b) {
    bool a_wins = false, b_wins = false;
    for (std::size_t i = 0; i < std::min(a.ways.size(), b.ways.size()); ++i) {
        const int order = compare(a.ways[i], b.ways[i]);
        a_wins |= order < 0;
        b_wins |= order > 0;
    }
    if (a_wins != b_wins) return a_wins ? -1 : 1;
    if (a_wins) return 0;
    return a.from_template == b.from_template ? 0 : a.from_template ? 1 : -1;
}

FunctionDeclaration* Semantics::choose(std::span<Declaration* const> functions, Expression* object,
                                       std::vector<Expression*>& arguments, Position at,
                                       const std::vector<TemplateArgument*>* given, bool says) {
    if (std::ranges::any_of(arguments, is_error)) return nullptr;
    std::vector<Candidate> fitting;
    const FunctionDeclaration* only = nullptr; // (what is said about one function says more)
    int seen = 0;
    bool count_fits = false, object_fits = true;
    std::size_t misfit = 0;
    const auto try_one = [&](FunctionDeclaration* f, bool from_template) {
        const FunctionType& type = *f->function_type();
        only = f;
        ++seen;
        const std::size_t count = arguments.size(), wanted = type.parameters.size();
        if (count > wanted && !type.variadic) return;
        if (count < wanted && (f->parameters.size() <= count || f->parameters[count]->default_value == nullptr)) return;
        count_fits = true;
        Candidate c{f, {way_of_object(object, *f)}, from_template};
        if (!c.ways[0].is_possible()) {
            object_fits = false;
            return;
        }
        for (std::size_t i = 0; i < count; ++i) {
            c.ways.push_back(i < wanted ? way(arguments[i], parameter_for(*f, i, arguments[i]))
                                        : Way{.fit = Fit::Open});
            if (c.ways.back().is_possible()) continue;
            misfit = i;
            return;
        }
        fitting.push_back(std::move(c));
    };
    for (Declaration* d : functions) {
        if (auto* const f = as<FunctionDeclaration>(d)) {
            if (given == nullptr) try_one(f, false);
        } else if (auto* const t = as<TemplateDeclaration>(d); t != nullptr && make_from_template) {
            if (FunctionDeclaration* const made = make_from_template(*t, arguments, given)) try_one(made, true);
        }
    }
    const auto say = [&](int number, std::string text) {
        if (says) unit_.diagnostics.error(at, number, std::move(text));
    };
    if (fitting.empty()) {
        const std::string name =
            functions.empty() ? "" : name_of(only != nullptr ? static_cast<const Declaration&>(*only) : *functions[0]);
        if (seen == 0) {
            say(2665, std::format("'{}' : no function can be made of the template for these arguments", name));
        } else if (!count_fits) {
            say(seen == 1 ? 2660 : 2661,
                seen == 1 ? std::format("'{}' : function does not take {} parameters", name, arguments.size())
                          : std::format("'{}' : no overloaded function takes {} parameters", name, arguments.size()));
        } else if (!object_fits && seen == 1) {
            say(object == nullptr ? 2352 : 2662,
                object == nullptr
                    ? std::format("'{}' : illegal call of nonstatic member function", name)
                    : std::format("'{}' : cannot convert 'this' pointer from '{}'", name, text_of(object->type)));
        } else if (seen == 1) {
            say(2664,
                std::format("'{}' : cannot convert parameter {} from '{}' to '{}'", name, misfit + 1,
                            text_of(arguments[misfit]->type), text_of(only->function_type()->parameters[misfit])));
        } else {
            say(2665, std::format("'{}' : none of the {} overloads can convert parameter {} from type '{}'", name, seen,
                                  misfit + 1, arguments.empty() ? "" : text_of(arguments[misfit]->type)));
        }
        return nullptr;
    }
    const Candidate* best = &fitting.front();
    for (const Candidate& c : fitting)
        if (compare(c, *best) < 0) best = &c;
    const bool is_best = std::ranges::all_of(fitting, [&](const Candidate& c) {
        return &c == best || c.function == best->function || compare(*best, c) < 0;
    });
    if (!is_best) {
        say(2666,
            std::format("'{}' : {} overloads have similar conversions", name_of(*best->function), fitting.size()));
        return nullptr;
    }
    return best->function;
}

// ---- calls

Expression* Semantics::called(CallExpression* call, QualifiedType result) {
    call->type = result;
    if (const auto* const r = as<ReferenceType>(result.type)) {
        call->type = r->to;
        call->is_lvalue = !r->to->is_function();
    } else if (!result->is_class()) {
        call->type.qualifiers = {};
    } else if (class_of(result) != nullptr && !class_of(result)->is_defined && complete) {
        complete(*class_of(result));
    }
    return call;
}

std::vector<Expression*> Semantics::with_defaults(const FunctionDeclaration& f, std::vector<Expression*> arguments,
                                                  std::size_t from) {
    const std::vector<QualifiedType>& wanted = f.function_type()->parameters;
    for (std::size_t i = from; i < wanted.size() && i < f.parameters.size(); ++i) {
        Expression* const value = f.parameters[i]->default_value;
        if (value == nullptr) break;
        arguments.push_back(convert(copy_of(unit_.arena, value), wanted[i], For::Argument));
    }
    return arguments;
}

Expression* Semantics::call(FunctionDeclaration* f, Expression* object, std::vector<Expression*> arguments, Position at,
                            bool is_direct) {
    f->is_used |= !make_.only_measures();
    const FunctionType& type = *f->function_type();
    const std::size_t given = arguments.size();
    for (std::size_t i = 0; i < given; ++i) {
        Expression*& a = arguments[i];
        if (i < type.parameters.size())
            a = convert(a, type.parameters[i], For::Argument);
        else
            a = a->type->is_class() ? convert(a, a->type.type, For::Argument) : make_.unprototyped(a);
        if (is_error(a)) return a;
    }
    arguments = with_defaults(*f, std::move(arguments), given);
    auto* const c = unit_.arena.make<CallExpression>();
    c->at = at;
    c->arguments = std::move(arguments);
    if (is_for_object(*f)) {
        const ClassDeclaration* const from = class_of(object->type);
        const bool is_whole = is_known_whole(object);
        if (from != nullptr && from != f->of) object = to_base(object, *f->of, false);
        if (is_error(object)) return object;
        auto* const m = unit_.arena.make<MemberExpression>();
        m->object = object;
        m->member = f;
        m->type = f->type;
        m->is_qualified = is_direct;
        m->at = at;
        c->function = m;
        c->is_virtual = f->is_virtual && !is_direct && !is_whole;
    } else {
        c->function = make_.reference(f, at);
    }
    Expression* const made = called(c, type.result);
    if (is_for_object(*f) || object == nullptr || is_quiet(object)) return made;
    // (what stands before the dot of a static member is still done)
    auto* const both = unit_.arena.make<BinaryExpression>();
    both->op = BinaryOperator::Comma;
    both->left = object;
    both->right = made;
    both->type = made->type;
    both->is_lvalue = made->is_lvalue;
    both->at = at;
    return both;
}

Expression* Semantics::call_pointer(Expression* function, std::vector<Expression*> arguments, Position at) {
    if (!function->type->is_function()) function = make_.value(function);
    const Type* of = function->type.type;
    if (const auto* const p = as<PointerType>(of)) of = p->to.type;
    const auto* const type = as<FunctionType>(of);
    if (type == nullptr) return wrong(at, 2064, "term does not evaluate to a function");
    if (arguments.size() < type->parameters.size() || (arguments.size() > type->parameters.size() && !type->variadic))
        return wrong(at, arguments.size() < type->parameters.size() ? 2198 : 2197,
                     arguments.size() < type->parameters.size() ? "too few actual parameters"
                                                                : "too many actual parameters");
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        Expression*& a = arguments[i];
        if (i < type->parameters.size())
            a = convert(a, type->parameters[i], For::Argument);
        else
            a = a->type->is_class() ? convert(a, a->type.type, For::Argument) : make_.unprototyped(a);
        if (is_error(a)) return a;
    }
    // (*p)(x) is p(x)
    if (auto* const u = as<UnaryExpression>(function); u != nullptr && u->op == UnaryOperator::Dereference)
        function = u->operand;
    auto* const c = unit_.arena.make<CallExpression>();
    c->at = at;
    c->function = function;
    c->arguments = std::move(arguments);
    return called(c, type->result);
}

Expression* Semantics::call_member_pointer(MemberOfPointerExpression* function, std::vector<Expression*> arguments,
                                           Position at) {
    const auto* const pointer = static_cast<const MemberPointerType*>(function->pointer->type.type);
    const auto* const type = as<FunctionType>(pointer->to.type);
    if (type == nullptr) return wrong(at, 2064, "term does not evaluate to a function");
    if (arguments.size() < type->parameters.size() || (arguments.size() > type->parameters.size() && !type->variadic))
        return wrong(at, 2198, "wrong number of actual parameters");
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        arguments[i] = i < type->parameters.size() ? convert(arguments[i], type->parameters[i], For::Argument)
                                                   : make_.unprototyped(arguments[i]);
        if (is_error(arguments[i])) return arguments[i];
    }
    auto* const c = unit_.arena.make<CallExpression>();
    c->at = at;
    c->function = function;
    c->arguments = std::move(arguments);
    return called(c, type->result);
}

Expression* Semantics::construct(QualifiedType type, std::vector<Expression*> arguments, Position at, bool says) {
    ClassDeclaration* const c = class_of(type);
    if (complete) complete(*c);
    if (!c->is_defined) return wrong(at, 2027, "use of undefined type '" + text_of_class(*c) + "'");
    if (c->is_abstract && says)
        unit_.diagnostics.error(at, 2259,
                                "'" + text_of_class(*c) +
                                    (unit_.target.version < 900
                                         ? "' : illegal attempt to instantiate abstract class"
                                         : "' : cannot instantiate abstract class due to following members:"));
    if (arguments.empty() && needs_first_values(*c))
        return wrong(at, 2512, "'" + text_of_class(*c) + "' : no appropriate default constructor available");
    auto* const made = unit_.arena.make<ConstructExpression>();
    made->type = type.type;
    made->at = at;
    Declaration* const known = c->members != nullptr ? c->members->find(constructor_name(unit_.arena)) : nullptr;
    std::vector<Declaration*> functions;
    if (const auto* const all = as<OverloadsDeclaration>(known))
        functions = all->functions;
    else if (known != nullptr)
        functions.push_back(known);
    // Only those whose `this` leads as far as the object is; of near and far ones that do, those just for it.
    if (unit_.target.is_16() && !functions.empty()) {
        const auto drop = [&](const auto& unfit) {
            std::erase_if(functions, [&](Declaration* d) {
                const auto* const f = as<FunctionDeclaration>(d);
                return f != nullptr && !is_trivial(*f) && unfit(*f);
            });
        };
        drop([&](const FunctionDeclaration& f) { return !reaches(f, type); });
        if (functions.empty())
            return wrong(at, 2512,
                         "'" + text_of_class(*c) + "' : no appropriate " + (arguments.empty() ? "default " : "") +
                             "constructor available");
        const auto fits = [&](const Declaration* d) {
            const auto* const f = as<FunctionDeclaration>(d);
            return f != nullptr && !makes_far(*f, type);
        };
        if (std::ranges::any_of(functions, fits))
            drop([&](const FunctionDeclaration& f) {
                return makes_far(f, type) && std::ranges::any_of(functions, [&](const Declaration* d) {
                           return fits(d) && static_cast<const FunctionDeclaration*>(d)->function_type()->parameters ==
                                                 f.function_type()->parameters;
                       });
            });
    }
    if (functions.empty()) {
        if (arguments.empty()) return made;
        return wrong(at, 2512, "'" + text_of_class(*c) + "' : no appropriate constructor available");
    }
    if (arguments.empty()) {
        // (says so in its own words)
        const bool there = std::ranges::any_of(functions, [](const Declaration* d) {
            const auto* const f = as<FunctionDeclaration>(d);
            return f != nullptr && (f->parameters.empty() || f->parameters[0]->default_value != nullptr);
        });
        if (!there)
            return wrong(at, 2512, "'" + text_of_class(*c) + "' : no appropriate default constructor available");
    }
    FunctionDeclaration* const f = choose(functions, nullptr, arguments, at, nullptr, says);
    if (f == nullptr) return make_.error(at);
    check_access(*f, c, c, at);
    if (is_trivial(*f)) {
        if (arguments.empty()) {
            made->zeroes = false;
            return made;
        }
        // The bytes are copied.
        Expression* from = convert(arguments[0], parameter_for(*f, 0, arguments[0]), For::Argument);
        if (is_error(from)) return from;
        CastExpression* const value = make_.cast_node(CastKind::LvalueToValue, type.type, from);
        return value;
    }
    f->is_used |= !make_.only_measures();
    const std::vector<QualifiedType>& wanted = f->function_type()->parameters;
    const std::size_t given = arguments.size();
    for (std::size_t i = 0; i < given; ++i) {
        arguments[i] =
            i < wanted.size() ? convert(arguments[i], wanted[i], For::Argument) : make_.unprototyped(arguments[i]);
        if (is_error(arguments[i])) return arguments[i];
    }
    made->constructor = f;
    made->arguments = with_defaults(*f, std::move(arguments), given);
    return made;
}

Expression* Semantics::construct_again(Expression* object, std::vector<Expression*> arguments, Position at) {
    object = as_object(object);
    Expression* const made = construct(object->type, std::move(arguments), at);
    if (is_error(object) || is_error(made)) return is_error(object) ? object : made;
    auto* const c = as<ConstructExpression>(made);
    if (c == nullptr) { // (only bytes are copied)
        auto* const a = unit_.arena.make<AssignExpression>();
        a->to = object;
        a->value = made;
        a->type = object->type;
        a->is_lvalue = true;
        a->at = at;
        return a;
    }
    if (c->constructor == nullptr) return object;
    auto* const m = unit_.arena.make<MemberExpression>();
    m->object = object;
    m->member = c->constructor;
    m->type = c->constructor->type;
    m->is_qualified = true;
    m->at = at;
    auto* const call = unit_.arena.make<CallExpression>();
    call->function = m;
    call->arguments = std::move(c->arguments);
    call->type = unit_.types.pointer_to(object->type);
    call->at = at;
    return make_.unary(UnaryOperator::Dereference, call, at);
}

// The operators C has itself take part when a class makes itself a number or a pointer. An operand that is one
// already fits them just as it is: `object + 'c'` with an operator +(int) and an operator long can be both.
int Semantics::compare_with_built_in(const Candidate& chosen, Operator op, std::span<Expression* const> operands) {
    using enum Operator;
    struct Operand {
        FunctionDeclaration* through = nullptr;
        QualifiedType type;
    };
    const auto forms = [&](Expression* e) {
        std::vector<Operand> all;
        const auto add = [&](FunctionDeclaration* through, QualifiedType type) {
            if (const auto* const r = as<ReferenceType>(type.type)) type = r->to;
            if (const auto* const a = as<ArrayType>(type.type)) type = unit_.types.pointer_to(a->element);
            all.push_back({through, type});
        };
        if (class_of(e->type) == nullptr)
            add(nullptr, e->type);
        else
            for (FunctionDeclaration* const f : functions_to_scalars(e)) add(f, f->function_type()->result);
        return all;
    };
    const bool compares =
        op == Equal || op == NotEqual || op == Less || op == Greater || op == LessEqual || op == GreaterEqual;
    const bool takes_whole =
        op == Percent || op == Ampersand || op == Pipe || op == Caret || op == ShiftLeft || op == ShiftRight;
    const bool takes_numbers = compares || op == Plus || op == Minus || op == Star || op == Slash;
    const auto is_there = [&](const Type* a, const Type* b) {
        if (op == AndAnd || op == OrOr) return a->is_scalar() && b->is_scalar();
        if (takes_whole) return a->is_integer() && b->is_integer();
        if (takes_numbers && a->is_arithmetic() && b->is_arithmetic()) return true;
        const bool two = a->is_pointer() && b->is_pointer();
        if (op == Plus || op == Index)
            return (a->is_pointer() && b->is_integer()) || (a->is_integer() && b->is_pointer());
        if (op == Minus) return two || (a->is_pointer() && b->is_integer());
        return compares &&
               (two || (a->is_pointer() && is_null(operands[1])) || (b->is_pointer() && is_null(operands[0])));
    };
    const auto way_of = [](const Operand& one, const Operand& other) {
        if (one.through != nullptr) return Way{.fit = Fit::User, .through = one.through};
        const auto *const own = as<PointerType>(one.type.type), *const to = as<PointerType>(other.type.type);
        if (own == nullptr || to == nullptr) return Way{.fit = Fit::Exact};
        const Qualifiers &before = own->to.qualifiers, &after = to->to.qualifiers;
        return Way{.fit = Fit::Exact,
                   .adds_qualifiers =
                       (after.is_const && !before.is_const) || (after.is_volatile && !before.is_volatile)};
    };
    int worst = -1;
    for (const Operand& a : forms(operands[0]))
        for (const Operand& b : forms(operands[1]))
            if (is_there(a.type.type, b.type.type))
                worst = std::max(worst, compare(chosen, Candidate{.ways = {way_of(a, b), way_of(b, a)}}));
    return worst;
}

Expression* Semantics::operation(Operator op, std::vector<Expression*> operands, Position at) {
    if (std::ranges::any_of(operands, is_error)) return make_.error(at);
    const auto may_have = [&](const Expression* e) {
        return e->type->is_class() || (e->type->kind == TypeKind::Enum && unit_.target.version >= 1000);
    };
    if (std::ranges::none_of(operands, may_have)) return nullptr;
    const Name name = operator_name(unit_.arena, op);
    std::vector<Declaration*> functions;
    const auto add = [&](Declaration* d) {
        if (const auto* const all = as<OverloadsDeclaration>(d))
            functions.insert(functions.end(), all->functions.begin(), all->functions.end());
        else if (d != nullptr)
            functions.push_back(d);
    };
    // The members of the first operand's class.
    Expression* const first = operands[0];
    const ClassDeclaration* const c = class_of(first->type);
    FoundMember found;
    if (c != nullptr) {
        if (complete) complete(*c);
        found = find_member(*c, name);
        add(found.declaration);
    }
    const std::size_t members = functions.size();
    const bool only_members =
        op == Operator::Assign || op == Operator::Call || op == Operator::Index || op == Operator::Arrow;
    if (!only_members && functions_in_sight)
        for (Declaration* d : functions_in_sight(name)) add(d);
    if (functions.empty()) return nullptr;
    // A member has one argument less: the two kinds are compared as if it were written outside.
    std::vector<Expression*> rest(operands.begin() + 1, operands.end());
    Expression* const object = c != nullptr ? as_object(first) : nullptr;
    std::vector<Declaration*> outside(functions.begin() + static_cast<std::ptrdiff_t>(members), functions.end());
    functions.resize(members);
    FunctionDeclaration* const inner =
        functions.empty() ? nullptr : choose(functions, object, rest, at, nullptr, outside.empty() && only_members);
    FunctionDeclaration* const outer =
        outside.empty() ? nullptr : choose(outside, nullptr, operands, at, nullptr, false);
    if (inner == nullptr && outer == nullptr) return only_members && c != nullptr ? make_.error(at) : nullptr;
    Candidate a{.function = inner, .ways = {}}, b{.function = outer, .ways = {}};
    if (inner != nullptr) {
        a.ways.push_back(way_of_object(object, *inner));
        for (std::size_t i = 0; i < std::min(rest.size(), inner->function_type()->parameters.size()); ++i)
            a.ways.push_back(way(rest[i], parameter_for(*inner, i, rest[i])));
    }
    if (outer != nullptr) {
        b.from_template = outer->made_from != nullptr;
        for (std::size_t i = 0; i < std::min(operands.size(), outer->function_type()->parameters.size()); ++i)
            b.ways.push_back(way(operands[i], outer->function_type()->parameters[i]));
    }
    const auto similar = [&](const FunctionDeclaration& f) {
        return wrong(at, 2666, std::format("'{}' : 2 overloads have similar conversions", name_of(f)));
    };
    const int order = inner == nullptr ? 1 : outer == nullptr ? -1 : compare(a, b);
    if (order == 0) return similar(*inner);
    const bool takes_inner = order < 0;
    if (operands.size() == 2) {
        const int with_built_in = compare_with_built_in(takes_inner ? a : b, op, operands);
        if (with_built_in == 0) return similar(takes_inner ? *inner : *outer);
        if (with_built_in > 0) return nullptr;
    }
    if (!takes_inner) return call(outer, nullptr, operands, at);
    check_access(*inner, found.in, c, at);
    if (op == Operator::Assign && is_trivial(*inner)) {
        Expression* const from = convert(rest[0], parameter_for(*inner, 0, rest[0]), For::Assignment);
        if (is_error(from)) return from;
        auto* const made = unit_.arena.make<AssignExpression>();
        made->to = object;
        made->value = make_.cast_node(CastKind::LvalueToValue, object->type.type, from);
        made->type = object->type.type;
        made->at = at;
        return made;
    }
    return call(inner, object, std::move(rest), at);
}

// ---- members

Expression* Semantics::this_object(Position at) {
    const FunctionDeclaration* const f = function();
    if (f == nullptr || f->of == nullptr || f->is_static_member || f->op == Operator::New || f->op == Operator::Delete)
        return nullptr;
    QualifiedType self = f->of->type;
    self.qualifiers.is_const = f->function_type()->of_this.is_const;
    self.qualifiers.is_volatile = f->function_type()->of_this.is_volatile;
    self.qualifiers.distance = f->function_type()->of_this.distance;
    auto* const t = unit_.arena.make<ThisExpression>();
    t->type = unit_.types.pointer_to(self);
    t->at = at;
    return make_.unary(UnaryOperator::Dereference, t, at);
}

Expression* Semantics::field(Expression* object, FieldDeclaration* f, const ClassDeclaration* found_in, Position at) {
    const std::vector<FieldDeclaration*> way =
        found_in != nullptr ? way_to_field(*found_in, *f) : std::vector<FieldDeclaration*>{f};
    for (FieldDeclaration* one : way) {
        auto* const m = unit_.arena.make<MemberExpression>();
        m->object = object;
        m->member = one;
        m->at = at;
        const auto* const r = as<ReferenceType>(one->type.type);
        m->is_lvalue = r != nullptr || object->is_lvalue;
        m->type = r != nullptr ? r->to : one->type;
        if (r == nullptr) {
            Qualifiers& q = m->type.qualifiers;
            const Qualifiers& outer = object->type.qualifiers;
            q.is_const |= outer.is_const && !mutables_.contains(one);
            q.is_volatile |= outer.is_volatile;
            q.is_unaligned |= outer.is_unaligned;
            q.distance = outer.distance;
            q.based = outer.based;
        }
        object = m;
    }
    return object;
}

Expression* Semantics::member(Expression* object, Declaration* d, const ClassDeclaration* found_in, Position at,
                              bool is_qualified) {
    d->is_used = true;
    if (object != nullptr && !object->type->is_function()) object = as_object(object);
    const ClassDeclaration* const object_of = object != nullptr ? class_of(object->type) : nullptr;
    if (auto* const f = as<FieldDeclaration>(d)) {
        check_access(*f, found_in, object_of, at);
        if (object == nullptr) {
            auto* const p = unit_.arena.make<PointerToMemberExpression>();
            p->member = f;
            p->type = unit_.types.member_pointer(found_in->type, f->type);
            p->at = at;
            return p;
        }
        if (object_of != nullptr && found_in != nullptr && object_of != found_in)
            object = to_base(object, *found_in, false);
        return is_error(object) ? object : field(object, f, found_in, at);
    }
    if (d->kind == DeclarationKind::Overloads || d->kind == DeclarationKind::Template) {
        auto* const o = unit_.arena.make<OverloadedExpression>();
        o->functions = as<OverloadsDeclaration>(d);
        if (o->functions == nullptr) {
            o->functions = unit_.arena.make<OverloadsDeclaration>();
            o->functions->name = d->name;
            o->functions->functions = {d};
        }
        o->object = object;
        o->type = unit_.types.basic(TypeKind::Void);
        if (is_qualified) direct_.insert(o);
        o->at = at;
        return o;
    }
    if (auto* const f = as<FunctionDeclaration>(d); f != nullptr && is_for_object(*f)) {
        if (object == nullptr) {
            check_access(*f, found_in, found_in, at);
            f->is_used = true;
            auto* const p = unit_.arena.make<PointerToMemberExpression>();
            p->member = f;
            p->type = unit_.types.member_pointer(f->of->type, f->type);
            p->at = at;
            return p;
        }
        auto* const m = unit_.arena.make<MemberExpression>();
        m->object = object;
        m->member = f;
        m->type = f->type;
        m->is_qualified = is_qualified;
        m->at = at;
        return m;
    }
    check_access(*d, found_in, object_of, at);
    Expression* const made = make_.reference(d, at);
    if (const auto* const r = as<ReferenceType>(made->type.type)) {
        made->type = r->to;
        made->is_lvalue = !r->to->is_function();
    }
    return made;
}

} // namespace cb::build::front::cplusplus
