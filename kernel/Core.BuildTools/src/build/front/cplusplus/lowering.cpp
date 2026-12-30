// The functions of C++ and their statements made C's (see lowering.hpp).
#include "build/front/cplusplus/lowering.hpp"

#include <algorithm>
#include <ranges>
#include <stdexcept>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/tree_walk.hpp"
#include "build/front/known_value.hpp"

namespace cb::build::front::cplusplus {

namespace {

// Whether an exception can come out of it: something is called, or thrown.
bool may_throw(const Expression* e) {
    bool found = false;
    const std::function<void(Expression*&)> look = [&](Expression*& part) {
        switch (part->kind) {
        case ExpressionKind::Call:
        case ExpressionKind::Construct:
        case ExpressionKind::New:
        case ExpressionKind::Delete:
        case ExpressionKind::Throw:
        case ExpressionKind::Temporary:
        case ExpressionKind::TypeId: found = true; break;
        case ExpressionKind::Cast: found |= static_cast<const CastExpression*>(part)->cast == CastKind::Dynamic; break;
        default: break;
        }
        if (!found) for_each_part(*part, look);
    };
    auto* whole = const_cast<Expression*>(e);
    look(whole);
    return found;
}

} // namespace

// An object made for the function that is called, which destroys it.
bool is_object_argument(const Expression* e) {
    if (e->is_lvalue || !e->type || !e->type->is_class()) return false;
    if (const auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::LvalueToValue) return false;
    const ClassDeclaration* const c = class_of(e->type);
    return c != nullptr && destructor_of(*c) != nullptr;
}

// Whether such an object is there already while something else is worked out that may throw.
bool are_arguments_guarded(const std::vector<Expression*>& arguments, const Expression* function) {
    if (std::ranges::none_of(arguments, is_object_argument)) return false;
    return std::ranges::count_if(arguments, may_throw) + (function != nullptr && may_throw(function) ? 1 : 0) > 1;
}

namespace {

// An expression among a statement's own (not those of the statements in it) for which something is to be undone.
bool needs_guards(const Expression* e) {
    bool found = false;
    const std::function<void(Expression*&)> look = [&](Expression*& part) {
        if (const auto* const t = as<TemporaryExpression>(part))
            found |= t->destructor != nullptr && t->kept_by == nullptr;
        if (const auto* const n = as<NewExpression>(part)) found |= n->release != nullptr && n->value != nullptr;
        if (part->type && part->type->is_class() && !part->is_lvalue && part->kind == ExpressionKind::Call)
            found |= class_of(part->type) != nullptr && destructor_of(*class_of(part->type)) != nullptr;
        if (const auto* const c = as<CallExpression>(part)) found |= are_arguments_guarded(c->arguments, c->function);
        if (const auto* const c = as<ConstructExpression>(part)) found |= are_arguments_guarded(c->arguments, nullptr);
        if (!found) for_each_part(*part, look);
    };
    if (e != nullptr) {
        auto* whole = const_cast<Expression*>(e);
        look(whole);
    }
    return found;
}
bool needs_guards(const Initializer* i) {
    if (i == nullptr) return false;
    if (i->kind == Initializer::Kind::Value) return needs_guards(i->value);
    return std::ranges::any_of(i->elements, [](const Initializer::Element& e) { return needs_guards(e.value); });
}
bool needs_guards(const Statement* s) {
    switch (s->kind) {
    case StatementKind::Expression: return needs_guards(static_cast<const ExpressionStatement*>(s)->expression);
    case StatementKind::If: return needs_guards(static_cast<const IfStatement*>(s)->test);
    case StatementKind::While:
    case StatementKind::DoWhile: return needs_guards(static_cast<const WhileStatement*>(s)->test);
    case StatementKind::For: {
        const auto* const f = static_cast<const ForStatement*>(s);
        return needs_guards(f->test) || needs_guards(f->step);
    }
    case StatementKind::Switch: return needs_guards(static_cast<const SwitchStatement*>(s)->value);
    case StatementKind::Return: return needs_guards(static_cast<const ReturnStatement*>(s)->value);
    default: return false;
    }
}

} // namespace

// ---- how functions are called

bool Lowering::is_by_hidden_pointer(QualifiedType result, bool is_member) const {
    const ClassDeclaration* const c = class_of(result);
    if (c == nullptr) return false;
    if (unit_.target.is_16() || is_member || !is_plain(*c)) return true;
    const std::uint32_t size = c->layout.size;
    return size != 1 && size != 2 && size != 4 && size != 8;
}

Lowering::Header Lowering::header_of(const FunctionType& type, const ClassDeclaration* of, SpecialMember special) {
    Header h;
    h.of = of;
    h.for_object = of != nullptr;
    const bool is_16 = unit_.target.is_16();
    h.convention = type.convention;
    if (h.for_object && h.convention == Convention::Default)
        h.convention = type.variadic ? Convention::Cdecl : is_16 ? Convention::Pascal : Convention::Thiscall;
    FunctionType made;
    made.variadic = type.variadic;
    made.has_prototype = type.has_prototype;
    made.convention = h.convention;
    made.distance = type.distance;
    for (const QualifiedType& p : type.parameters) made.parameters.push_back(c_.type(p));
    made.result = c_.type(type.result).type;
    QualifiedType self;
    if (of != nullptr) {
        self = of->type;
        self.qualifiers.distance = type.of_this.distance != Distance::Default ? type.of_this.distance : of->distance;
    }
    // (with ... the function would not know where the last argument is; 1.52c refuses that)
    h.self_last = h.for_object && is_16 && !type.variadic && (h.convention == Convention::Pascal || h.convention == Convention::Fastcall);
    if (special == SpecialMember::Constructor) made.result = c_.pointer_to(self);
    // (as C does it: in registers, in a static place, or where a near pointer says; not a class whose copies are its own business)
    h.hidden = is_by_hidden_pointer(made.result, h.for_object) && !(type.record_as_in_c && !is_more_than_bytes(*class_of(made.result)));
    // A pointer to a member in 16 bits comes back as a record of C does: in DX:AX, in a static place, or in a near place of
    // the caller. To a member function that place is given behind the arguments, before `this`. (1.52c's own functions know
    // nothing of the place its callers give, and take it for their last argument.)
    if (is_16 && h.hidden && as<MemberPointerType>(type.result.type) != nullptr) {
        const bool is_small = unit_.types.size_of(made.result) == 4;
        h.hidden = h.for_object && (h.convention == Convention::Pascal || (h.convention == Convention::Fastcall && !is_small));
        h.hidden_before_self = h.hidden && h.self_last;
    }
    h.makes_virtual_bases = special == SpecialMember::Constructor && !of->virtual_bases.empty();
    if (h.makes_virtual_bases) made.parameters.push_back(c_.word());
    if (h.hidden) {
        // (the object it leads to is most often on the caller's stack)
        QualifiedType there = made.result;
        if (Semantics::stack_is_far(unit_.target)) there.qualifiers.distance = Distance::Far;
        made.result = c_.pointer_to(there);
        if (h.hidden_before_self && !unit_.target.stack_is_elsewhere) there.qualifiers.distance = Distance::Near;
        h.place = c_.pointer_to(there);
        made.parameters.insert(h.hidden_before_self ? made.parameters.end() : made.parameters.begin(), QualifiedType(h.place));
    }
    if (h.for_object) {
        made.parameters.insert(h.self_last ? made.parameters.end() : made.parameters.begin(),
                               QualifiedType(c_.pointer_to(self)));
    }
    if (h.self_last && h.convention == Convention::Fastcall) made.last_on_stack = h.hidden_before_self ? 2 : 1;
    h.type = static_cast<const FunctionType*>(unit_.types.function(made));
    return h;
}

Lowering::Header Lowering::header_of(const FunctionDeclaration& f) {
    const bool for_object = f.of != nullptr && !f.is_static_member && f.op != Operator::New && f.op != Operator::Delete;
    return header_of(*f.function_type(), for_object ? f.of : nullptr, f.special);
}

std::vector<Expression*> Lowering::arranged(const Header& h, Expression* self, Expression* hidden,
                                            std::vector<Expression*> arguments) {
    if (hidden != nullptr) arguments.insert(h.hidden_before_self ? arguments.end() : arguments.begin(), hidden);
    if (h.for_object) {
        const QualifiedType& type = h.self_last ? h.type->parameters.back() : h.type->parameters.front();
        arguments.insert(h.self_last ? arguments.end() : arguments.begin(), c_.pointer(self, type.type));
    }
    return arguments;
}

// (what only the functions the compiler makes call is used, too: a class's operator delete)
void Lowering::need(FunctionDeclaration& f) {
    f.is_used = true;
    know(f);
}

// Its destructor stays in the object file then, whether a call of it is left or not (measured with 2.0 and 4.0).
void Lowering::unwound(QualifiedType type) {
    while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
    const ClassDeclaration* const c = class_of(type);
    FunctionDeclaration* const f = c != nullptr && unit_.target.exceptions ? destructor_of(*c) : nullptr;
    if (f == nullptr) return;
    need(*f);
    f->stays = true;
}

void Lowering::know(FunctionDeclaration& f) {
    if (!known_.insert(&f).second) return;
    f.link_name = unit_.arena.name(names_.of(f));
    if (is_elsewhere(f) && unit_.target.inline_level == 0) {
        // (nothing is put in place: nobody asks for the body)
    } else if (f.is_defined || bring_(f)) {
        wanted_.push_back(&f);
    }
    types_[&f] = header_of(f).type;
}

void Lowering::need(VariableDeclaration& v) {
    if ((v.is_local && v.storage != Storage::Static) || !known_.insert(&v).second) return;
    if (v.link_name == nullptr) v.link_name = unit_.arena.name(names_.of(v, v.block));
}

// ---- functions

void Lowering::function(FunctionDeclaration& f) {
    if (!done_.insert(&f).second || f.body == nullptr) return;
    know(f);
    now_ = {};
    now_.function = &f;
    now_.header = header_of(f);
    now_.regions.push_back({});
    c_.at_ = f.at;
    const bool is_kept_once =
        (f.is_inline || f.is_implicit || f.made_from != nullptr || (f.of != nullptr && f.of->made_from != nullptr)) &&
        f.storage != Storage::Static;
    if (is_kept_once) f.attributes.is_common = true;

    // The parameters nobody wrote.
    const auto parameter = [&](const char* name, QualifiedType type) {
        auto* const p = unit_.arena.make<ParameterDeclaration>();
        p->name = unit_.arena.name(name);
        p->type = p->written = type;
        p->at = f.at;
        p->is_local = p->is_defined = p->is_implicit = true;
        p->order = c_.next_order();
        return p;
    };
    const Header& h = now_.header;
    const std::vector<ParameterDeclaration*>& own = f.parameters;
    // (the function keeps what was written until the end: other functions still ask for it)
    std::vector<ParameterDeclaration*>& all = parameters_[&f] = own;
    if (h.makes_virtual_bases) all.push_back(now_.makes_virtual_bases = parameter("$initVBases", c_.word()));
    if (h.hidden) {
        now_.hidden = parameter("$result", h.place);
        all.insert(h.hidden_before_self ? all.end() : all.begin(), now_.hidden);
    }
    if (h.for_object) {
        now_.self = parameter("this", (h.self_last ? h.type->parameters.back() : h.type->parameters.front()).type);
        all.insert(h.self_last ? all.end() : all.begin(), now_.self);
    }
    std::vector<const CompoundStatement*> around;
    find_labels(f.body, around);

    Statements out;
    now_.blocks.push_back(f.body);
    // (the function that is called destroys its arguments, the first one first: the last one was made first)
    for (ParameterDeclaration* const p : std::views::reverse(own))
        if (has_destructor(p->type) && p->type->is_class())
            add_object({.place = [this, p] { return c_.address(c_.name(p)); }, .type = p->type.type}, out);
    add_prologue(f, out);
    for (Statement* const s : f.body->statements) statement(s, out);
    leave_block(0, out);
    c_.at_ = f.end;
    if (f.special == SpecialMember::Constructor) out.push_back(c_.give_back(c_.load(c_.name(now_.self))));
    if (const Statements& behind = now_.regions[0].behind; !behind.empty()) {
        // (control does not run into it)
        if (f.special != SpecialMember::Constructor) out.push_back(c_.give_back(nullptr));
        out.insert(out.end(), behind.begin(), behind.end());
    }
    f.body->statements = std::move(out);
    made_.push_back(&f);
    finish_frame(f);
    now_ = {};
}

void Lowering::add_prologue(FunctionDeclaration& f, Statements& out) {
    if (now_.self == nullptr) return;
    const Again self = [this, it = now_.self] { return c_.load(c_.name(it)); };
    if (const std::uint32_t by = this_offset(f); by != 0)
        out.push_back(c_.statement(c_.assign(
            c_.name(now_.self), c_.pointer(c_.plus(self(), -static_cast<std::int64_t>(by)), now_.self->type.type))));
    if (f.special != SpecialMember::Constructor && f.special != SpecialMember::Destructor) return;
    const ClassDeclaration& c = *f.of;
    const auto base_place = [this, self, &c](const ClassDeclaration& base, const Place& at) -> Again {
        return [this, self, &c, &base, at] {
            return c_.pointer(at_place(self, c, at), c_.pointer_like(self(), base.type));
        };
    };
    const auto field_in = [this, self, &c](FieldDeclaration* m) {
        Expression* place = c_.at(self());
        for (FieldDeclaration* const one : way_to_field(c, *m)) place = c_.member(place, one);
        return place;
    };
    const auto field_place = [this, field_in](FieldDeclaration* m) -> Again {
        return [this, field_in, m] { return c_.address(field_in(m)); };
    };
    const bool constructs = f.special == SpecialMember::Constructor;
    if (!constructs) {
        set_tables(self, c, out);
        // They go when the body is left, the last one first.
        for (const BaseClass& b : c.bases) {
            const ClassDeclaration& base = *class_of(b.type);
            if (!b.is_virtual && has_destructor(b.type))
                add_object({.place = base_place(base, {nullptr, b.offset}), .type = b.type, .as_base = true}, out);
        }
        for (Declaration* const d : c.in_order)
            if (auto* const m = as<FieldDeclaration>(d); m != nullptr && has_destructor(m->type))
                add_object({.place = field_place(m), .type = m->type.type}, out);
        return;
    }
    const auto make_base = [&](const ClassDeclaration& base, const Place& at, Statements& into) {
        const Again where = base_place(base, at);
        for (const MemberInitializer& i : f.initializers) {
            if (i.base != base.type) continue;
            Expression* e = i.value->value;
            if (auto* const w = as<WithTemporariesExpression>(e)) e = w->value;
            c_.at_ = i.at;
            const auto make = [&](Statements& there) {
                Expression* const made = put_base(where, base.type, e);
                if (made != nullptr) there.push_back(c_.statement(made));
            };
            if (unit_.target.exceptions && needs_guards(e))
                guarded(into, true, make);
            else
                make(into);
        }
    };
    if (now_.makes_virtual_bases != nullptr) {
        Statements first;
        for (const VirtualBaseTable& t : virtual_base_tables(c)) {
            VariableDeclaration* const v = virtual_base_table(c, t);
            const Type* const entry = static_cast<const ArrayType*>(v->type.type)->element.type;
            Expression* const place = c_.part(self(), t.offset, pointer_to_table(entry, t.distance));
            Expression* const table = c_.pointer(c_.address(c_.name(v)), place->type.type);
            first.push_back(c_.statement(c_.assign(place, table)));
        }
        const int before = now_.state;
        for (const VirtualBasePlace& v : c.virtual_bases) {
            const Place at{nullptr, v.offset};
            make_base(*v.type, at, first);
            if (!unit_.target.exceptions || !has_destructor(v.type->type)) continue;
            // (when something is thrown they go too, if they were made here)
            Expression* const gone = destroy(base_place(*v.type, at), v.type->type, true);
            Object o{.place = base_place(*v.type, at), .type = v.type->type, .only_unwound = true, .as_base = true};
            unwound(o.type);
            o.before = now_.state;
            o.state = new_state(now_.state, c_.statement(c_.when(c_.load(c_.name(now_.makes_virtual_bases)), gone)));
            enter(o.state, first);
            now_.objects.push_back(std::move(o));
        }
        out.push_back(c_.when(c_.load(c_.name(now_.makes_virtual_bases)), c_.compound(std::move(first))));
        enter(std::exchange(now_.state, before), out); // (it is the same on both ways)
    }
    for (const BaseClass& b : c.bases) {
        if (b.is_virtual) continue;
        const ClassDeclaration& base = *class_of(b.type);
        make_base(base, {nullptr, b.offset}, out);
        if (unit_.target.exceptions && has_destructor(b.type))
            add_object(
                {.place = base_place(base, {nullptr, b.offset}), .type = b.type, .only_unwound = true, .as_base = true},
                out);
    }
    set_tables(self, c, out);
    for (MemberInitializer& i : f.initializers) {
        if (i.member == nullptr) continue;
        c_.at_ = i.at;
        const Again where = field_place(i.member);
        const auto make = [&](Statements& there) {
            if (i.member->is_bit_field) {
                Expression* const v = whole(i.value->value, As::Value);
                there.push_back(c_.statement(c_.assign(field_in(i.member), v)));
            } else {
                first_value(where, i.member->type, i.value, there);
            }
        };
        if (unit_.target.exceptions && needs_guards(i.value))
            guarded(out, true, make);
        else if (i.value != nullptr)
            make(out);
        if (i.member->is_bit_field) continue;
        if (unit_.target.exceptions && has_destructor(i.member->type))
            add_object({.place = where, .type = i.member->type.type, .only_unwound = true}, out);
    }
}

// ---- what is destroyed

void Lowering::add_object(Object o, Statements& out) {
    o.block = now_.blocks.empty() ? nullptr : now_.blocks.back();
    o.before = now_.state;
    unwound(o.type);
    if (unit_.target.exceptions)
        if (Expression* const gone = destroy(o.place, o.type, o.as_base)) {
            o.state = new_state(now_.state, c_.statement(gone));
            enter(o.state, out);
        }
    now_.objects.push_back(std::move(o));
}

void Lowering::destroy_down_to(std::size_t depth, Statements& out) {
    for (std::size_t i = now_.objects.size(); i-- > depth;) {
        const Object o = now_.objects[i];
        if (o.state >= 0) enter(o.before, out);
        if (o.only_unwound) continue;
        if (Expression* const e = destroy(o.place, o.type, o.as_base)) out.push_back(c_.statement(e));
    }
}

void Lowering::leave_block(std::size_t depth, Statements& out) {
    // (behind a jump nobody comes by)
    const auto jumps = [](const Statement* s) {
        return s->kind == StatementKind::Return || s->kind == StatementKind::Goto || s->kind == StatementKind::Break ||
               s->kind == StatementKind::Continue || s->kind == StatementKind::EndCatch;
    };
    if (out.empty() || !jumps(out.back()))
        destroy_down_to(depth, out);
    else if (depth < now_.objects.size() && now_.objects[depth].state >= 0)
        now_.state = now_.objects[depth].before;
    now_.objects.resize(depth);
}

LabelDeclaration* Lowering::new_label(const char* name) {
    auto* const l = unit_.arena.make<LabelDeclaration>();
    l->name = unit_.arena.name(name + std::to_string(c_.next_order()));
    l->is_defined = true;
    return l;
}
Statement* Lowering::label(LabelDeclaration* l) {
    auto* const s = unit_.arena.make<LabelStatement>();
    s->at = c_.at_;
    s->label = l;
    s->body = unit_.arena.make<Statement>(StatementKind::Empty);
    return s;
}
Statement* Lowering::go_to(LabelDeclaration* l) {
    auto* const s = unit_.arena.make<GotoStatement>();
    s->at = c_.at_;
    s->label = l;
    return s;
}

void Lowering::leave_for(LabelDeclaration* target, std::size_t depth, int region, Statements& out) {
    const int state = now_.state, here = now_.region;
    if (here == region) {
        destroy_down_to(depth, out);
        if (target != nullptr) out.push_back(go_to(target));
        now_.state = state;
        return;
    }
    // Out of a handler: the rest of the way is done where the function goes on.
    const Now::Region left = now_.regions[static_cast<std::size_t>(here)];
    destroy_down_to(left.objects, out);
    LabelDeclaration* const on = new_label("$L");
    auto* const end = unit_.arena.make<EndCatchStatement>();
    end->target = on;
    out.push_back(end);
    Statements behind{label(on)};
    std::vector<Object> objects = now_.objects;
    now_.region = left.outer;
    now_.objects.resize(left.objects);
    now_.state = -2; // (not known)
    enter(left.state, behind);
    leave_for(target, depth, region, behind);
    if (target == nullptr && left.outer == region) return_result(behind); // (the last way out does it)
    now_.objects = std::move(objects);
    now_.region = here;
    now_.state = state;
    Statements& into = now_.regions[static_cast<std::size_t>(left.outer)].behind;
    into.insert(into.end(), behind.begin(), behind.end());
}

// ---- statements

void Lowering::find_labels(Statement* s, std::vector<const CompoundStatement*>& around) {
    if (s == nullptr) return;
    switch (s->kind) {
    case StatementKind::Compound: {
        auto* const c = static_cast<CompoundStatement*>(s);
        around.push_back(c);
        for (Statement* const one : c->statements) find_labels(one, around);
        around.pop_back();
        break;
    }
    case StatementKind::If:
        find_labels(static_cast<IfStatement*>(s)->then, around);
        find_labels(static_cast<IfStatement*>(s)->otherwise, around);
        break;
    case StatementKind::While:
    case StatementKind::DoWhile: find_labels(static_cast<WhileStatement*>(s)->body, around); break;
    case StatementKind::For: find_labels(static_cast<ForStatement*>(s)->body, around); break;
    case StatementKind::Switch: find_labels(static_cast<SwitchStatement*>(s)->body, around); break;
    case StatementKind::Case:
    case StatementKind::Default: find_labels(static_cast<CaseStatement*>(s)->body, around); break;
    case StatementKind::Label:
        now_.labels[static_cast<LabelStatement*>(s)->label] = around;
        find_labels(static_cast<LabelStatement*>(s)->body, around);
        break;
    case StatementKind::TryCatch: {
        auto* const t = static_cast<TryCatchStatement*>(s);
        find_labels(t->body, around);
        for (const CatchClause& clause : t->clauses) find_labels(clause.handler, around);
        break;
    }
    case StatementKind::TryExcept:
        find_labels(static_cast<TryExceptStatement*>(s)->body, around);
        find_labels(static_cast<TryExceptStatement*>(s)->handler, around);
        break;
    case StatementKind::TryFinally:
        find_labels(static_cast<TryFinallyStatement*>(s)->body, around);
        find_labels(static_cast<TryFinallyStatement*>(s)->handler, around);
        break;
    default: break;
    }
}

Statement* Lowering::inner(Statement* s) {
    if (s == nullptr) return nullptr;
    Statements out;
    const std::size_t depth = now_.objects.size();
    statement(s, out);
    leave_block(depth, out);
    if (out.size() == 1) return out[0];
    c_.at_ = s->at;
    return c_.compound(std::move(out));
}

void Lowering::compound(CompoundStatement* s, Statements& out) {
    const std::size_t depth = now_.objects.size();
    now_.blocks.push_back(s);
    Statements inside;
    for (Statement* const one : s->statements) statement(one, inside);
    c_.at_ = s->end;
    leave_block(depth, inside);
    now_.blocks.pop_back();
    s->statements = std::move(inside);
    out.push_back(s);
}

void Lowering::loop_body(Statement*& body, Loop loop, Statements& behind) {
    loop.depth = now_.objects.size();
    loop.region = now_.region;
    now_.loops.push_back(loop);
    body = inner(body);
    loop = now_.loops.back();
    now_.loops.pop_back();
    if (loop.continue_label != nullptr) body = c_.compound({body, label(loop.continue_label)});
    if (loop.break_label != nullptr) behind.push_back(label(loop.break_label));
}

template <class Make> void Lowering::guarded(Statements& out, bool goes_on, const Make& make) {
    now_.guards_state = true;
    const std::vector<Guard> outer = std::exchange(now_.guards, {});
    const int before = now_.state;
    auto* const cleanup = c_.compound({});
    const int state = new_state(before, cleanup);
    Statements inside;
    now_.state = state;
    make(inside);
    for (auto g = now_.guards.rbegin(); g != now_.guards.rend(); ++g) {
        out.push_back(c_.statement(c_.assign(c_.name(g->flag), g->flag->type->is_pointer()
                                                                   ? c_.pointer(c_.number(0), g->flag->type.type)
                                                                   : c_.number(0))));
        cleanup->statements.push_back(c_.statement(c_.when(c_.load(c_.name(g->flag)), g->cleanup)));
    }
    now_.guards = outer;
    now_.guards_state = false;
    now_.state = before;
    enter(state, out);
    out.insert(out.end(), inside.begin(), inside.end());
    now_.state = state;
    if (goes_on)
        enter(before, out);
    else
        now_.state = before;
}

void Lowering::statement(Statement* s, Statements& out) {
    c_.at_ = s->at;
    if (unit_.target.exceptions && !now_.guards_state && needs_guards(s)) {
        const bool returns = s->kind == StatementKind::Return;
        guarded(out, !returns, [&](Statements& inside) {
            if (returns)
                return_statement(static_cast<ReturnStatement*>(s), inside);
            else
                statement(s, inside);
        });
        return;
    }
    // (what stands in a statement has guards of its own)
    const auto of_its_own = [&](const auto& make) {
        const bool guards = std::exchange(now_.guards_state, false);
        make();
        now_.guards_state = guards;
    };
    switch (s->kind) {
    case StatementKind::Error:
    case StatementKind::Empty: out.push_back(s); break;
    case StatementKind::Expression: {
        auto* const e = static_cast<ExpressionStatement*>(s);
        e->expression = whole(e->expression, As::Effect);
        if (e->expression != nullptr) out.push_back(e);
        break;
    }
    case StatementKind::Declaration:
        for (Declaration* const d : static_cast<DeclarationStatement*>(s)->declarations)
            if (auto* const v = as<VariableDeclaration>(d)) {
                if (v->is_local && v->storage != Storage::Static)
                    local(*v, out);
                else if (v->is_local)
                    static_local(*v, out);
            }
        break;
    case StatementKind::Compound: compound(static_cast<CompoundStatement*>(s), out); break;
    case StatementKind::If: {
        auto* const i = static_cast<IfStatement*>(s);
        i->test = whole(i->test, As::Test);
        of_its_own([&] {
            i->then = inner(i->then);
            i->otherwise = inner(i->otherwise);
        });
        out.push_back(i);
        break;
    }
    case StatementKind::While:
    case StatementKind::DoWhile: {
        auto* const w = static_cast<WhileStatement*>(s);
        w->test = whole(w->test, As::Test);
        Statements behind;
        of_its_own([&] { loop_body(w->body, {}, behind); });
        out.push_back(w);
        out.insert(out.end(), behind.begin(), behind.end());
        break;
    }
    case StatementKind::For: {
        auto* const f = static_cast<ForStatement*>(s);
        // (what is declared there lives on behind the loop)
        if (f->first != nullptr) of_its_own([&] { statement(f->first, out); });
        f->first = nullptr;
        if (f->test != nullptr) f->test = whole(f->test, As::Test);
        if (f->step != nullptr) f->step = whole(f->step, As::Effect);
        Statements behind;
        of_its_own([&] { loop_body(f->body, {}, behind); });
        out.push_back(f);
        out.insert(out.end(), behind.begin(), behind.end());
        break;
    }
    case StatementKind::Switch: {
        auto* const w = static_cast<SwitchStatement*>(s);
        w->value = whole(w->value, As::Value);
        Statements behind;
        of_its_own([&] { loop_body(w->body, {.is_switch = true}, behind); });
        out.push_back(w);
        out.insert(out.end(), behind.begin(), behind.end());
        break;
    }
    case StatementKind::Case:
    case StatementKind::Default: {
        // (what is declared behind it belongs to the block)
        auto* const c = static_cast<CaseStatement*>(s);
        Statements inside;
        statement(c->body, inside);
        c->body = inside.empty() ? unit_.arena.make<Statement>(StatementKind::Empty) : inside[0];
        out.push_back(c);
        if (!inside.empty()) out.insert(out.end(), inside.begin() + 1, inside.end());
        break;
    }
    case StatementKind::Label: {
        auto* const l = static_cast<LabelStatement*>(s);
        now_.label_depths[l->label] = now_.objects.size();
        Statements inside;
        statement(l->body, inside);
        l->body = inside.empty() ? unit_.arena.make<Statement>(StatementKind::Empty) : inside[0];
        out.push_back(l);
        if (!inside.empty()) out.insert(out.end(), inside.begin() + 1, inside.end());
        break;
    }
    case StatementKind::Break:
    case StatementKind::Continue: {
        const bool is_break = s->kind == StatementKind::Break;
        std::size_t n = now_.loops.size();
        while (n > 0 && !is_break && now_.loops[n - 1].is_switch) --n;
        if (n == 0) return out.push_back(s);
        Loop& loop = now_.loops[n - 1];
        if (loop.region == now_.region) {
            const int state = now_.state;
            destroy_down_to(loop.depth, out);
            now_.state = state;
            out.push_back(s);
            break;
        }
        LabelDeclaration*& to = is_break ? loop.break_label : loop.continue_label;
        if (to == nullptr) to = new_label(is_break ? "$break" : "$continue");
        leave_for(to, loop.depth, loop.region, out);
        break;
    }
    case StatementKind::Goto: {
        LabelDeclaration* const l = static_cast<GotoStatement*>(s)->label;
        const std::vector<const CompoundStatement*>& around = now_.labels[l];
        std::size_t depth = now_.objects.size();
        while (depth > 0 && now_.objects[depth - 1].block != nullptr &&
               std::ranges::find(around, now_.objects[depth - 1].block) == around.end())
            --depth;
        // (back to before what was made since)
        if (const auto known = now_.label_depths.find(l); known != now_.label_depths.end())
            depth = std::min(depth, known->second);
        int region = now_.region;
        while (region != 0 && now_.regions[static_cast<std::size_t>(region)].block != nullptr &&
               std::ranges::find(around, now_.regions[static_cast<std::size_t>(region)].block) == around.end())
            region = now_.regions[static_cast<std::size_t>(region)].outer;
        leave_for(l, depth, region, out);
        break;
    }
    case StatementKind::Return: return_statement(static_cast<ReturnStatement*>(s), out); break;
    case StatementKind::TryExcept: {
        auto* const t = static_cast<TryExceptStatement*>(s);
        structured_try(t->at);
        t->filter = whole(t->filter, As::Value);
        Statements inside;
        compound(t->body, inside);
        compound(t->handler, inside);
        out.push_back(t);
        break;
    }
    case StatementKind::TryFinally: {
        auto* const t = static_cast<TryFinallyStatement*>(s);
        structured_try(t->at);
        Statements inside;
        compound(t->body, inside);
        compound(t->handler, inside);
        out.push_back(t);
        break;
    }
    case StatementKind::TryCatch: try_statement(static_cast<TryCatchStatement*>(s), out); break;
    default: out.push_back(s); break;
    }
}

void Lowering::return_result(Statements& out) {
    const FunctionDeclaration& f = *now_.function;
    if (f.special == SpecialMember::Constructor)
        out.push_back(c_.give_back(c_.load(c_.name(now_.self))));
    else if (now_.hidden != nullptr)
        out.push_back(c_.give_back(c_.pointer(c_.load(c_.name(now_.hidden)), now_.header.type->result.type)));
    else if (now_.result != nullptr)
        out.push_back(c_.give_back(c_.load(c_.name(now_.result))));
    else
        out.push_back(c_.give_back(nullptr));
}

void Lowering::return_statement(ReturnStatement* s, Statements& out) {
    const bool goes_far = now_.region != 0;
    const bool destroys =
        std::ranges::any_of(now_.objects, [](const Object& o) { return !o.only_unwound || o.state >= 0; });
    const bool has_value = s->value != nullptr && !now_.header.type->result->is_void() &&
                           now_.function->special != SpecialMember::Constructor;
    if (!has_value) {
        if (s->value != nullptr)
            if (Expression* const e = whole(s->value, As::Effect)) out.push_back(c_.statement(e));
    } else if (now_.hidden != nullptr) {
        const Again where = [this, it = now_.hidden] { return c_.load(c_.name(it)); };
        if (Expression* const e = whole_put(where, now_.function->function_type()->result, s->value))
            out.push_back(c_.statement(e));
    } else {
        Expression* v = nullptr;
        if ((s->value->is_lvalue || s->value->type->is_function()) &&
            as<ReferenceType>(now_.function->function_type()->result.type) != nullptr)
            v = c_.address(whole(s->value, As::Place));
        else
            v = whole(s->value, As::Value);
        if (v->type->is_pointer()) v = c_.pointer(v, now_.header.type->result.type);
        if (!goes_far && !destroys && !now_.guards_state) {
            s->value = v;
            out.push_back(s);
            return;
        }
        if (now_.result == nullptr) now_.result = c_.temporary(now_.header.type->result.type);
        out.push_back(c_.statement(c_.assign(c_.name(now_.result), v)));
    }
    const int state = now_.state;
    if (goes_far) {
        leave_for(nullptr, 0, 0, out);
    } else {
        destroy_down_to(0, out);
        return_result(out);
    }
    now_.state = state;
}

// ---- variables

void Lowering::first_value(const Again& place, QualifiedType type, Initializer*& i, Statements& out) {
    if (i == nullptr) return;
    c_.at_ = i->at;
    if (i->kind == Initializer::Kind::Value) {
        Expression* const e = i->value;
        if (as<TextExpression>(e) != nullptr && type->kind == TypeKind::Array) {
            // (characters: the text's own bytes, then 0)
            const std::uint32_t size = unit_.types.size_of(type);
            VariableDeclaration* const text = c_.data("$SG" + std::to_string(c_.next_order()), type);
            text->storage = Storage::Static;
            text->initializer = i;
            known_.insert(text);
            made_.push_back(text);
            const Type* const block = c_.block(size, unit_.types.alignment_of(type));
            out.push_back(c_.statement(
                c_.assign(c_.part(place(), 0, block), c_.load(c_.part(c_.address(c_.name(text)), 0, block)))));
            return;
        }
        Expression* made = nullptr;
        if (as<ReferenceType>(type.type) != nullptr) {
            Expression* const v = whole(e, As::Place);
            made = c_.assign(c_.at(place()), c_.address(v));
        } else {
            made = whole_put(place, type, e);
        }
        if (made != nullptr) out.push_back(c_.statement(made));
        return;
    }
    // Each member and element on its own; what has no value is 0.
    const bool is_lowered = !has_constructed(*i);
    if (is_lowered) {
        lower_constants(*i, type);
        VariableDeclaration* const whole_one = c_.data("$SG" + std::to_string(c_.next_order()), c_.type(type).type);
        if (is_constant(*i)) {
            whole_one->storage = Storage::Static;
            whole_one->initializer = i;
            known_.insert(whole_one);
            made_.push_back(whole_one);
            out.push_back(c_.statement(copied(place, type.type, c_.name(whole_one))));
            return;
        }
    }
    auto* const zero = unit_.arena.make<ConstructExpression>();
    zero->type = type.type;
    zero->zeroes = true;
    if (Expression* const e = construct(place, type.type, zero)) out.push_back(c_.statement(e));
    if (is_lowered) return store_lowered(place, type, i, out);
    // (what is made already is destroyed when a later one throws; then the whole variable is)
    const bool unwinds = unit_.target.exceptions && now_.function != nullptr;
    const std::size_t depth = now_.objects.size();
    const int before = now_.state;
    for (Initializer::Element& e : i->elements) {
        QualifiedType t = e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element;
        if (e.member != nullptr && e.member->is_bit_field) {
            Expression* const v = whole(e.value->value, As::Value);
            out.push_back(c_.statement(c_.assign(c_.member(c_.at(place()), e.member), v)));
            continue;
        }
        const Again there = place_of_element(place, type, e);
        if (e.count > 1) t = unit_.types.array_of(t, e.count);
        first_value(there, t, e.value, out);
        if (unwinds && &e != &i->elements.back() && has_destructor(t))
            add_object({.place = there, .type = t.type, .only_unwound = true}, out);
    }
    if (now_.objects.size() > depth) {
        enter(before, out);
        now_.objects.resize(depth);
    }
}

Again Lowering::place_of_element(const Again& place, QualifiedType type, const Initializer::Element& e) {
    const QualifiedType t = e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element;
    const std::int64_t offset =
        e.member != nullptr ? e.member->offset : static_cast<std::int64_t>(e.index) * unit_.types.size_of(t);
    return [this, place, offset, t = c_.type(t)] {
        Expression* const whole = place();
        return c_.pointer(c_.plus(whole, offset), c_.pointer_like(whole, t));
    };
}

void Lowering::store_lowered(const Again& place, QualifiedType type, Initializer*& i, Statements& out) {
    if (i->kind == Initializer::Kind::List) {
        for (Initializer::Element& e : i->elements) {
            const QualifiedType t =
                e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element;
            if (e.member != nullptr && e.member->is_bit_field)
                out.push_back(c_.statement(c_.assign(c_.member(c_.at(place()), e.member), e.value->value)));
            else
                store_lowered(place_of_element(place, type, e), t, e.value, out);
        }
    } else if (as<TextExpression>(i->value) != nullptr && type->kind == TypeKind::Array) {
        first_value(place, type, i, out);
    } else if (i->value != nullptr) {
        out.push_back(c_.statement(c_.assign(c_.at(place()), i->value)));
    }
}

// Whether a structure in it has a pointer to a member: C's part does not know of them.
bool Lowering::holds_member_pointer(QualifiedType type) const {
    while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
    const ClassDeclaration* const c = class_of(type);
    return c != nullptr && std::ranges::any_of(c->in_order, [this](const Declaration* d) {
               const auto* const field = as<FieldDeclaration>(d);
               if (field == nullptr) return false;
               QualifiedType of = field->type;
               while (const auto* const a = as<ArrayType>(of.type)) of = a->element;
               return of->kind == TypeKind::MemberPointer || holds_member_pointer(of);
           });
}

// Whether something in the list is made by a function.
bool Lowering::has_constructed(const Initializer& i) const {
    if (i.kind == Initializer::Kind::Value) {
        const Expression* e = i.value;
        if (as<WithTemporariesExpression>(e) != nullptr) return true;
        return e != nullptr && e->type->is_class();
    }
    return std::ranges::any_of(i.elements, [this](const Initializer::Element& e) { return has_constructed(*e.value); });
}

// The address of what is imported stands in the table of imports: it is known when the program runs.
bool names_an_import(const Expression* e) {
    if (const auto* const r = as<ReferenceExpression>(e)) {
        const auto* const d = as<ValueDeclaration>(r->declaration);
        return d != nullptr && d->attributes.is_import;
    }
    bool found = false;
    for_each_part(const_cast<Expression&>(*e), [&](Expression*& part) { found = found || names_an_import(part); });
    return found;
}

bool Lowering::is_constant(const Initializer& i) const {
    if (i.kind == Initializer::Kind::Value && i.value != nullptr && !unit_.target.is_16() && names_an_import(i.value))
        return false;
    if (i.kind == Initializer::Kind::Value)
        return i.value == nullptr || i.value->kind == ExpressionKind::Text || known_value(unit_, i.value).has_value();
    return std::ranges::all_of(i.elements, [this](const Initializer::Element& e) { return is_constant(*e.value); });
}

// The values in a list made C's; they stay where they are.
void Lowering::lower_constants(Initializer& i, QualifiedType type) {
    if (i.kind == Initializer::Kind::List) {
        for (Initializer::Element& e : i.elements)
            lower_constants(*e.value,
                            e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element);
        return;
    }
    if (i.value == nullptr || (as<TextExpression>(i.value) != nullptr && type->kind == TypeKind::Array)) return;
    if (as<ReferenceType>(type.type) != nullptr) {
        i.value = c_.address(whole(i.value, As::Place));
        return;
    }
    const auto* const m = as<MemberPointerType>(type.type);
    if (m != nullptr && c_.type(type)->is_class()) {
        Expression* e = i.value;
        if (auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::MemberPointer &&
                                                   as<PointerToMemberExpression>(c->operand) != nullptr) {
            c->operand->type = c->type;
            e = c->operand;
        }
        std::vector<Expression*> words;
        if (auto* const p = as<PointerToMemberExpression>(e))
            words = member_pointer_words(*p);
        else if (auto* const c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::NullPointer)
            words = null_words(*m);
        if (!words.empty()) {
            i.kind = Initializer::Kind::List;
            i.value = nullptr;
            const Type* const record = c_.type(type).type;
            for (std::size_t n = 0; n < words.size(); ++n)
                i.elements.push_back({static_cast<std::uint32_t>(n), CNodes::field(record, n), first(words[n])});
            return;
        }
    }
    i.value = whole(i.value, As::Value);
}

void Lowering::local(VariableDeclaration& v, Statements& out) {
    c_.at_ = v.at;
    locals_.push_back(&v);
    const Again place = [this, &v] { return c_.address(c_.name(&v)); };
    if (v.initializer == nullptr) {
        // (it begins with what is there, and is destroyed all the same)
    } else if (unit_.target.exceptions && needs_guards(v.initializer) && !now_.guards_state) {
        // (as in a statement of its own: the variable lives when it is over)
        keep_temporary(v, out);
        guarded(out, true, [&](Statements& inside) { first_value(place, v.type, v.initializer, inside); });
        v.initializer = nullptr;
    } else {
        keep_temporary(v, out);
        const QualifiedType as_c = c_.type(v.type);
        const bool is_scalar = as_c->is_scalar();
        const bool is_plain_text =
            v.initializer->kind == Initializer::Kind::Value && as<TextExpression>(v.initializer->value) != nullptr;
        if (is_scalar) {
            Expression* const e = as<ReferenceType>(v.type.type) != nullptr
                                      ? c_.address(whole(v.initializer->value, As::Place))
                                      : whole(v.initializer->value, As::Value);
            v.initializer->value = e->type->is_pointer() && as_c->is_pointer() ? c_.pointer(e, as_c.type) : e;
        } else if (!is_plain_text &&
                   (has_constructed(*v.initializer) || v.initializer->kind == Initializer::Kind::Value ||
                    holds_member_pointer(v.type))) {
            first_value(place, v.type, v.initializer, out);
            v.initializer = nullptr;
        } else if (!is_plain_text) {
            lower_constants(*v.initializer, v.type);
        }
        if (v.initializer != nullptr) {
            auto* const s = unit_.arena.make<DeclarationStatement>();
            s->at = v.at;
            s->declarations = {&v};
            out.push_back(s);
        }
    }
    if (has_destructor(v.type)) add_object({.place = place, .type = v.type.type}, out);
    if (const auto kept = kept_.find(&v); kept != kept_.end() && has_destructor(kept->second->type))
        add_object(
            {.place = [this, k = kept->second] { return c_.address(c_.name(k)); }, .type = kept->second->type.type},
            out);
}

// The object a reference is for, when it is made for it.
TemporaryExpression* Lowering::kept_temporary(const VariableDeclaration& v) const {
    if (as<ReferenceType>(v.type.type) == nullptr || v.initializer == nullptr || v.initializer->value == nullptr)
        return nullptr;
    TemporaryExpression* found = nullptr;
    const std::function<void(Expression*&)> look = [&](Expression*& part) {
        if (auto* const t = as<TemporaryExpression>(part); t != nullptr && t->kept_by == &v) found = t;
        for_each_part(*part, look);
    };
    look(v.initializer->value);
    return found;
}
void Lowering::keep_temporary(VariableDeclaration& v, Statements&) {
    if (TemporaryExpression* const t = kept_temporary(v)) kept_[&v] = c_.temporary(t->type.type);
}

// A variable that lives as long as the program, declared in a function: it gets its value when control first comes by.
void Lowering::static_local(VariableDeclaration& v, Statements& out) {
    need(v);
    const bool shared = now_.function->attributes.is_common;
    Statements made, gone;
    dynamic_value(v, made, gone);
    if (shared) {
        v.attributes.is_common = true;
        v.storage = Storage::None;
        v.is_local = false;
    }
    made_.push_back(&v);
    done_.insert(&v);
    if (made.empty() && gone.empty()) return;
    // One bit of a byte for each.
    if (now_.guarded % 8 == 0) {

        VariableDeclaration like;
        like.name = unit_.arena.name("?$S" + std::to_string(++guard_names_));
        like.scope = v.scope;
        like.is_local = true;
        like.storage = Storage::Static;
        like.linkage = v.linkage;
        like.type = c_.basic(TypeKind::UnsignedChar);
        now_.guard_bits = own_data(names_.of(like, 1), c_.basic(TypeKind::UnsignedChar));
        if (shared)
            now_.guard_bits->attributes.is_common = true;
        else
            now_.guard_bits->storage = Storage::Static;
    }
    const int bit = 1 << now_.guarded++ % 8;
    const Type* const byte = c_.basic(TypeKind::UnsignedChar);
    const auto as_number = [&](Expression* e, const Type* to) {
        return means_.make().cast_node(CastKind::Integer, to, e);
    };
    const auto bits = [&] { return as_number(c_.load(c_.name(now_.guard_bits)), c_.word()); };
    Statements inside{c_.statement(
        c_.assign(c_.name(now_.guard_bits), as_number(c_.binary(BinaryOperator::Or, bits(), c_.number(bit)), byte)))};
    inside.insert(inside.end(), made.begin(), made.end());
    if (!gone.empty()) inside.push_back(at_exit(std::move(gone)));
    out.push_back(c_.unless(c_.binary(BinaryOperator::And, bits(), c_.number(bit)), c_.compound(std::move(inside))));
}

// ---- outside functions

// The value the variable begins with stays when it is known now; else `made` makes it. `gone`: at the program's end.
void Lowering::dynamic_value(VariableDeclaration& v, Statements& made, Statements& gone) {
    const Again place = [this, &v] { return c_.address(c_.name(&v)); };
    c_.at_ = v.at;
    if (TemporaryExpression* const t = kept_temporary(v)) {
        VariableDeclaration* const k = own_data("$K" + std::to_string(c_.next_order()), c_.type(t->type.type));
        k->storage = Storage::Static;
        kept_[&v] = k;
        if (has_destructor(t->type))
            gone.push_back(c_.statement(destroy([this, k] { return c_.address(c_.name(k)); }, t->type.type)));
    }
    if (v.initializer != nullptr) {
        const bool is_value = v.initializer->kind == Initializer::Kind::Value;
        const bool is_class = c_.type(v.type)->is_class() && as<MemberPointerType>(v.type.type) == nullptr;
        if (is_value ? !is_class && v.type->kind != TypeKind::Array &&
                           as<WithTemporariesExpression>(v.initializer->value) == nullptr
                     : !has_constructed(*v.initializer)) {
            lower_constants(*v.initializer, v.type);
            if (!is_constant(*v.initializer)) {
                if (is_value) {
                    made.push_back(c_.statement(c_.assign(c_.name(&v), v.initializer->value)));
                } else {
                    split_constants(place, v.type, *v.initializer, made);
                    if (v.initializer->elements.empty()) v.initializer = nullptr;
                }
                if (is_value) v.initializer = nullptr;
            }
        } else if (!is_value || as<TextExpression>(v.initializer->value) == nullptr) {
            first_value(place, v.type, v.initializer, made);
            v.initializer = nullptr;
        }
    }
    if (has_destructor(v.type)) gone.push_back(c_.statement(destroy(place, v.type.type)));
}

// Of a list the values that are not known now, given when the program starts.
void Lowering::split_constants(const Again& place, QualifiedType type, Initializer& i, Statements& made) {
    std::vector<Initializer::Element> stay;
    for (Initializer::Element& e : i.elements) {
        const QualifiedType t =
            e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element;
        if (is_constant(*e.value)) {
            stay.push_back(e);
            continue;
        }
        const Again there = place_of_element(place, type, e);
        if (e.value->kind == Initializer::Kind::List) {
            split_constants(there, t, *e.value, made);
            if (!e.value->elements.empty()) stay.push_back(e);
        } else if (e.member != nullptr && e.member->is_bit_field) {
            made.push_back(c_.statement(c_.assign(c_.member(c_.at(place()), e.member), e.value->value)));
        } else {
            made.push_back(c_.statement(c_.assign(c_.at(there()), e.value->value)));
        }
    }
    i.elements = std::move(stay);
}

Statement* Lowering::at_exit(Statements gone) {
    const bool is_16 = unit_.target.is_16();
    FunctionType type;
    type.result = c_.basic(TypeKind::Void);
    type.convention = Convention::Cdecl;
    if (is_16) type.distance = Distance::Far;
    const Now now = std::exchange(now_, {});
    FunctionDeclaration* const f = own_function(next_own_name(), type, false);
    now_ = now;
    f->storage = Storage::Static;
    f->body = c_.compound(std::move(gone));
    if (is_16) ++unit_.registered_ends;
    if (is_16) // (a far function in every memory model)
        return c_.statement(library_call("_fatexit", {c_.address_of(f)}, c_.word(), Distance::Far));
    return c_.statement(library_call("atexit", {c_.address_of(f)}, c_.word()));
}

void Lowering::variable(VariableDeclaration& v) {
    if (!done_.insert(&v).second) return;
    need(v);
    now_ = {};
    now_.regions.push_back({});
    if (const auto* const c = v.scope != nullptr ? as<ClassDeclaration>(v.scope->owner()) : nullptr;
        c != nullptr && c->made_from != nullptr)
        v.attributes.is_common = true;
    Statements made, gone;
    dynamic_value(v, made, gone);
    made_.push_back(&v);
    if (made.empty() && gone.empty()) return;
    if (!gone.empty()) made.push_back(at_exit(std::move(gone)));
    // A function for each variable, in the order of the source; the library calls them all before main.
    const bool is_16 = unit_.target.is_16();
    FunctionType type;
    type.result = c_.basic(TypeKind::Void);
    type.convention = Convention::Cdecl;
    if (is_16) type.distance = Distance::Far;
    FunctionDeclaration* const f = own_function(next_own_name(), type, false);
    f->storage = Storage::Static;
    f->body = c_.compound(std::move(made));
    if (is_16)
        beginnings_.push_back(f);
    else
        call_before_main(*f);
}

// Its address goes where the library looks for them.
void Lowering::call_before_main(FunctionDeclaration& f) {
    const bool is_16 = unit_.target.is_16();
    const Type* const code = c_.pointer_to(f.type);
    VariableDeclaration* const p = own_data("_$S" + std::to_string(c_.next_order()), code);
    p->storage = Storage::Static;
    p->segment = in_initializers_segment_ ? unit_.initializers_segment : unit_.arena.name(is_16 ? "XIFU" : ".CRT$XCU");
    p->initializer = first(c_.address_of(&f));
}

void Lowering::unit_ended(std::span<ClassDeclaration* const> made_whole) {
    const std::vector<ValueDeclaration*> defined = unit_.defined;
    for (std::size_t i = 0; i < defined.size(); ++i) {
        ValueDeclaration* const d = defined[i];
        // (before Visual C++ 4.0 the pragma holds for the whole file, wherever it stands)
        in_initializers_segment_ =
            unit_.initializers_segment != nullptr && (unit_.target.version < 1000 || i >= unit_.initializers_from);
        if (auto* const f = as<FunctionDeclaration>(d)) {
            // (one that is inline is there when it is called)
            if (f->is_inline && f->storage != Storage::Extern && !f->attributes.is_export) continue;
            know(*f);
            function(*f);
        } else if (auto* const v = as<VariableDeclaration>(d)) {
            if (!v->is_local) variable(*v); // (one in a function comes with it)
        }
    }
    export_classes(*unit_.file_scope);
    for (const ClassDeclaration* const c : made_whole)
        for (Declaration* const d : c->in_order)
            if (auto* const f = as<FunctionDeclaration>(d); f != nullptr && f->is_defined && !f->is_implicit) need(*f);
    while (!wanted_.empty()) {
        FunctionDeclaration* const f = wanted_.back();
        wanted_.pop_back();
        function(*f);
    }
    // (1.52c's library goes through its table from the end: the file has one entry there, or its objects would be made
    // the wrong way round)
    if (beginnings_.size() == 1) {
        call_before_main(*beginnings_.front());
    } else if (!beginnings_.empty()) {
        now_ = {};
        FunctionDeclaration* const all = own_function(next_own_name(), *beginnings_.front()->function_type(), false);
        all->storage = Storage::Static;
        Statements calls;
        for (FunctionDeclaration* const f : beginnings_)
            calls.push_back(c_.statement(c_.call(f, {}, c_.basic(TypeKind::Void))));
        all->body = c_.compound(std::move(calls));
        call_before_main(*all);
    }
    // Now nobody asks any more what the types were in C++.
    for (const auto& [f, type] : types_) {
        auto& changed = *const_cast<FunctionDeclaration*>(f);
        changed.in_cpp = std::exchange(changed.type, type);
    }
    for (auto& [f, all] : parameters_) f->parameters = std::move(all);
    const auto as_c = [&](VariableDeclaration& v) {
        const QualifiedType type = c_.type(v.type);
        if (type != v.type) v.in_cpp = std::exchange(v.type, type);
    };
    for (const Declaration* const d : known_)
        if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && is_elsewhere(*f))
            const_cast<FunctionDeclaration*>(f)->is_defined = false;
    for (const Declaration* const d : known_)
        if (const auto* const v = as<VariableDeclaration>(d)) as_c(*const_cast<VariableDeclaration*>(v));
    for (ValueDeclaration* const d : made_)
        if (auto* const f = as<FunctionDeclaration>(d)) {
            for (ParameterDeclaration* const p : f->parameters) as_c(*p);
        }
    for (VariableDeclaration* const v : locals_) as_c(*v);
    unit_.defined = std::move(made_);
}

} // namespace cb::build::front::cplusplus
