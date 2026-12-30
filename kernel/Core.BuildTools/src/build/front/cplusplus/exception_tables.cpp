// Exceptions and run-time type information (see lowering.hpp): the states a function goes through, its handlers and the
// tables the library reads. The library finds in a function's table what is to be destroyed in each state, and which
// handlers there are for a range of states.
#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/lowering.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front::cplusplus {

namespace {

constexpr std::int64_t kFunctionInformation = 0x19930520;

// A class in an object of another, by the way it is reached.
struct Met {
    const ClassDeclaration* type = nullptr;
    decorated::BasePlace place;
    std::uint32_t offset = 0; // in an object of just the whole class
    bool is_accessible = true;
    bool is_virtual = false; // itself, not only in one that is
    std::size_t below = 0;   // the bases it has
};

// The class itself and all its bases, depth first, a virtual one each time.
void meet(const ClassDeclaration& whole, const Met& here, const Target& target, std::vector<Met>& out) {
    const std::size_t at = out.size();
    out.push_back(here);
    for (const BaseClass& b : here.type->bases) {
        Met next = here;
        next.type = class_of(b.type);
        next.is_accessible = here.is_accessible && b.access != Access::Private && b.access != Access::Protected;
        next.is_virtual = b.is_virtual;
        if (b.is_virtual) {
            const auto v = std::ranges::find(whole.virtual_bases, next.type, &VirtualBasePlace::type);
            next.place = {0,
                          static_cast<std::int32_t>(virtual_base_pointer(whole).value_or(VirtualBasePointer{}).offset),
                          static_cast<std::int32_t>(v - whole.virtual_bases.begin() + 1) * target.int_size()};
            next.offset = v->offset;
        } else {
            next.place.member += static_cast<std::int32_t>(b.offset);
            next.offset += b.offset;
        }
        meet(whole, next, target, out);
    }
    out[at].below = out.size() - at - 1;
}
std::vector<Met> all_met(const ClassDeclaration& c, const Target& target) {
    std::vector<Met> out;
    meet(c, {.type = &c, .place = {}}, target, out);
    return out;
}

} // namespace

// ---- states

int Lowering::new_state(int to, Statement* action) {
    Now::State s{.to = to};
    if (now_.frame == nullptr) now_.frame = unit_.arena.make<CppFrame>();
    if (action != nullptr) {
        s.cleanup = static_cast<int>(now_.frame->cleanups.size());
        auto* const body = as<CompoundStatement>(action);
        now_.frame->cleanups.push_back(body != nullptr ? body : c_.compound({action}));
        now_.has_frame = true;
    }
    now_.states.push_back(s);
    return static_cast<int>(now_.states.size()) - 1;
}

void Lowering::enter(int state, Statements& out) {
    const int before = std::exchange(now_.state, state);
    if (before == state) return;
    auto* const e = unit_.arena.make<StateExpression>();
    e->type = c_.basic(TypeKind::Void);
    e->at = c_.at_;
    e->state = state;
    e->is_whole = before < 0 || state < 0 || before > 255 || state > 255;
    auto* const s = static_cast<ExpressionStatement*>(c_.statement(e));
    now_.state_changes.push_back(s);
    out.push_back(s);
}

void Lowering::try_statement(TryCatchStatement* s, Statements& out) {
    // (without /GX it is caught, too: only the objects on the way are not destroyed)
    if (now_.has_structured) {
        now_.is_mixed = true;
        unit_.diagnostics.error(s->at, 2713, "Only one form of exception handling permitted per function");
    }
    const int before = now_.state;
    Now::Try made;
    made.low = new_state(before, nullptr);
    now_.has_frame = true;
    enter(made.low, out);
    compound(s->body, out);
    made.high = static_cast<int>(now_.states.size()) - 1;
    LabelDeclaration* const after = new_label("$after");
    const int region = now_.region;
    for (CatchClause& clause : s->clauses) {
        c_.at_ = clause.at;
        const int number = static_cast<int>(now_.frame->handlers.size());
        now_.frame->handlers.push_back({});
        const std::size_t depth = now_.objects.size(), tries = now_.tries.size();
        now_.regions.push_back(
            {.outer = region, .objects = depth, .state = before, .block = clause.handler, .behind = {}});
        now_.region = static_cast<int>(now_.regions.size()) - 1;
        const std::size_t here = static_cast<std::size_t>(now_.region);
        now_.state = -2;
        Statements inside;
        now_.blocks.push_back(clause.handler);
        enter(new_state(before, nullptr), inside);
        if (VariableDeclaration* const v = clause.variable) {
            locals_.push_back(v);
            const Again place = [this, v] { return c_.address(c_.name(v)); };
            if (v->name != nullptr || has_destructor(v->type)) inside.push_back(c_.statement(place()));
            if (v->type->is_class() && has_destructor(v->type))
                add_object({.place = place, .type = v->type.type}, inside);
        }
        for (Statement* const one : clause.handler->statements) statement(one, inside);
        c_.at_ = clause.handler->end;
        leave_block(depth, inside);
        now_.blocks.pop_back();
        auto* const end = unit_.arena.make<EndCatchStatement>();
        end->at = c_.at_;
        end->target = after;
        inside.push_back(end);
        inside.insert(inside.end(), now_.regions[here].behind.begin(), now_.regions[here].behind.end());
        clause.handler->statements = std::move(inside);
        now_.region = region;
        now_.frame->handlers[static_cast<std::size_t>(number)] = {clause.handler, now_.tries.size() > tries};
        made.clauses.push_back(clause);
        made.handlers.push_back(number);
    }
    made.handlers_high = static_cast<int>(now_.states.size()) - 1;
    // (the tries in a try come before it)
    now_.tries.push_back(std::move(made));
    out.push_back(label(after));
    now_.state = -2;
    enter(before, out);
}

void Lowering::structured_try(Position at) {
    now_.has_structured = true;
    if (!now_.tries.empty())
        unit_.diagnostics.error(at, 2713, "Only one form of exception handling permitted per function");
}

// longjmp destroys what was made after its setjmp, when that was told the state and the function's table. In the place that setjmp fills stands who
// was told; so a function that has nothing to say has to say so, or longjmp takes what another call left there.
void Lowering::tell_return_places(VariableDeclaration* table) {
    if (unit_.target.version < 900) return;
    const Type* const number = c_.word();
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    constexpr std::int64_t kMark = 32;
    for (const auto& [call, state] : now_.return_places) {
        if (table == nullptr && now_.has_structured) { // (_setjmp finds the state of a __try itself, but does not write the mark)
            Expression* first = nullptr;
            const Again place = c_.once(call->arguments[0], first);
            Expression* const cleared = c_.assign(c_.part(place(), kMark, number), c_.number(0));
            call->arguments[0] = c_.comma(c_.comma(first, cleared), place());
            continue;
        }
        std::vector<Expression*> arguments{c_.pointer(call->arguments[0], address), c_.number(0)};
        if (table != nullptr) {
            FunctionDeclaration* const unwind =
                library_function("__CxxLongjmpUnwind", c_.basic(TypeKind::Void), {address}, Convention::Stdcall);
            arguments = {arguments[0], c_.number(3), c_.pointer(c_.address_of(unwind), address), c_.number(state),
                         c_.pointer(c_.address(c_.name(table)), address)};
        }
        FunctionDeclaration*& jump = own_functions_["_setjmp3"];
        if (jump == nullptr) {
            FunctionType type;
            type.result = call->type.type;
            type.parameters = {address, number};
            type.variadic = true;
            type.convention = Convention::Cdecl;
            jump = outside_function("_setjmp3", type);
            jump->link_name = unit_.arena.name(object_name(unit_, *jump));
        }
        const auto* const told = static_cast<const CallExpression*>(c_.call(jump, arguments));
        call->function = told->function;
        call->arguments = told->arguments;
    }
}

void Lowering::finish_frame(FunctionDeclaration& f) {
    if (now_.has_frame && now_.has_structured && !now_.is_mixed && unit_.target.exceptions)
        unit_.diagnostics.error(f.body != nullptr ? f.body->end : f.at, 2712,
                                "Cannot use __try in functions that require object unwinding");
    if (!now_.has_frame) {
        for (ExpressionStatement* const s : now_.state_changes) s->expression = c_.nothing();
        tell_return_places(nullptr);
        return;
    }
    CppFrame& frame = *now_.frame;
    const Type* const number = c_.word();
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    const std::string own = std::to_string(c_.next_order());
    const auto place = [&](FramePlaceExpression::Of of, int index, const VariableDeclaration* local, const Type* type) {
        auto* const e = unit_.arena.make<FramePlaceExpression>();
        e->type = type;
        e->at = f.at;
        e->of = of;
        e->function = &f;
        e->index = index;
        e->local = local;
        return e;
    };
    // One static record or array of them.
    const auto records = [&](const std::string& name, const std::vector<QualifiedType>& members,
                             const std::vector<std::vector<Expression*>>& all) {
        ClassDeclaration* const r = c_.record(name, members);
        Qualifiers constant;
        constant.is_const = true;
        VariableDeclaration* const v =
            c_.data(name + own, unit_.types.array_of({r->type, constant}, static_cast<std::uint32_t>(all.size())));
        v->storage = Storage::Static;
        if (unit_.target.version >= 1000) v->segment = unit_.arena.name(".xdata$x");
        v->initializer = unit_.arena.make<Initializer>();
        v->initializer->kind = Initializer::Kind::List;
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto* const one = unit_.arena.make<Initializer>();
            one->kind = Initializer::Kind::List;
            for (std::size_t n = 0; n < all[i].size(); ++n)
                one->elements.push_back({static_cast<std::uint32_t>(n), CNodes::field(r->type, n), first(all[i][n])});
            v->initializer->elements.push_back({static_cast<std::uint32_t>(i), nullptr, one});
        }
        known_.insert(v);
        done_.insert(v);
        made_.push_back(v);
        frame.parts.push_back(v);
        return v;
    };
    const auto at_start = [&](VariableDeclaration* v) { return c_.pointer(c_.address(c_.name(v)), address); };
    const auto none = [&] { return c_.pointer(c_.number(0), address); };

    std::vector<std::vector<Expression*>> states;
    for (const Now::State& s : now_.states)
        states.push_back(
            {c_.number(s.to),
             s.cleanup < 0 ? none() : place(FramePlaceExpression::Of::Cleanup, s.cleanup, nullptr, address)});
    VariableDeclaration* const unwinding = records("$unwind", {number, address}, states);
    std::vector<std::vector<Expression*>> tries;
    for (const Now::Try& t : now_.tries) {
        std::vector<std::vector<Expression*>> handlers;
        for (std::size_t i = 0; i < t.clauses.size(); ++i) {
            const CatchClause& clause = t.clauses[i];
            std::int64_t flags = 0;
            Expression *type = none(), *object = c_.number(0);
            if (const VariableDeclaration* const v = clause.variable) {
                QualifiedType caught = v->type;
                if (const auto* const r = as<ReferenceType>(caught.type)) {
                    caught = r->to;
                    flags = 8;
                }
                // (of a pointer it matters what it points to; of a value of its own nothing does)
                Qualifiers how = flags != 0 ? caught.qualifiers : Qualifiers{};
                if (const auto* const pointer = as<PointerType>(caught.type)) {
                    how = pointer->to.qualifiers;
                    caught = without_qualifiers(*pointer);
                }
                flags |= (how.is_const ? 1 : 0) | (how.is_volatile ? 2 : 0);
                type = at_start(type_descriptor(caught.type));
                if (v->name != nullptr || has_destructor(v->type))
                    object = place(FramePlaceExpression::Of::Local, 0, v, number);
            }
            handlers.push_back({c_.number(flags), type, object,
                                place(FramePlaceExpression::Of::Handler, t.handlers[i], nullptr, address)});
        }
        VariableDeclaration* const all =
            records("$handlers" + std::to_string(tries.size()) + "_", {number, address, number, address}, handlers);
        tries.push_back({c_.number(t.low), c_.number(t.high), c_.number(t.handlers_high),
                         c_.number(static_cast<std::int64_t>(t.clauses.size())), at_start(all)});
    }
    Expression* const try_map =
        tries.empty() ? none() : at_start(records("$tries", {number, number, number, number, address}, tries));
    frame.table = records(
        "$function", {number, number, address, number, address, number, address},
        {{c_.number(kFunctionInformation), c_.number(static_cast<std::int64_t>(states.size())), at_start(unwinding),
          c_.number(static_cast<std::int64_t>(tries.size())), try_map, c_.number(0), none()}});
    tell_return_places(frame.table);
    f.frame = &frame;
}

// ---- what is thrown

// The same pointer to what can be changed: const and volatile are told apart by a number, not by the type's name.
QualifiedType Lowering::without_qualifiers(const PointerType& pointer) {
    QualifiedType to = pointer.to;
    to.qualifiers.is_const = to.qualifiers.is_volatile = false;
    return c_.pointer_to(to);
}

VariableDeclaration* Lowering::type_descriptor(QualifiedType type) {
    type.qualifiers = {};
    const decorated::TypeRef named = names_.type(type);
    const std::string name = decorated::type_descriptor_name(named, names_.compiler());
    if (const auto known = own_data_.find(name); known != own_data_.end()) return known->second;
    std::string text = decorated::kept_type_name(named, names_.compiler());
    text.push_back('\0');
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    const Type* const bytes = unit_.types.array_of(c_.basic(TypeKind::Char), static_cast<std::uint32_t>(text.size()));
    ClassDeclaration* const r = c_.record("$R0" + std::to_string(text.size()), {address, address, bytes});
    VariableDeclaration* const v = own_data(name, r->type);
    v->attributes.is_common = true;
    Expression* table = c_.pointer(c_.number(0), address);
    if (unit_.target.version >= 1000) {
        // (the class type_info is the library's)
        VariableDeclaration* const its = c_.data("??_7type_info@@6B@", c_.word());
        VariableDeclaration*& known = own_data_[*its->name];
        if (known == nullptr) {
            known = its;
            known->is_defined = false;
            known->storage = Storage::Extern;
            known_.insert(its);
        }
        table = c_.pointer(c_.address(c_.name(known)), address);
    }
    auto* const characters = unit_.arena.make<TextExpression>();
    characters->type = bytes;
    characters->bytes = text;
    v->initializer = unit_.arena.make<Initializer>();
    v->initializer->kind = Initializer::Kind::List;
    v->initializer->elements = {{0, CNodes::field(r->type, 0), first(table)},
                                {1, CNodes::field(r->type, 1), first(c_.pointer(c_.number(0), address))},
                                {2, CNodes::field(r->type, 2), first(characters)}};
    return v;
}

VariableDeclaration* Lowering::throw_information(QualifiedType type) {
    type.qualifiers = {};
    const Type* const number = c_.word();
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    const auto none = [&] { return c_.pointer(c_.number(0), address); };
    const auto at_start = [&](VariableDeclaration* v) { return c_.pointer(c_.address(c_.name(v)), address); };
    const auto record = [&](const std::string& name, const std::vector<QualifiedType>& members,
                            const std::vector<Expression*>& values) {
        VariableDeclaration*& known = own_data_[name];
        if (known != nullptr) return known;
        ClassDeclaration* const r = c_.record("$T" + std::to_string(members.size()), members);
        VariableDeclaration* const v = c_.data(name, r->type);
        known = v;
        v->type.qualifiers.is_const = unit_.target.version >= 1000;
        v->attributes.is_common = true;
        if (unit_.target.version >= 1000) v->segment = unit_.arena.name(".xdata$x");
        v->initializer = unit_.arena.make<Initializer>();
        v->initializer->kind = Initializer::Kind::List;
        for (std::size_t i = 0; i < values.size(); ++i)
            v->initializer->elements.push_back(
                {static_cast<std::uint32_t>(i), CNodes::field(r->type, i), first(values[i])});
        known_.insert(v);
        done_.insert(v);
        made_.push_back(v);
        return v;
    };
    struct Catchable {
        QualifiedType type;
        decorated::BasePlace place;
        std::int64_t flags = 0;
        const ClassDeclaration* copied = nullptr;
    };
    std::vector<Catchable> all;
    const auto* const pointer = as<PointerType>(type.type);
    const QualifiedType pointed = pointer != nullptr ? pointer->to : QualifiedType();
    const ClassDeclaration* const c = class_of(pointer != nullptr ? pointed : type);
    if (c != nullptr && c->is_defined) {
        std::vector<Met> met = all_met(*c, unit_.target);
        std::vector<Met> kept;
        std::set<const ClassDeclaration*> twice;
        for (std::size_t i = 0; i < met.size(); ++i) {
            const Met& m = met[i];
            if (!m.is_accessible) continue;
            const auto same = std::ranges::find(kept, m.type, &Met::type);
            if (same != kept.end() || twice.contains(m.type)) {
                if (same != kept.end() && !(same->place == m.place)) {
                    kept.erase(same);
                    twice.insert(m.type);
                }
                i += m.below;
                continue;
            }
            kept.push_back(m);
        }
        for (const Met& m : kept) {
            Catchable one;
            const std::int64_t with_virtual_bases = m.type->virtual_bases.empty() ? 0 : 4;
            if (pointer != nullptr) {
                QualifiedType to = m.type->type;
                one = {c_.pointer_to(to), m.place, 1 | with_virtual_bases, nullptr};
            } else {
                one = {m.type->type, m.place, with_virtual_bases, m.type};
            }
            all.push_back(one);
        }
    } else {
        QualifiedType plain = type;
        if (pointer != nullptr) plain = without_qualifiers(*pointer);
        all.push_back({plain, {}, 1, nullptr});
    }
    // Any pointer is caught as void * as well.
    if (pointer != nullptr && (!pointed->is_function() || unit_.target.version >= 1000))
        all.push_back({address, {}, 1, nullptr});
    std::vector<Expression*> list{c_.number(static_cast<std::int64_t>(all.size()))};
    std::vector<QualifiedType> members{number};
    for (const Catchable& one : all) {
        using decorated::Copying;
        Copying copying = Copying::Bytes;
        Expression* copy = none();
        const std::uint32_t size = unit_.types.size_of(one.type);
        if (one.copied != nullptr) {
            FunctionDeclaration* f = copy_constructor_of(*one.copied);
            if (f != nullptr && !is_trivial(*f)) {
                copying = f->function_type()->parameters.size() == 1 ? Copying::Constructor : Copying::Closure;
                if (copying == Copying::Closure)
                    f = closure(*f, true);
                else
                    need(*f);
                copy = address_in(*f, address);
            }
        }
        const std::string name =
            decorated::catchable_type_name(names_.type(one.type), size, one.place, copying, names_.compiler());
        VariableDeclaration* const v =
            record(name, {number, address, number, number, number, number, address},
                   {c_.number(one.flags), at_start(type_descriptor(one.type)), c_.number(one.place.member),
                    c_.number(one.place.table), c_.number(one.place.entry), c_.number(size), copy});
        list.push_back(at_start(v));
        members.push_back(address);
    }
    QualifiedType thrown = type;
    if (pointer != nullptr) thrown = without_qualifiers(*pointer);
    const decorated::TypeRef named = names_.type(thrown);
    VariableDeclaration* const catchable =
        record(decorated::catchable_types_name(named, all.size(), names_.compiler()), members, list);
    Expression* gone = none();
    if (pointer == nullptr && c != nullptr)
        if (FunctionDeclaration* d = destructor_of(*c)) {
            if (!c->virtual_bases.empty())
                d = whole_destructor(*c);
            else
                need(*d);
            gone = address_in(*d, address);
        }
    const decorated::Qualifiers how{.constant = pointed ? pointed.qualifiers.is_const : false,
                                    .changing = pointed ? pointed.qualifiers.is_volatile : false};
    return record(decorated::throw_record_name(named, all.size(), how, names_.compiler()),
                  {number, address, address, address},
                  {c_.number((how.constant ? 1 : 0) | (how.changing ? 2 : 0)), gone, none(), at_start(catchable)});
}

Expression* Lowering::thrown(ThrowExpression* e) {
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    FunctionDeclaration* const f =
        library_function("_CxxThrowException", c_.basic(TypeKind::Void), {address, address}, Convention::Stdcall);
    if (e->value == nullptr) return c_.call(f, {c_.pointer(c_.number(0), address), c_.pointer(c_.number(0), address)});
    // (the library destroys the object when it was handled)
    const QualifiedType type = e->value->type.type;
    VariableDeclaration* const v = c_.temporary(type);
    Expression* const made = put([this, v] { return c_.address(c_.name(v)); }, type, e->value);
    VariableDeclaration* const what = throw_information(type);
    return c_.comma(made, c_.call(f, {c_.pointer(c_.address(c_.name(v)), address),
                                      c_.pointer(c_.address(c_.name(what)), address)}));
}

// ---- run-time type information

VariableDeclaration* Lowering::object_locator(const ClassDeclaration& c, const VirtualTable& t) {
    const std::string name = decorated::object_locator_name(names_.name(c), names_.names(t.name));
    if (const auto known = own_data_.find(name); known != own_data_.end()) return known->second;
    const Type* const number = c_.word();
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    const auto at_start = [&](VariableDeclaration* v) { return c_.pointer(c_.address(c_.name(v)), address); };
    const auto record = [&](const std::string& own, const std::vector<QualifiedType>& members,
                            const std::vector<Expression*>& values) {
        VariableDeclaration*& known = own_data_[own];
        if (known != nullptr) return known;
        ClassDeclaration* const r = c_.record("$T" + std::to_string(members.size()), members);
        VariableDeclaration* const v = c_.data(own, r->type);
        known = v;
        v->type.qualifiers.is_const = true;
        v->attributes.is_common = true;
        v->initializer = unit_.arena.make<Initializer>();
        v->initializer->kind = Initializer::Kind::List;
        for (std::size_t i = 0; i < values.size(); ++i)
            v->initializer->elements.push_back(
                {static_cast<std::uint32_t>(i), CNodes::field(r->type, i), first(values[i])});
        known_.insert(v);
        done_.insert(v);
        made_.push_back(v);
        return v;
    };
    const std::vector<Met> met = all_met(c, unit_.target);
    const auto is_ambiguous = [&](const Met& m) {
        return std::ranges::any_of(met,
                                   [&](const Met& other) { return other.type == m.type && other.offset != m.offset; });
    };
    std::vector<Expression*> list;
    std::vector<QualifiedType> members;
    bool any_ambiguous = false;
    for (const Met& m : met) {
        std::uint32_t attributes = m.is_virtual ? 0x10 : 0;
        if (!m.is_accessible) attributes |= 0x9;
        if (is_ambiguous(m)) attributes |= 0x2;
        any_ambiguous |= is_ambiguous(m);
        const std::string own = decorated::base_class_descriptor_name(names_.name(*m.type), m.place, attributes);
        VariableDeclaration* const v = record(
            own, {address, number, number, number, number, number},
            {at_start(type_descriptor(m.type->type)), c_.number(static_cast<std::int64_t>(m.below)),
             c_.number(m.place.member), c_.number(m.place.table), c_.number(m.place.entry), c_.number(attributes)});
        list.push_back(at_start(v));
        members.push_back(address);
    }
    const auto has_several = [&](const auto& self, const ClassDeclaration& of) -> bool {
        return of.bases.size() > 1 ||
               std::ranges::any_of(of.bases, [&](const BaseClass& b) { return self(self, *class_of(b.type)); });
    };
    const std::int64_t attributes =
        (has_several(has_several, c) ? 1 : 0) | (c.virtual_bases.empty() ? 0 : 2) | (any_ambiguous ? 4 : 0);
    VariableDeclaration* const bases = record(decorated::base_class_array_name(names_.name(c)), members, list);
    VariableDeclaration* const hierarchy = record(
        decorated::class_hierarchy_name(names_.name(c)), {number, number, number, address},
        {c_.number(0), c_.number(attributes), c_.number(static_cast<std::int64_t>(met.size())), at_start(bases)});
    // (where the word is that says how far a virtual base has moved while the object is made; 0: there is none)
    std::int64_t displacement = 0;
    for (const VirtualBasePlace& v : c.virtual_bases)
        if (v.has_displacement && of_whole(c, t.offset).in == v.type)
            displacement = t.offset - v.offset + unit_.target.int_size();
    return record(name, {number, number, number, address, address},
                  {c_.number(0), c_.number(t.offset), c_.number(displacement), at_start(type_descriptor(c.type)),
                   at_start(hierarchy)});
}

Lowering::TablePlace Lowering::table_place(Expression* object, const ClassDeclaration& c) {
    const Type* const number = c_.basic(TypeKind::Long);
    const std::vector<VirtualTable> tables = virtual_tables(c, unit_.target);
    const Place at = tables.empty() ? Place{} : of_whole(c, tables[0].offset);
    if (at == Place{}) return {nullptr, object, c_.number(0, number)};
    TablePlace made;
    const Again self = c_.once(object, made.before);
    Expression* distance = c_.number(at.offset);
    if (at.in != nullptr) distance = c_.binary(BinaryOperator::Add, virtual_base_distance(self, c, *at.in), distance);
    Expression* first = nullptr;
    const Again far = c_.once(c_.choose(self(), distance, c_.number(0), c_.word()), first);
    made.before = c_.comma(made.before, first);
    made.pointer = c_.plus(self(), far());
    made.distance = means_.make().cast_node(CastKind::Integer, number, far());
    return made;
}

Expression* Lowering::type_id(TypeIdExpression* e) {
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    Expression* found = nullptr;
    const ClassDeclaration* const c = e->expression != nullptr ? class_of(e->expression->type) : nullptr;
    if (c != nullptr && c->has_virtual_functions && e->expression->is_lvalue) {
        const TablePlace table = table_place(c_.address(place(e->expression)), *c);
        found = c_.comma(table.before, library_call("__RTtypeid", {c_.pointer(table.pointer, address)}, address));
    } else
        found = c_.pointer(c_.address(c_.name(type_descriptor(e->expression != nullptr ? e->expression->type : e->of))),
                           address);
    return c_.at(c_.pointer(found, c_.pointer_to(e->type)));
}

Expression* Lowering::dynamic_cast_of(CastExpression* e) {
    const Type* const address = c_.pointer_to(c_.basic(TypeKind::Void));
    const bool is_reference = e->is_lvalue;
    Expression* const object = is_reference ? c_.address(place(e->operand)) : value(e->operand);
    const ClassDeclaration& from =
        *class_of(is_reference ? e->operand->type : static_cast<const PointerType*>(e->operand->type.type)->to);
    const QualifiedType to = is_reference ? e->type : static_cast<const PointerType*>(e->type.type)->to;
    const Type* const result = is_reference ? c_.pointer_to(to) : e->type.type;
    const TablePlace table = table_place(object, from);
    if (to->is_void())
        return c_.comma(
            table.before,
            c_.pointer(library_call("__RTCastToVoid", {c_.pointer(table.pointer, address)}, address), result));
    const auto descriptor = [&](QualifiedType t) {
        return c_.pointer(c_.address(c_.name(type_descriptor(t))), address);
    };
    Expression* const found = library_call("__RTDynamicCast",
                                           {c_.pointer(table.pointer, address), table.distance, descriptor(from.type),
                                            descriptor(to.type), c_.number(is_reference ? 1 : 0)},
                                           address);
    Expression* const made = c_.comma(table.before, c_.pointer(found, result));
    return is_reference ? c_.at(made) : made;
}

} // namespace cb::build::front::cplusplus
