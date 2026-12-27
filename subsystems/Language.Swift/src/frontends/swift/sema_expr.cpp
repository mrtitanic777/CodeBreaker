#include <algorithm>
#include <array>

#include "sema_internal.hpp"

namespace cb::translate::frontends::swift {

using Impl = Sema::Impl;

namespace {

constexpr int kDeepest = 900;   // how deep expressions and calls nest while they are read

struct OperatorName {
    std::string_view text;
    ty::Op op;
};
constexpr std::array<OperatorName, 21> kOperators = {{{"&<<", ty::Op::ShlWrap}, {"&>>", ty::Op::ShrWrap}, {"+", ty::Op::Add}, {"-", ty::Op::Sub}, {"*", ty::Op::Mul}, {"/", ty::Op::Div}, {"%", ty::Op::Rem}, {"&+", ty::Op::AddWrap}, {"&-", ty::Op::SubWrap},
    {"&*", ty::Op::MulWrap}, {"&", ty::Op::And}, {"|", ty::Op::Or}, {"^", ty::Op::Xor}, {"<<", ty::Op::Shl}, {">>", ty::Op::Shr}, {"==", ty::Op::Eq}, {"!=", ty::Op::Ne}, {"<", ty::Op::Lt}, {"<=", ty::Op::Le},
    {">", ty::Op::Gt}, {">=", ty::Op::Ge}}};
std::optional<ty::Op> operator_named(std::string_view text) {
    for (const OperatorName& o : kOperators)
        if (o.text == text) return o.op;
    return std::nullopt;
}
bool compares(ty::Op op) { return op >= ty::Op::Eq && op <= ty::Op::Ge; }

const Expr& unbracketed(const Expr& e) {
    const auto* t = std::get_if<TupleExpr>(&e.form);
    return t != nullptr && t->elements.size() == 1 && !t->elements[0].label ? unbracketed(*t->elements[0].value) : e;
}

}  // namespace

// ---- names

ty::Variable* Impl::new_variable(std::string name, ty::Type type, bool constant) {
    auto* v = arena.make<ty::Variable>();
    v->name = std::move(name);
    v->type = type;
    v->constant = constant;
    v->owner = places.empty() ? nullptr : places.back().owner();
    v->global = false;
    v->id = ++next_id;
    return v;
}
std::vector<Impl::Named> Impl::lookup(std::string_view name) const {
    for (auto s = scopes.rbegin(); s != scopes.rend(); ++s) {
        const auto [from, to] = s->equal_range(name);
        std::vector<Named> out;
        for (auto i = from; i != to; ++i) out.push_back(i->second);
        if (out.size() > 1 && std::holds_alternative<ty::Variable*>(out.back())) return {out.back()};   // (`x` declared again in a `guard let x = x`)
        if (!out.empty()) return out;
    }
    return {};
}
const ty::Expr* Impl::use(ty::Variable* v, Position at) {
    if (!v->global)
        for (auto p = places.rbegin(); p != places.rend() && p->owner() != v->owner; ++p) {
            auto& list = p->uses().variables;
            if (std::ranges::find(list, v) == list.end()) list.push_back(v);
            (p->closure != nullptr ? v->in_closure : v->in_function) = true;
        }
    return node(at, v->type, ty::VariableE{v});
}
void Impl::use(ty::Function* f) {
    for (auto p = places.rbegin(); p != places.rend() && p->owner() != f->owner; ++p) {
        auto& list = p->uses().functions;
        if (std::ranges::find(list, f) == list.end()) list.push_back(f);
    }
}
const ty::Expr* Impl::self_value(Position at) {
    if (const auto named = lookup("self"); !named.empty())
        if (const auto* v = std::get_if<ty::Variable*>(&named[0])) return use(*v, at);
    for (auto p = places.rbegin(); p != places.rend(); ++p)
        if (p->function != nullptr && p->function->self_variable != nullptr) return use(p->function->self_variable, at);
    return nullptr;
}

// ---- fitting a value to a type

std::string Impl::mismatch(ty::Type is, ty::Type wanted) const { return "a value of type " + ty::to_text(wanted) + " is needed here, and this is " + ty::to_text(is); }

const ty::Expr* Impl::coerce(const ty::Expr* e, ty::Type to) {
    const ty::Expr* r = try_coerce(e, to);
    if (r == nullptr) fail(e->at, mismatch(e->type, to) + (is_optional(e->type) && e->type->args[0] == to ? " (unwrap it with '!' or '?\?')" : ""));
    return r;
}
const ty::Expr* Impl::opened(const ty::Expr* e) {
    if (!is_optional(e->type)) return e;
    bool implicit = false;
    if (const auto* v = std::get_if<ty::VariableE>(&e->form)) implicit = v->variable != nullptr && v->variable->implicit;
    else if (const auto* g = std::get_if<ty::GlobalE>(&e->form)) implicit = g->global->implicit;
    else if (const auto* f = std::get_if<ty::FieldE>(&e->form)) implicit = layout(f->object->type).fields[f->index].implicit;
    else if (const auto* o = std::get_if<ty::ObservedE>(&e->form)) return opened(o->place) == o->place ? e : node(e->at, e->type->args[0], ty::UnwrapE{e});
    else if (const auto* c = std::get_if<ty::CallE>(&e->form)) implicit = c->function != nullptr ? c->function->implicit : c->requirement && unwraps_itself(std::get<FunctionDecl>(c->requirement->member->decl->form).result);
    else if (const auto* a = std::get_if<ty::AccessE>(&e->form)) implicit = a->get != nullptr ? a->get->implicit : a->get_requirement && a->get_requirement->member->binding != nullptr && unwraps_itself(a->get_requirement->member->binding->type);
    return implicit ? node(e->at, e->type->args[0], ty::UnwrapE{e}) : e;
}
const ty::Expr* Impl::try_coerce(const ty::Expr* e, ty::Type to) {
    if (to != nullptr && e->type != to && is_optional(e->type) && !open(to) && !is_optional(to))
        if (const ty::Expr* inner = opened(e); inner != e) return try_coerce(inner, to);
    if (to == nullptr || e->type == to || open(to)) return e;
    if (is_never(e->type)) return node(e->at, to, ty::IntrinsicE{"never", {e}, to});
    if (const auto* i = std::get_if<ty::IntegerE>(&e->form)) {
        if (ty::is_integer(prim(to)) && ty::is_integer(prim(e->type))) return node(e->at, to, *i);
        if (ty::is_float(prim(to))) return node(e->at, to, ty::FloatE{ty::is_signed(prim(e->type)) ? static_cast<double>(static_cast<std::int64_t>(i->value)) : static_cast<double>(i->value)});
    }
    if (const auto* f = std::get_if<ty::FloatE>(&e->form); f != nullptr && ty::is_float(prim(to))) return node(e->at, to, *f);
    if (is_optional(to)) {
        const ty::Type inner = to->args[0];
        if (is_optional(e->type)) {
            if (const ty::Expr* whole = is_optional(inner) ? try_coerce(e, inner) : nullptr) return node(e->at, to, ty::ConvertE{ty::Conversion::Wrap, whole});
            ty::Variable* inside = new_variable("", e->type->args[0], true);
            const ty::Expr* becomes = try_coerce(node(e->at, inside->type, ty::VariableE{inside}), inner);
            return becomes == nullptr ? nullptr : node(e->at, to, ty::ConvertE{ty::Conversion::WrapInside, e, inside, becomes});
        }
        const ty::Expr* v = try_coerce(e, inner);
        return v == nullptr ? nullptr : node(e->at, to, ty::ConvertE{ty::Conversion::Wrap, v});
    }
    if (to->form == ty::TypeForm::Existential) {
        if (!std::ranges::all_of(to->protocols, [&](const ty::Nominal* p) { return conforms(e->type, p); })) return nullptr;
        return node(e->at, to, ty::ConvertE{ty::Conversion::Erase, e});
    }
    if (is_class(to) && derives(e->type, to)) return node(e->at, to, ty::ConvertE{ty::Conversion::Upcast, e});
    if (to->form == ty::TypeForm::Function && e->type->form == ty::TypeForm::Function) {
        if (e->type->args != to->args || e->type->inout != to->inout || e->type->result != to->result || (e->type->throws && !to->throws)) return nullptr;
        return node(e->at, to, ty::ConvertE{ty::Conversion::Function, e});
    }
    if (to->form == ty::TypeForm::Tuple && e->type->form == ty::TypeForm::Tuple && to->args.size() == e->type->args.size()) {
        if (const auto* m = std::get_if<ty::MakeE>(&e->form)) {
            ty::MakeE out;
            for (std::size_t i = 0; i < m->fields.size(); ++i) {
                const ty::Expr* v = try_coerce(m->fields[i], to->args[i]);
                if (v == nullptr) return nullptr;
                out.fields.push_back(v);
            }
            return node(e->at, to, std::move(out));
        }
        if (to->args == e->type->args) return node(e->at, to, ty::ConvertE{ty::Conversion::Tuple, e});
    }
    return nullptr;
}

const ty::Expr* Impl::describe(const ty::Expr* e, bool debug) {
    if (!debug && is(e->type, "String")) return e;
    return node(e->at, string_(), ty::IntrinsicE{debug ? "debug_describe" : "describe", {e}, e->type});
}

// Whether a value has a place of its own that can be written (or, not for writing, stays where it is while it is read).
bool Impl::is_place(const ty::Expr* e, bool for_writing) const {
    if (const auto* v = std::get_if<ty::VariableE>(&e->form)) return !for_writing || !v->variable->constant;
    if (const auto* g = std::get_if<ty::GlobalE>(&e->form)) return !for_writing || !g->global->constant;
    if (const auto* f = std::get_if<ty::FieldE>(&e->form)) return f->of_class || is_place(f->object, for_writing);
    if (const auto* t = std::get_if<ty::ElementE>(&e->form)) return is_place(t->object, for_writing);
    if (const auto* u = std::get_if<ty::UnwrapE>(&e->form)) return is_place(u->of, for_writing);
    if (const auto* a = std::get_if<ty::AccessE>(&e->form)) return for_writing ? a->set != nullptr || a->address != nullptr || a->set_requirement : false;
    if (const auto* o = std::get_if<ty::ObservedE>(&e->form)) return for_writing && is_place(o->place, true);
    if (const auto* c = std::get_if<ty::ConvertE>(&e->form)) return c->kind == ty::Conversion::Upcast && is_place(c->of, for_writing);
    return false;
}
void Impl::want_place(const ty::Expr* e, Position at) {
    for (const ty::Expr* r = e;;) {
        if (const auto* v = std::get_if<ty::VariableE>(&r->form)) {
            const bool initialising = !places.empty() && places.back().function != nullptr && places.back().function->role == ty::Role::Initializer && v->variable == places.back().function->self_variable;
            if (v->variable->constant && !v->variable->declared_empty && !initialising) fail(at, "'" + (v->variable->name.empty() ? "this value" : v->variable->name) + "' cannot be changed: it is " + (v->variable->parameter ? "a parameter" : "a 'let'"));
            v->variable->assigned = true;
            return;
        }
        if (const auto* g = std::get_if<ty::GlobalE>(&r->form)) {
            if (g->global->constant) fail(at, "'" + g->global->name + "' cannot be changed: it is a 'let'");
            return;
        }
        if (const auto* f = std::get_if<ty::FieldE>(&r->form)) {
            const ty::Field& field = layout(f->object->type).fields[f->index];
            const bool initialising = !places.empty() && places.back().function != nullptr && places.back().function->role == ty::Role::Initializer && names.self == f->object->type;
            if (field.constant && !initialising) fail(at, "'" + field.name + "' cannot be changed: it is a 'let'");
            if (f->of_class) return;
            r = f->object;
        } else if (const auto* t = std::get_if<ty::ElementE>(&r->form)) r = t->object;
        else if (const auto* u = std::get_if<ty::UnwrapE>(&r->form)) r = u->of;
        else if (const auto* o = std::get_if<ty::ObservedE>(&r->form)) r = o->place;
        else if (const auto* c = std::get_if<ty::ConvertE>(&r->form); c != nullptr && c->kind == ty::Conversion::Upcast) r = c->of;
        else if (const auto* a = std::get_if<ty::AccessE>(&r->form)) {
            if (a->set == nullptr && a->address == nullptr && !a->set_requirement) fail(at, "this property can only be read");
            const bool changes = a->address != nullptr || (a->set != nullptr && a->set->mutating) || a->set_requirement;
            if (a->object == nullptr || !changes || is_class(a->object->type) || prim(a->object->type) == ty::Prim::Pointer) return;
            r = a->object;
        } else fail(at, "this value cannot be changed: it has no place of its own");
    }
}

// ---- types written as expressions

std::optional<ty::Type> Impl::as_type(const Expr& e) {
    if (const auto* n = std::get_if<NameExpr>(&e.form)) {
        if (n->args.empty() && (!lookup(n->name).empty() || n->name == "self" || n->name == "super")) return std::nullopt;
        const ty::Type t = find_type(n->name, names, n->args, e.at);
        return t == nullptr ? std::nullopt : std::optional(t);
    }
    if (const auto* m = std::get_if<MemberExpr>(&e.form)) {
        if (const auto* o = std::get_if<NameExpr>(&m->object->form); o != nullptr && (o->name == "Swift" || o->name == "Foundation") && lookup(o->name).empty() && !top_types.contains(o->name))
            if (const ty::Type t = find_type(m->name, TypeNames{}, m->args, e.at)) return t;
        const auto outer = as_type(*m->object);
        if (!outer || (*outer)->form != ty::TypeForm::Nominal) return std::nullopt;
        const auto [from, to] = (*outer)->nominal->by_name.equal_range(m->name);
        for (auto i = from; i != to; ++i)
            if (const auto k = (*outer)->nominal->members[i->second].kind; k == ty::MemberKind::Type || k == ty::MemberKind::Alias) return member_type(*outer, m->name, e.at);
        if (from == to)   // `S.Element`, which the type may have without saying so
            if (const ty::Type t = member_type(*outer, m->name, e.at)) return t;
        return std::nullopt;
    }
    if (const auto* a = std::get_if<ArrayLiteral>(&e.form); a != nullptr && a->elements.size() == 1) {   // `[Int]()`
        const auto of = as_type(*a->elements[0]);
        return of ? std::optional(prelude("Array", {*of})) : std::nullopt;
    }
    if (const auto* d = std::get_if<DictionaryLiteral>(&e.form); d != nullptr && d->entries.size() == 1) {
        const auto k = as_type(*d->entries[0].first), v = as_type(*d->entries[0].second);
        return k && v ? std::optional(prelude("Dictionary", {*k, *v})) : std::nullopt;
    }
    if (const auto* o = std::get_if<OptionalChain>(&e.form)) {   // `[Int?]()`
        const auto of = as_type(*o->of);
        return of ? std::optional(optional(*of)) : std::nullopt;
    }
    if (const auto* t = std::get_if<TupleExpr>(&e.form); t != nullptr && !t->elements.empty()) {
        std::vector<ty::Type> list;
        std::vector<std::string> labels;
        for (const Argument& a : t->elements) {
            const auto of = as_type(*a.value);
            if (!of) return std::nullopt;
            list.push_back(*of);
            labels.push_back(a.label.value_or(""));
        }
        return tuple(std::move(list), std::move(labels));
    }
    return std::nullopt;
}

// ---- what has no type of its own

bool Impl::literal(const Expr& e0) {
    const Expr& e = unbracketed(e0);
    if (std::holds_alternative<IntegerLiteral>(e.form) || std::holds_alternative<FloatLiteral>(e.form) || std::holds_alternative<NilLiteral>(e.form) || std::holds_alternative<ImplicitMember>(e.form)) return true;
    if (const auto* s = std::get_if<StringLiteral>(&e.form)) return s->parts.size() <= 1;
    if (const auto* p = std::get_if<PrefixExpr>(&e.form)) return p->op != "!" && literal(*p->of);
    if (const auto* b = std::get_if<BinaryExpr>(&e.form)) return literal(*b->left) && literal(*b->right);
    if (const auto* a = std::get_if<ArrayLiteral>(&e.form)) return std::ranges::all_of(a->elements, [](const Expr* x) { return literal(*x); });
    if (const auto* d = std::get_if<DictionaryLiteral>(&e.form)) return d->entries.empty();
    if (const auto* t = std::get_if<TernaryExpr>(&e.form)) return literal(*t->then) && literal(*t->otherwise);
    if (const auto* c = std::get_if<CallExpr>(&e.form)) return std::holds_alternative<ImplicitMember>(c->callee->form);
    if (const auto* m = std::get_if<MemberExpr>(&e.form)) return std::holds_alternative<ImplicitMember>(m->object->form);
    return false;
}
bool Impl::literal_float(const Expr& e0) {
    const Expr& e = unbracketed(e0);
    if (std::holds_alternative<FloatLiteral>(e.form)) return true;
    if (const auto* p = std::get_if<PrefixExpr>(&e.form)) return literal_float(*p->of);
    if (const auto* b = std::get_if<BinaryExpr>(&e.form)) return literal_float(*b->left) || literal_float(*b->right);
    return false;
}

// `let id: UserId = "x"` where `UserId: ExpressibleByStringLiteral`
const ty::Expr* Impl::from_literal(const Expr& e, ty::Type wanted) {
    if (wanted == nullptr || wanted->form != ty::TypeForm::Nominal || wanted->nominal->of_prelude || open(wanted)) return nullptr;
    const auto can = [&, all = protocols_of(wanted)](std::string_view protocol) { return std::ranges::find(all, protocol_named(protocol)) != all.end(); };
    const auto make_ = [&](std::vector<Argument> args) { return initialise(e.at, wanted, args, 0, nullptr); };
    if (std::holds_alternative<IntegerLiteral>(e.form)) return can("ExpressibleByIntegerLiteral") ? make_({{"integerLiteral", &e}}) : can("ExpressibleByFloatLiteral") ? make_({{"floatLiteral", &e}}) : nullptr;
    if (std::holds_alternative<FloatLiteral>(e.form)) return can("ExpressibleByFloatLiteral") ? make_({{"floatLiteral", &e}}) : nullptr;
    if (std::holds_alternative<BooleanLiteral>(e.form)) return can("ExpressibleByBooleanLiteral") ? make_({{"booleanLiteral", &e}}) : nullptr;
    if (std::holds_alternative<NilLiteral>(e.form)) return can("ExpressibleByNilLiteral") ? make_({{"nilLiteral", arena.make<Expr>(Expr{e.at, TupleExpr{}})}}) : nullptr;
    if (std::holds_alternative<StringLiteral>(e.form)) return can("ExpressibleByStringLiteral") ? make_({{"stringLiteral", &e}}) : nullptr;
    if (const auto* a = std::get_if<ArrayLiteral>(&e.form)) {
        if (can("OptionSet")) {
            std::vector<Candidate> of;
            for (const Found& f : members(wanted, "_of", true)) of.push_back({.decl = f.member->decl, .function = &std::get<FunctionDecl>(f.member->decl->form), .member = f.member, .self = f.self, .distance = f.distance});
            return pick(e.at, "_of", of, {{std::nullopt, &e}}, 0, wanted);
        }
        if (!can("ExpressibleByArrayLiteral")) return nullptr;
        std::vector<Argument> args;
        for (const Expr* x : a->elements) args.push_back({args.empty() ? std::optional<std::string>("arrayLiteral") : std::nullopt, x});
        return make_(std::move(args));
    }
    if (const auto* d = std::get_if<DictionaryLiteral>(&e.form); d != nullptr && can("ExpressibleByDictionaryLiteral")) {
        std::vector<Argument> args;
        for (const auto& [key, value] : d->entries)
            args.push_back({args.empty() ? std::optional<std::string>("dictionaryLiteral") : std::nullopt, arena.make<Expr>(Expr{e.at, TupleExpr{{{std::nullopt, key}, {std::nullopt, value}}}})});
        return make_(std::move(args));
    }
    return nullptr;
}

// ---- chains: `a?.b`

const Expr* Impl::open_link(const Expr& e) const {
    const Expr* inner = nullptr;
    if (const auto* m = std::get_if<MemberExpr>(&e.form)) inner = m->object;
    else if (const auto* c = std::get_if<CallExpr>(&e.form)) inner = c->callee;
    else if (const auto* s = std::get_if<SubscriptExpr>(&e.form)) inner = s->object;
    else if (const auto* a = std::get_if<AssignExpr>(&e.form)) inner = a->target;
    else if (const auto* o = std::get_if<OptionalChain>(&e.form)) {
        if (chained.contains(&e)) return nullptr;
        const Expr* below = open_link(*o->of);
        return below != nullptr ? below : &e;
    }
    return inner == nullptr ? nullptr : open_link(*inner);
}
const ty::Expr* Impl::chain(const Expr& e, const Expr& link, ty::Type expected) {
    const ty::Expr* base = check(*std::get<OptionalChain>(link.form).of);
    if (!is_optional(base->type)) fail(link.at, "'?' is for a value that may be nil, and this is " + ty::to_text(base->type));
    ty::Variable* inside = new_variable("", base->type->args[0], !is_place(base, true));
    chained[&link] = inside;
    const ty::Type inner = expected != nullptr && is_optional(expected) ? expected->args[0] : nullptr;
    const ty::Expr* rest = nullptr;
    try {
        rest = check(e, inner);
    } catch (...) {
        chained.erase(&link);
        throw;
    }
    chained.erase(&link);
    if (inside->assigned && !is_class(inside->type)) {
        want_place(base, link.at);
        inside->by_address = true;
    }
    const bool flat = is_optional(rest->type);
    return node(e.at, flat ? rest->type : optional(rest->type), ty::ChainE{base, inside, rest, flat});
}

// ---- expressions

const ty::Expr* Impl::check(const Expr& e, ty::Type expected) {
    struct Deeper {
        int& d;
        explicit Deeper(int& depth_) : d(depth_) { ++d; }
        ~Deeper() { --d; }
    } deeper(depth);
    if (depth > kDeepest) fail(e.at, "the program nests too deeply");
    if (const Expr* link = open_link(e)) {
        if (const auto t = as_type(e); !t) return chain(e, *link, expected);
    }
    return check_form(e, expected);
}

const ty::Expr* Impl::check_form(const Expr& e, ty::Type expected) {
    const Position at = e.at;
    ty::Type wanted = expected;   // what a literal is, if its surroundings say
    while (wanted != nullptr && is_optional(wanted)) wanted = wanted->args[0];
    if (const ty::Expr* own = from_literal(e, std::holds_alternative<NilLiteral>(e.form) ? expected : wanted)) return own;
    if (const auto* i = std::get_if<IntegerLiteral>(&e.form)) {
        if (wanted != nullptr && ty::is_float(prim(wanted))) return node(at, wanted, ty::FloatE{static_cast<double>(i->value)});
        const ty::Type t = wanted != nullptr && ty::is_integer(prim(wanted)) ? wanted : int_();
        const unsigned bits = ty::bits_of(prim(t)) - (ty::is_signed(prim(t)) ? 1 : 0);
        if (bits < 64 && i->value >> bits != 0) fail(at, "the number " + std::to_string(i->value) + " does not fit " + ty::to_text(t));
        return node(at, t, ty::IntegerE{i->value});
    }
    if (const auto* f = std::get_if<FloatLiteral>(&e.form)) return node(at, wanted != nullptr && ty::is_float(prim(wanted)) ? wanted : double_(), ty::FloatE{f->value});
    if (const auto* b = std::get_if<BooleanLiteral>(&e.form)) return node(at, bool_(), ty::BoolE{b->value});
    if (std::holds_alternative<NilLiteral>(e.form)) {
        if (expected == nullptr || !is_optional(expected)) fail(at, expected == nullptr ? "what this 'nil' is of cannot be told here" : "nil is given where " + ty::to_text(expected) + " is needed");
        return node(at, expected, ty::CaseE{0, {}});
    }
    if (const auto* s = std::get_if<StringLiteral>(&e.form)) {
        const bool character = wanted != nullptr && is(wanted, "Character");
        if (wanted != nullptr && wanted->form == ty::TypeForm::Nominal && wanted->nominal->of_prelude && wanted->nominal->path == "Unicode.Scalar" && s->parts.size() == 1)
            return node(at, wanted, ty::UnwrapE{check(*arena.make<Expr>(Expr{at, MemberExpr{arena.make<Expr>(Expr{at, MemberExpr{&e, "unicodeScalars", {}}}), "first", {}}}))});
        if (s->parts.empty()) return node(at, string_(), ty::StringE{});
        if (s->parts.size() == 1 && std::holds_alternative<std::string>(s->parts[0])) return node(at, character ? wanted : string_(), ty::StringE{std::get<std::string>(s->parts[0])});
        ty::JoinE j;
        for (const auto& p : s->parts) {
            if (const auto* t = std::get_if<std::string>(&p)) {
                if (!t->empty()) j.parts.push_back(node(at, string_(), ty::StringE{*t}));
            } else j.parts.push_back(describe(check(*std::get<const Expr*>(p))));
        }
        return node(at, string_(), std::move(j));
    }
    if (const auto* n = std::get_if<NameExpr>(&e.form)) return name(e, *n, expected);
    if (const auto* m = std::get_if<ImplicitMember>(&e.form)) return implicit_member(e, m->name, expected);
    if (const auto* m = std::get_if<MemberExpr>(&e.form)) return member(e, *m, expected);
    if (const auto* c = std::get_if<CallExpr>(&e.form)) return call(e, *c, expected);
    if (const auto* s = std::get_if<SubscriptExpr>(&e.form)) return subscript(e, *s, expected);
    if (const auto* u = std::get_if<ForceUnwrap>(&e.form)) {
        const ty::Expr* v = check(*u->of, expected != nullptr ? optional(expected) : nullptr);
        if (!is_optional(v->type)) fail(at, "'!' is for a value that may be nil, and this is " + ty::to_text(v->type));
        return node(at, v->type->args[0], ty::UnwrapE{v});
    }
    if (std::holds_alternative<OptionalChain>(e.form)) {
        ty::Variable* v = chained.at(&e);
        return node(at, v->type, ty::VariableE{v});
    }
    if (const auto* p = std::get_if<PrefixExpr>(&e.form)) {
        if (p->op == "!") return node(at, bool_(), ty::PrimitiveE{ty::Op::Not, check_to(*p->of, bool_())});
        const Expr& of = unbracketed(*p->of);
        if (p->op == "-")
            if (const auto* i = std::get_if<IntegerLiteral>(&of.form)) {
                if (wanted != nullptr && ty::is_float(prim(wanted))) return node(at, wanted, ty::FloatE{-static_cast<double>(i->value)});
                const ty::Type t = wanted != nullptr && ty::is_integer(prim(wanted)) ? wanted : int_();
                const std::uint64_t most = ty::is_signed(prim(t)) ? std::uint64_t{1} << (ty::bits_of(prim(t)) - 1) : 0;
                if (i->value > most) fail(at, "the number -" + std::to_string(i->value) + " does not fit " + ty::to_text(t));
                return node(at, t, ty::IntegerE{0 - i->value});
            }
        const ty::Expr* v = opened(check(*p->of, expected));
        if (p->op == "+" && is_number(v->type)) return v;
        if (p->op == "-" && (ty::is_signed(prim(v->type)) || ty::is_float(prim(v->type)))) return node(at, v->type, ty::PrimitiveE{ty::Op::Neg, v});
        if (p->op == "~" && ty::is_integer(prim(v->type))) return node(at, v->type, ty::PrimitiveE{ty::Op::Complement, v});
        if (const ty::Expr* r = user_operator(at, p->op, {v}, expected)) return r;
        fail(at, "'" + p->op + "' is not for " + ty::to_text(v->type));
    }
    if (const auto* p = std::get_if<PostfixExpr>(&e.form); p != nullptr && p->op != "...") {
        const ty::Expr* v = check(*p->of);
        if (const ty::Expr* r = user_operator(at, p->op, {v}, expected)) return r;
        fail(at, "'" + p->op + "' is not for " + ty::to_text(v->type));
    }
    if (std::holds_alternative<PostfixExpr>(e.form)) fail(at, "a range with one end is for a subscript or a pattern only");
    if (std::holds_alternative<InOutExpr>(e.form)) fail(at, "'&' is for an argument");
    if (const auto* b = std::get_if<BinaryExpr>(&e.form)) return binary(e, *b, expected);
    if (const auto* a = std::get_if<AssignExpr>(&e.form)) return assign(e, *a);
    if (const auto* t = std::get_if<TernaryExpr>(&e.form)) {
        const ty::Expr* c = check_to(*t->condition, bool_());
        const ty::Expr *then = nullptr, *otherwise = nullptr;
        if (expected != nullptr && open(expected)) expected = nullptr;
        if (expected == nullptr && std::holds_alternative<NilLiteral>(t->then->form) != std::holds_alternative<NilLiteral>(t->otherwise->form)) {   // `found ? x : nil`
            const bool first = std::holds_alternative<NilLiteral>(t->then->form);
            const ty::Type of = check(first ? *t->otherwise : *t->then)->type;
            expected = is_optional(of) ? of : optional(of);
        }
        if (expected == nullptr && literal(*t->then) && !literal(*t->otherwise)) {
            otherwise = check(*t->otherwise);
            then = check(*t->then, otherwise->type);
        } else {
            then = check(*t->then, expected);
            otherwise = check(*t->otherwise, expected != nullptr ? expected : then->type);
        }
        const ty::Type both = expected != nullptr && !open(expected) && try_coerce(then, expected) != nullptr && try_coerce(otherwise, expected) != nullptr ? expected : try_coerce(otherwise, then->type) != nullptr ? then->type : otherwise->type;
        return node(at, both, ty::TernaryE{c, coerce(then, both), coerce(otherwise, both)});
    }
    if (const auto* c = std::get_if<CastExpr>(&e.form)) return cast(e, *c);
    if (const auto* t = std::get_if<TryExpr>(&e.form)) {
        if (places.empty()) fail(at, "'try' belongs in a function");
        const bool all = t->kind != TryKind::Plain;
        const std::size_t here = places.size() - 1;
        ++places[here].tries;
        if (all) ++places[here].catches;
        const ty::Expr* v = check(*t->of, t->kind == TryKind::Optional && expected != nullptr && is_optional(expected) ? expected->args[0] : expected);
        --places[here].tries;
        if (all) --places[here].catches;
        const ty::Type type = t->kind == TryKind::Optional ? (is_optional(v->type) ? v->type : optional(v->type)) : v->type;
        return node(at, type, ty::TryE{t->kind, v});
    }
    if (std::holds_alternative<AwaitExpr>(e.form)) fail(at, "'await' is not supported yet");
    if (const auto* c = std::get_if<ClosureExpr>(&e.form)) return closure(e, *c, expected);
    if (const auto* a = std::get_if<ArrayLiteral>(&e.form)) return array(e, *a, expected);
    if (const auto* d = std::get_if<DictionaryLiteral>(&e.form)) return dictionary(e, *d, expected);
    if (const auto* b = std::get_if<BranchExpr>(&e.form)) return branches(e, *b, expected);
    const auto& t = std::get<TupleExpr>(e.form);
    if (t.elements.size() == 1 && !t.elements[0].label) return check(*t.elements[0].value, expected);
    ty::MakeE m;
    std::vector<ty::Type> list;
    std::vector<std::string> labels;
    const bool known = wanted != nullptr && wanted->form == ty::TypeForm::Tuple && wanted->args.size() == t.elements.size();
    for (std::size_t i = 0; i < t.elements.size(); ++i) {
        const ty::Expr* v = check(*t.elements[i].value, known ? wanted->args[i] : nullptr);
        if (known && !open(wanted->args[i])) v = coerce(v, wanted->args[i]);
        m.fields.push_back(v);
        list.push_back(v->type);
        labels.push_back(t.elements[i].label.value_or(known && i < wanted->labels.size() ? wanted->labels[i] : ""));
    }
    return node(at, tuple(std::move(list), std::move(labels)), std::move(m));
}

const ty::Expr* Impl::name(const Expr& e, const NameExpr& n, ty::Type expected) {
    const Position at = e.at;
    if (n.name.starts_with('$') && n.name.size() > 1 && !shorthand.empty()) {
        const std::size_t i = std::stoul(n.name.substr(1));
        // (`zip(a, b).map { $0 + $1 }`: the closure is given one pair, and names its parts)
        if (const auto& all = shorthand.back(); all.size() == 1 && i > 0 && all[0]->type->form == ty::TypeForm::Tuple && i < all[0]->type->args.size()) throw NamesParts{shorthand.size()};
        if (i >= shorthand.back().size()) fail(at, "this closure is given " + std::to_string(shorthand.back().size()) + " values: there is no '" + n.name + "'");
        return use(shorthand.back()[i], at);
    }
    if (n.name == "self") {
        if (const ty::Expr* s = self_value(at)) return s;
        if (names.self != nullptr) return node(at, metatype(names.self), ty::TypeE{});
        fail(at, "there is no 'self' here");
    }
    const auto as_value = [&](ty::Function* f, const ty::Expr* self) {
        std::vector<ty::Type> params;
        std::vector<bool> inout;
        for (const ty::Variable* p : f->params) {
            params.push_back(p->type);
            inout.push_back(p->by_address);
        }
        f->used_as_value = true;
        return node(at, function(std::move(params), f->result, f->throws, std::move(inout)), ty::FunctionE{f, self});
    };
    if (const auto named = lookup(n.name); !named.empty()) {
        if (const auto* v = std::get_if<ty::Variable*>(&named[0])) return use(*v, at);
        ty::Function* f = std::get<ty::Function*>(named[0]);
        if (local_places.contains(f)) fail(at, "a function with type parameters inside another as a value is not supported yet: write a closure that calls it");
        use(f);
        return as_value(f, nullptr);
    }
    if (names.self != nullptr) {
        const ty::Expr* self = self_value(at);
        if (self != nullptr) {
            if (const auto found = members(self->type, n.name, false); !found.empty()) return read_member(at, self, self->type, found[0], false);
        } else if (const ty::Expr* v = static_member(at, names.self, n.name, expected)) return v;
        for (const ty::Nominal* o = names.in != nullptr ? names.in->outer : nullptr; o != nullptr; o = o->outer)   // (a static of the type around this one)
            if (o->param_names.empty())
                if (const ty::Expr* v = static_member(at, nominal(o), n.name, nullptr)) return v;
    }
    if (const auto v = top_variables.find(n.name); v != top_variables.end()) return use(v->second, at);
    if (top_level != nullptr && top_level->by_name.contains(n.name)) return static_member(at, nominal(top_level), n.name, nullptr);
    const auto [from, to] = top_functions.equal_range(n.name);
    const Decl* chosen = nullptr;
    for (auto i = from; i != to; ++i) {
        const auto& f = std::get<FunctionDecl>(i->second->form);
        if (!f.generics.params.empty()) {   // `max` where a `(Int, Int) -> Int` is wanted
            if (expected == nullptr || expected->form != ty::TypeForm::Function || open(expected) || expected->args.size() != f.params.size()) continue;
            TypeNames there;
            for (const GenericParam& g : f.generics.params) there.known[g.name] = variable(g.name);
            std::map<std::string, ty::Type, std::less<>> known;
            for (std::size_t p = 0; p < f.params.size(); ++p) unify(resolve(*f.params[p].type, there), expected->args[p], known);
            std::vector<ty::Type> args;
            for (const GenericParam& g : f.generics.params)
                if (known.contains(g.name)) args.push_back(known[g.name]);
            if (args.size() == f.generics.params.size()) return as_value(instance(i->second, f, nullptr, nullptr, {}, args), nullptr);
            continue;
        }
        if (chosen != nullptr && expected != nullptr && expected->form == ty::TypeForm::Function) {
            ty::Function* g = instance(i->second, f, nullptr, nullptr, {}, {});
            if (std::ranges::equal(g->params, expected->args, {}, &ty::Variable::type)) chosen = i->second;
        } else if (chosen == nullptr) chosen = i->second;
    }
    if (chosen != nullptr) return as_value(instance(chosen, std::get<FunctionDecl>(chosen->form), nullptr, nullptr, {}, {}), nullptr);
    if (const auto t = as_type(e)) return node(at, metatype(*t), ty::TypeE{});
    fail(at, "there is no '" + n.name + "' here");
}

const ty::Expr* Impl::static_member(Position at, ty::Type of, const std::string& name, ty::Type expected) {
    if (of->form != ty::TypeForm::Nominal && of->form != ty::TypeForm::Existential) return nullptr;
    for (const Found& f : members(of, name, true)) {
        const ty::Member& m = *f.member;
        if (m.kind == ty::MemberKind::Case) {
            ty::Type t = f.self;
            if (open(t) && expected != nullptr) {
                ty::Type x = expected;
                if (x->form == ty::TypeForm::Nominal && x->nominal != t->nominal && is_optional(x)) x = x->args[0];
                if (x->form == ty::TypeForm::Nominal && x->nominal == t->nominal) t = x;
            }
            if (!m.element->values.empty()) {   // the case as a function of what it holds
                if (open(t)) fail(at, "the types '" + ty::to_text(t) + "' is made with cannot be told here");
                auto* cl = arena.make<ty::Closure>();
                cl->id = ++next_id;
                cl->outer = places.empty() ? nullptr : places.back().owner();
                ty::CaseE made{m.index, {}};
                std::vector<ty::Type> params;
                for (const ty::Type v : layout(t).cases[m.index].values) {
                    ty::Variable* p = new_variable("value", v, true);
                    p->parameter = true;
                    p->owner = cl;
                    cl->params.push_back(p);
                    params.push_back(v);
                    made.args.push_back(node(at, v, ty::VariableE{p}));
                }
                cl->type = function(std::move(params), t, false);
                cl->body.push_back(stmt_node(at, ty::ReturnS{node(at, t, std::move(made))}));
                return node(at, cl->type, ty::ClosureE{cl});
            }
            if (open(t)) fail(at, "the types '" + ty::to_text(t) + "' is made with cannot be told here");
            return node(at, t, ty::CaseE{m.index, {}});
        }
        if (m.kind == ty::MemberKind::Variable) {
            if (open(f.self)) fail(at, "the types '" + ty::to_text(f.self) + "' is of cannot be told here");
            if (m.stored) {
                const ty::Global* g = global(m, f.self);
                const ty::Expr* place = node(at, g->type, ty::GlobalE{g});
                const ty::Function *will = accessor(m, f.self, "willSet"), *did = accessor(m, f.self, "didSet");
                const bool own = !places.empty() && places.back().function != nullptr && (places.back().function == will || places.back().function == did);
                return (will != nullptr || did != nullptr) && !own ? node(at, g->type, ty::ObservedE{place, nullptr, will, did}) : place;
            }
            ty::AccessE a;
            a.get = accessor(m, f.self, "get");
            a.set = accessor(m, f.self, "set");
            if (a.get == nullptr) continue;
            return node(at, a.get->result, std::move(a));
        }
        if (m.kind == ty::MemberKind::Function) {
            const auto& fd = std::get<FunctionDecl>(m.decl->form);
            if (!fd.generics.params.empty()) fail(at, "a function with type parameters as a value is not supported yet");
            ty::Function* fn = instance(m.decl, fd, &m, f.self, names_in(m, f.self), {});
            std::vector<ty::Type> params;
            for (const ty::Variable* p : fn->params) params.push_back(p->type);
            fn->used_as_value = true;
            return node(at, function(std::move(params), fn->result, fn->throws), ty::FunctionE{fn, nullptr});
        }
    }
    return nullptr;
}

const ty::Expr* Impl::implicit_member(const Expr& e, const std::string& name, ty::Type expected) {
    if (expected == nullptr) fail(e.at, "the type '." + name + "' is of cannot be told here");
    if (const ty::Expr* v = static_member(e.at, expected, name, expected)) return v;
    if (is_optional(expected))
        if (const ty::Expr* v = static_member(e.at, expected->args[0], name, expected->args[0])) return v;
    if (expected->form == ty::TypeForm::Existential)
        for (const ty::Nominal* p : expected->protocols)
            if (const ty::Expr* v = static_member(e.at, existential({p}), name, nullptr)) return v;
    fail(e.at, ty::to_text(expected) + " has no '" + name + "'");
}

const ty::Expr* Impl::read_member(Position at, const ty::Expr* object, ty::Type, const Found& found, bool super) {
    const ty::Member& m = *found.member;
    const bool requirement = m.owner->kind == TypeKind::Protocol && m.extension == nullptr;
    if (m.kind == ty::MemberKind::Function) {
        const auto& fd = std::get<FunctionDecl>(m.decl->form);
        if (!fd.generics.params.empty() || requirement) fail(at, "this method as a value is not supported yet: write a closure that calls it");
        ty::Function* fn = instance(m.decl, fd, &m, found.self, names_in(m, found.self), {});
        if (fn->mutating && !is_class(found.self)) fail(at, "a method that changes its value cannot be taken as a value");
        std::vector<ty::Type> params;
        std::vector<bool> inout;
        for (const ty::Variable* p : fn->params) {
            params.push_back(p->type);
            inout.push_back(p->by_address);
        }
        fn->used_as_value = true;
        return node(at, function(std::move(params), fn->result, fn->throws, std::move(inout)), ty::FunctionE{fn, coerce(object, found.self)});
    }
    if (m.kind != ty::MemberKind::Variable) fail(at, "'" + m.name + "' cannot be read this way");
    if (requirement) {
        ty::AccessE a;
        a.object = object;
        for (const ty::Requirement& r : requirements_of(found.self))
            if (r.member == &m) (r.role == ty::Role::Setter ? a.set_requirement : a.get_requirement) = r;
        const ty::Type t = a.get_requirement->type->result;
        return node(at, t, std::move(a));
    }
    object = coerce(object, found.self);
    const bool replaced = m.stored && !super && is_class(found.self) && overridden.contains(m.decl) &&
                          !(!places.empty() && places.back().function != nullptr && places.back().function->role == ty::Role::Initializer && names.self == found.self);
    if (m.stored && !replaced) {
        const std::uint32_t i = *field_index(found.self, &m);
        const ty::Field& f = layout(found.self).fields[i];
        const ty::Expr* place = node(at, f.type, ty::FieldE{object, i, is_class(found.self), f.weak});
        if (has_modifier(*m.decl, "lazy")) {   // made when it is first read
            const ty::Expr* value = elsewhere(source_of_member(m), names_in(m, found.self), [&] {
                bind("self", std::holds_alternative<ty::VariableE>(object->form) ? std::get<ty::VariableE>(object->form).variable : new_variable("self", object->type, true));
                return check_to(*m.binding->initial, f.type->args[0]);
            });
            if (!std::holds_alternative<ty::VariableE>(object->form)) fail(at, "a lazy property is read through a variable for now");
            want_place(place, at);
            ty::IfS make;
            make.conditions.push_back({node(at, bool_(), ty::IntrinsicE{"is_nil", {place}, nullptr}), nullptr});
            make.then.push_back(stmt_node(at, ty::ExprS{node(at, void_(), ty::AssignE{place, coerce(value, f.type)})}));
            return node(at, f.type->args[0], ty::SequenceE{{stmt_node(at, std::move(make))}, node(at, f.type->args[0], ty::UnwrapE{place})});
        }
        const ty::Function *will = accessor(m, found.self, "willSet"), *did = accessor(m, found.self, "didSet");
        const bool own = !places.empty() && places.back().function != nullptr && (places.back().function == will || places.back().function == did || (places.back().function->role == ty::Role::Initializer && names.self == found.self));
        if ((will != nullptr || did != nullptr) && !own) return node(at, f.type, ty::ObservedE{place, object, will, did});
        return place;
    }
    ty::AccessE a;
    a.object = object;
    a.get = accessor(m, found.self, "get");
    a.set = accessor(m, found.self, "set");
    a.address = accessor(m, found.self, "unsafeAddress");
    a.dynamic = !super && is_class(found.self) && overridden.contains(m.decl);
    const ty::Type t = a.get != nullptr ? a.get->result : a.address->result->args[0];
    return node(at, t, std::move(a));
}

const ty::Expr* Impl::member(const Expr& e, const MemberExpr& m, ty::Type expected) {
    const Position at = e.at;
    if (m.name == "self") {
        if (const auto t = as_type(*m.object)) return node(at, metatype(*t), ty::TypeE{});
        return check(*m.object, expected);
    }
    if (const auto t = as_type(e)) return node(at, metatype(*t), ty::TypeE{});
    if (const auto* o = std::get_if<NameExpr>(&m.object->form); o != nullptr && o->name == "super") {
        const ty::Expr* self = self_value(at);
        const ty::Type base = self != nullptr ? base_class(self->type) : nullptr;
        if (base == nullptr) fail(at, "there is no class above this one");
        const auto found = members(base, m.name, false);
        if (found.empty()) fail(at, ty::to_text(base) + " has no '" + m.name + "'");
        return read_member(at, coerce(self, base), base, found[0], true);
    }
    if (const auto t = as_type(*m.object); t && m.name == "init") {   // `String.init`: a function that makes one
        if (expected == nullptr || expected->form != ty::TypeForm::Function) fail(at, "what this initialiser is given cannot be told here: write a closure that calls it");
        CallExpr made{m.object, {}, 0};
        for (std::size_t i = 0; i < expected->args.size(); ++i) made.args.push_back({std::nullopt, arena.make<Expr>(Expr{at, NameExpr{"$" + std::to_string(i), {}}})});
        ClosureExpr c;
        c.body.push_back(arena.make<Stmt>(Stmt{at, std::nullopt, ExprStmt{arena.make<Expr>(Expr{at, std::move(made)})}}));
        return check(*arena.make<Expr>(Expr{at, std::move(c)}), expected);
    }
    if (const auto t = as_type(*m.object)) {
        ty::Type of = *t;
        if (open(of) && expected != nullptr && expected->form == ty::TypeForm::Nominal && of->form == ty::TypeForm::Nominal && expected->nominal == of->nominal) of = expected;
        if (const ty::Expr* v = static_member(at, of, m.name, expected)) return v;
        fail(at, ty::to_text(of) + " has no '" + m.name + "'");
    }
    const ty::Expr* object = check(*m.object, std::holds_alternative<ImplicitMember>(m.object->form) ? expected : nullptr);
    if (is_optional(object->type) && members(object->type, m.name, false).empty()) object = opened(object);
    if (object->type->form == ty::TypeForm::Tuple) {
        const auto& labels = object->type->labels;
        std::size_t i = object->type->args.size();
        if (!m.name.empty() && std::ranges::all_of(m.name, [](char c) { return c >= '0' && c <= '9'; })) i = std::stoul(m.name);
        else if (const auto l = std::ranges::find(labels, m.name); l != labels.end()) i = static_cast<std::size_t>(l - labels.begin());
        if (i >= object->type->args.size()) fail(at, ty::to_text(object->type) + " has no '" + m.name + "'");
        return node(at, object->type->args[i], ty::ElementE{object, static_cast<std::uint32_t>(i)});
    }
    if (object->type->form == ty::TypeForm::Metatype) {
        if (const ty::Expr* v = static_member(at, object->type->args[0], m.name, expected)) return v;
        fail(at, ty::to_text(object->type->args[0]) + " has no '" + m.name + "'");
    }
    // what an enumeration has without its saying so
    if (object->type->form == ty::TypeForm::Nominal && object->type->nominal->kind == TypeKind::Enum && m.name == "rawValue")
        if (const ty::Layout& l = layout(object->type); l.raw != nullptr) return node(at, l.raw, ty::IntrinsicE{"raw_value", {object}, object->type});
    const auto found = members(object->type, m.name, false);
    if (found.empty()) {
        if (m.name == "hashValue") return node(at, int_(), ty::IntrinsicE{"hashOf", {object}, nullptr});
        if (m.name == "localizedDescription") return describe(object);
        fail(at, "a value of type " + ty::to_text(object->type) + " has no '" + m.name + "'" + (is_optional(object->type) ? " (it may be nil: unwrap it with ? or !)" : ""));
    }
    return read_member(at, object, object->type, found[0], false);
}

const ty::Expr* Impl::subscript(const Expr& e, const SubscriptExpr& s, ty::Type expected) {
    const ty::Expr* object = opened(check(*s.object));
    std::vector<Candidate> list;
    if (object->type->form == ty::TypeForm::Metatype) fail(e.at, "a type's subscript is not supported yet");
    for (const Found& f : members(object->type, "subscript", false)) list.push_back({.decl = f.member->decl, .function = &std::get<FunctionDecl>(f.member->decl->form), .member = f.member, .self = f.self, .distance = f.distance, .object = object});
    if (list.empty()) fail(e.at, "a value of type " + ty::to_text(object->type) + " has no subscript" + (is_optional(object->type) ? " (it may be nil: unwrap it with ? or !)" : ""));
    // which one: as a call is chosen, but what it gives is a place
    std::vector<std::pair<const Candidate*, ty::AccessE>> fit;
    std::string why;
    int least = 0;
    std::pair<const Candidate*, ty::AccessE> best{nullptr, {}};
    ty::Type type = nullptr;
    for (const Candidate& c : list) {
        const auto m = match(c.function->params, s.args, 0, true);
        if (!m) continue;
        const std::size_t open_places = places.size(), open_scopes = scopes.size(), open_short = shorthand.size();
        const std::string_view in = file;
        const TypeNames there = names;
        const auto depth_before = depth;
        try {
            ty::AccessE a;
            a.object = coerce(object, c.self);
            int cost = c.distance;
            const std::string_view theirs = source_of.at(c.decl)->file;
            std::vector<ty::Type> wanted;
            std::vector<bool> by_need;   // `@autoclosure`
            {
                const std::string_view mine = std::exchange(file, theirs);
                for (const Param& p : c.function->params) {
                    const auto* q = std::get_if<QualifiedType>(&p.type->form);
                    by_need.push_back(q != nullptr && q->word == "@autoclosure");
                    wanted.push_back(resolve(*p.type, names_in(*c.member, c.self)));
                }
                file = mine;
            }
            for (std::size_t p = 0; p < wanted.size(); ++p) {
                if (!m->given[p]) {
                    a.args.push_back(default_value(c.function->params[p], wanted[p], source_of.at(c.decl), names_in(*c.member, c.self)));
                    continue;
                }
                const Expr& arg = *m->args[p][0]->value;
                const ty::Expr* v;
                const auto* post = std::get_if<PostfixExpr>(&arg.form);
                const auto* pre = std::get_if<PrefixExpr>(&arg.form);
                const auto half = [&](std::string_view type_name, const Expr* of) {   // `a[2...]`, `a[..<n]`
                    if (!is(wanted[p], type_name)) fail(arg.at, mismatch(prelude(type_name, {int_()}), wanted[p]));
                    return node(arg.at, wanted[p], ty::MakeE{{check_to(*of, wanted[p]->args[0])}});
                };
                if (post != nullptr && post->op == "...") v = half("PartialRangeFrom", post->of);
                else if (pre != nullptr && pre->op == "..<") v = half("PartialRangeUpTo", pre->of);
                else if (pre != nullptr && pre->op == "...") v = half("PartialRangeThrough", pre->of);
                else if (by_need[p]) {
                    auto* cl = arena.make<ty::Closure>();
                    cl->id = ++next_id;
                    cl->outer = places.empty() ? nullptr : places.back().owner();
                    places.push_back({.closure = cl, .result = wanted[p]->result, .throws = wanted[p]->throws});
                    const ty::Expr* made = check_to(arg, wanted[p]->result);
                    places.pop_back();
                    cl->type = wanted[p];
                    cl->body.push_back(stmt_node(arg.at, ty::ReturnS{made}));
                    v = node(arg.at, cl->type, ty::ClosureE{cl});
                } else v = check_to(arg, wanted[p]);
                cost += 100 * cost_of(v);
                a.args.push_back(v);
            }
            const ty::Type result = [&] {
                const std::string_view mine = std::exchange(file, theirs);
                const ty::Type r = resolve(*c.function->result, names_in(*c.member, c.self));
                file = mine;
                return r;
            }();
            if (expected != nullptr && !open(expected) && result != expected) cost += is_optional(expected) && expected->args[0] == result ? 5 : 1000;
            if (best.first == nullptr || cost < least) {
                least = cost;
                best = {&c, std::move(a)};
                type = result;
            }
        } catch (const ParseError& x) {
            if (why.empty()) why = x.what();
            places.resize(open_places);
            scopes.resize(open_scopes);
            shorthand.resize(open_short);
            file = in;
            names = there;
            depth = depth_before;
        }
    }
    if (best.first == nullptr) fail(e.at, why.empty() ? "no subscript of " + ty::to_text(object->type) + " takes these arguments" : why);
    const Candidate& c = *best.first;
    ty::AccessE a = std::move(best.second);
    if (c.member->owner->kind == TypeKind::Protocol && c.member->extension == nullptr) {
        for (const ty::Requirement& r : requirements_of(c.self))
            if (r.member == c.member) (r.role == ty::Role::Setter ? a.set_requirement : a.get_requirement) = r;
    } else {
        a.get = accessor(*c.member, c.self, "get");
        a.set = accessor(*c.member, c.self, "set");
        a.address = accessor(*c.member, c.self, "unsafeAddress");
        a.dynamic = is_class(c.self) && overridden.contains(c.decl);
    }
    return node(e.at, type, std::move(a));
}

// ---- operators

const ty::Expr* Impl::user_operator(Position at, const std::string& op, std::vector<const ty::Expr*> args, ty::Type expected) {
    std::vector<Candidate> list;
    std::vector<ty::Type> seen;
    for (const ty::Expr* a : args) {
        ty::Type t = a->type;
        if (std::ranges::find(seen, t) != seen.end()) continue;
        seen.push_back(t);
        for (const Found& f : members(t, op, true))
            if (f.member->kind == ty::MemberKind::Function) list.push_back({.decl = f.member->decl, .function = &std::get<FunctionDecl>(f.member->decl->form), .member = f.member, .self = f.self, .distance = f.distance});
    }
    const auto [from, to] = top_functions.equal_range(op);
    for (auto i = from; i != to; ++i) list.push_back({.decl = i->second, .function = &std::get<FunctionDecl>(i->second->form), .distance = 1});
    std::vector<std::pair<int, const ty::Expr*>> fit;
    for (const Candidate& c : list) {
        if (c.function->params.size() != args.size()) continue;
        const std::string_view in = file;
        const TypeNames there = names;
        try {
            TypeNames inside = c.member != nullptr ? names_in(*c.member, c.self) : TypeNames{};
            for (const GenericParam& g : c.function->generics.params) inside.known[g.name] = variable(g.name);
            std::map<std::string, ty::Type, std::less<>> known;
            std::vector<ty::Type> wanted;
            std::vector<bool> changes;
            for (const Param& p : c.function->params) {
                const Type* t = p.type;
                bool inout = false;
                while (const auto* q = std::get_if<QualifiedType>(&t->form)) {
                    inout |= q->word == "inout";
                    t = q->of;
                }
                changes.push_back(inout);
                wanted.push_back(resolve(*t, inside));
            }
            bool fits = true;
            for (std::size_t i = 0; i < args.size(); ++i) fits = fits && unify(wanted[i], args[i]->type, known);
            std::vector<ty::Type> generics;
            for (const GenericParam& g : c.function->generics.params) {
                if (!known.contains(g.name)) fits = false;
                else {
                    generics.push_back(known[g.name]);
                    inside.known[g.name] = known[g.name];
                }
            }
            if (!fits || !requirements_hold(c.function->generics.where, inside)) continue;
            for (const GenericParam& g : c.function->generics.params)
                if (g.bound != nullptr)
                    if (const ty::Type b = resolve(*g.bound, inside); b->form == ty::TypeForm::Existential && !std::ranges::all_of(b->protocols, [&](const ty::Nominal* p) { return conforms(inside.known[g.name], p); })) fits = false;
            ty::CallE call;
            int cost = c.distance + static_cast<int>(generics.size());
            for (std::size_t i = 0; i < args.size() && fits; ++i) {
                const ty::Type want = substitute(wanted[i], known, at);
                if (changes[i]) {
                    if (args[i]->type != want) fits = false;
                    else call.args.push_back(node(args[i]->at, want, ty::AddressE{args[i]}));
                    continue;
                }
                const ty::Expr* v = try_coerce(args[i], want);
                if (v == nullptr) fits = false;
                else {
                    cost += 100 * cost_of(v);
                    call.args.push_back(v);
                }
            }
            if (!fits) continue;
            for (std::size_t i = 0; i < args.size(); ++i)
                if (changes[i]) want_place(args[i], at);
            ty::Function* fn = instance(c.decl, *c.function, c.member, c.self, inside, generics);
            if (expected != nullptr && !open(expected) && fn->result != expected) cost += 50;
            call.function = fn;
            call.throws = c.function->throws;
            fit.emplace_back(cost, finish_call(at, std::move(call), fn->result));
        } catch (const ParseError&) {
            file = in;
            names = there;
        }
    }
    if (fit.empty()) return nullptr;
    return std::ranges::min_element(fit, {}, [](const auto& f) { return f.first; })->second;
}

const ty::Expr* Impl::equal(Position at, const ty::Expr* left, const ty::Expr* right) {
    if (left->type != right->type) {
        if (const ty::Expr* r = try_coerce(right, left->type)) right = r;
        else if (const ty::Expr* l = try_coerce(left, right->type)) left = l;
        else fail(at, ty::to_text(left->type) + " and " + ty::to_text(right->type) + " cannot be compared");
    }
    const ty::Type t = left->type;
    const ty::Prim p = prim(t);
    if (is_number(t) || p == ty::Prim::Bool || p == ty::Prim::String || p == ty::Prim::Character) return node(at, bool_(), ty::PrimitiveE{ty::Op::Eq, left, right});
    const std::function<bool(ty::Type)> comparable = [&](ty::Type x) -> bool {
        if (is_optional(x)) return comparable(x->args[0]);
        if (x->form == ty::TypeForm::Tuple) return std::ranges::all_of(x->args, comparable);
        if (x->form == ty::TypeForm::Metatype) return true;
        return x->form == ty::TypeForm::Nominal && conforms(x, protocol_named("Equatable"));
    };
    if (!is_optional(t))
        if (const ty::Expr* r = user_operator(at, "==", {left, right}, nullptr)) return r;
    const bool against_nil = is_optional(t) && (std::holds_alternative<ty::CaseE>(left->form) || std::holds_alternative<ty::CaseE>(right->form));
    if (!against_nil && !comparable(t)) fail(at, "values of type " + ty::to_text(t) + " cannot be compared: it is not Equatable");
    return node(at, bool_(), ty::IntrinsicE{"equal", {left, right}, t});
}

const ty::Expr* Impl::operate(Position at, const std::string& op, const ty::Expr* left, const ty::Expr* right, ty::Type expected) {
    const auto o = operator_named(op);
    if (o == ty::Op::Eq) return equal(at, left, right);
    if (o == ty::Op::Ne) return node(at, bool_(), ty::PrimitiveE{ty::Op::Not, equal(at, left, right)});
    if (o && *o >= ty::Op::Shl && *o <= ty::Op::ShrWrap) {
        left = opened(left);
        right = opened(right);
        if (ty::is_integer(prim(left->type)) && ty::is_integer(prim(right->type))) return node(at, left->type, ty::PrimitiveE{*o, left, right});
    } else if (o) {
        if (is_optional(left->type) && !is_optional(right->type)) left = opened(left);
        if (is_optional(right->type) && !is_optional(left->type)) right = opened(right);
        if (is_optional(left->type) && is_optional(right->type)) {
            left = opened(left);
            right = opened(right);
        }
        if (left->type != right->type) {
            if (const ty::Expr* r = is_number(left->type) ? try_coerce(right, left->type) : nullptr) right = r;
            else if (const ty::Expr* l = is_number(right->type) ? try_coerce(left, right->type) : nullptr) left = l;
        }
        const ty::Prim p = prim(left->type);
        const bool text = p == ty::Prim::String || p == ty::Prim::Character;
        if (left->type == right->type && (is_number(left->type) || (text && compares(*o)))) {
            const bool whole = ty::is_integer(p);
            const bool fits = compares(*o) || whole || *o == ty::Op::Add || *o == ty::Op::Sub || *o == ty::Op::Mul || *o == ty::Op::Div;
            if (fits) return node(at, compares(*o) ? bool_() : left->type, ty::PrimitiveE{*o, left, right});
        }
        if (*o == ty::Op::Add && p == ty::Prim::String && left->type == right->type) return node(at, left->type, ty::JoinE{{left, right}});
    }
    if (const ty::Expr* r = user_operator(at, op, {left, right}, expected)) return r;
    // an order known only by `<`
    if (left->type == right->type) {
        if (op == ">")
            if (const ty::Expr* r = user_operator(at, "<", {right, left}, nullptr)) return r;
        if (op == "<=")
            if (const ty::Expr* r = user_operator(at, "<", {right, left}, nullptr)) return node(at, bool_(), ty::PrimitiveE{ty::Op::Not, r});
        if (op == ">=")
            if (const ty::Expr* r = user_operator(at, "<", {left, right}, nullptr)) return node(at, bool_(), ty::PrimitiveE{ty::Op::Not, r});
        const bool plain = left->type->form == ty::TypeForm::Nominal && left->type->nominal->kind == TypeKind::Enum && conforms(left->type, protocol_named("Comparable"));
        if (plain && o && compares(*o)) {
            const auto place = [&](const ty::Expr* v) { return node(at, int_(), ty::IntrinsicE{"case_index", {v}, v->type}); };
            return node(at, bool_(), ty::PrimitiveE{*o, place(left), place(right)});
        }
        if (left->type->form == ty::TypeForm::Tuple && o && compares(*o) && !left->type->args.empty()) {   // the first elements that differ decide
            ty::Variable *a = new_variable("a", left->type, true), *b = new_variable("b", right->type, true);
            const auto part = [&](ty::Variable* v, std::size_t i) { return node(at, v->type->args[i], ty::ElementE{node(at, v->type, ty::VariableE{v}), static_cast<std::uint32_t>(i)}); };
            const std::size_t last = left->type->args.size() - 1;
            const ty::Expr* r = operate(at, op, part(a, last), part(b, last), nullptr);
            const std::string strict = op.substr(0, 1);
            for (std::size_t i = last; i-- > 0;) r = node(at, bool_(), ty::TernaryE{equal(at, part(a, i), part(b, i)), r, operate(at, strict, part(a, i), part(b, i), nullptr)});
            const auto let = [&](ty::Variable* v, const ty::Expr* value) { return stmt_node(at, ty::VariableS{pattern_node(at, v->type, ty::BindP{v}), value}); };
            return node(at, bool_(), ty::SequenceE{{let(a, left), let(b, right)}, r});
        }
    }
    fail(at, "'" + op + "' is not for " + ty::to_text(left->type) + " and " + ty::to_text(right->type));
}

const ty::Expr* Impl::binary(const Expr& e, const BinaryExpr& b, ty::Type expected) {
    const Position at = e.at;
    if (b.op == "&&" || b.op == "||") {
        const ty::Expr* left = check_to(*b.left, bool_());
        return node(at, bool_(), ty::PrimitiveE{b.op == "&&" ? ty::Op::Both : ty::Op::Either, left, check_to(*b.right, bool_())});
    }
    if (b.op == "??") {
        const ty::Expr* of = check(*b.left, expected != nullptr && !is_optional(expected) ? optional(expected) : expected);
        if (!is_optional(of->type)) fail(at, "the left of '?\?' is never nil: it is " + ty::to_text(of->type));
        const ty::Type inner = of->type->args[0];
        const ty::Expr* other = check(*b.right, std::holds_alternative<NilLiteral>(b.right->form) ? of->type : inner);
        if (const ty::Expr* v = try_coerce(other, inner)) return node(at, inner, ty::CoalesceE{of, v});
        if (const ty::Expr* v = try_coerce(other, of->type)) return node(at, of->type, ty::CoalesceE{of, v});
        if (expected != nullptr && !open(expected))
            if (const ty::Expr* w = try_coerce(of, optional(expected)))
                if (const ty::Expr* v = try_coerce(other, expected)) return node(at, expected, ty::CoalesceE{w, v});
        fail(at, mismatch(other->type, inner));
    }
    if (b.op == "===" || b.op == "!==") {
        const auto object = [&](const ty::Expr* v) {
            const ty::Type t = is_optional(v->type) ? v->type->args[0] : v->type;
            if (!is_class(t) && t->form != ty::TypeForm::Existential) fail(at, "'" + b.op + "' compares objects, and this is " + ty::to_text(v->type));
            return v;
        };
        const ty::Expr* left = object(check(*b.left));
        const ty::Expr* right = object(check(*b.right, is_optional(left->type) ? left->type : optional(left->type)));
        return node(at, bool_(), ty::PrimitiveE{b.op == "===" ? ty::Op::Same : ty::Op::NotSame, left, right});
    }
    ty::Type wanted = expected;
    while (wanted != nullptr && is_optional(wanted)) wanted = wanted->args[0];
    const bool range = b.op == "..<" || b.op == "...";
    if (range) {
        const ty::Type of = wanted != nullptr && (is(wanted, "Range") || is(wanted, "ClosedRange")) && !open(wanted) ? wanted->args[0] : nullptr;
        const ty::Expr *low = nullptr, *high = nullptr;
        if (literal(*b.left) && !literal(*b.right)) {
            high = check(*b.right, of);
            low = check_to(*b.left, high->type);
        } else {
            low = check(*b.left, of != nullptr ? of : literal_float(*b.right) ? double_() : nullptr);
            high = check_to(*b.right, low->type);
        }
        const ty::Type t = prelude(b.op == "..." ? "ClosedRange" : "Range", {low->type});
        return node(at, t, ty::MakeE{{low, high}});
    }
    if (b.op == "~=") {
        const ty::Expr* v = check(*b.right);
        ty::Variable* s = new_variable("", v->type, true);
        const ty::Pattern* p = test(at, *b.left, v->type);
        const auto& t = std::get<ty::TestP>(p->form);
        (void)s;
        return node(at, bool_(), ty::SequenceE{{stmt_node(at, ty::VariableS{pattern_node(at, v->type, ty::BindP{t.subject}), v})}, t.test});
    }
    const auto o = operator_named(b.op);
    // `x |> { $0 + 1 }`: what the closure takes is known only from the operator's function
    if (std::holds_alternative<ClosureExpr>(b.right->form) || std::holds_alternative<ClosureExpr>(b.left->form)) {
        const auto [from, to] = top_functions.equal_range(b.op);
        for (auto i = from; i != to; ++i) {
            const auto& f = std::get<FunctionDecl>(i->second->form);
            if (f.params.size() != 2) continue;
            const auto called = [](const Param& p) { return p.label == "_" ? std::optional<std::string>() : std::optional<std::string>(p.label.empty() ? p.name : p.label); };
            const std::vector<Argument> args = {{called(f.params[0]), b.left}, {called(f.params[1]), b.right}};
            const auto make_ = [&] { return pick(at, b.op, {{.decl = i->second, .function = &f, .distance = 1}}, args, 0, expected); };
            if (std::next(i) == to) return make_();
            const std::string_view in = file;
            const TypeNames there = names;
            const std::size_t open_places = places.size();
            try {
                return make_();
            } catch (const ParseError&) {   // (the next one, then)
                file = in;
                names = there;
                places.resize(open_places);
            }
        }
    }
    const bool shift = o && *o >= ty::Op::Shl && *o <= ty::Op::ShrWrap;
    const bool arithmetic = o && !compares(*o);
    const ty::Type hint = arithmetic && wanted != nullptr && !open(wanted) ? wanted : nullptr;
    const ty::Expr *left = nullptr, *right = nullptr;
    if (shift) {
        left = check(*b.left, hint);
        right = check(*b.right);
        return operate(at, b.op, left, right, expected);
    }
    const bool l = literal(*b.left), r = literal(*b.right);
    if (l && r) {
        const ty::Type t = hint != nullptr && (is_number(hint) || !arithmetic) ? hint : (literal_float(*b.left) || literal_float(*b.right)) ? double_() : hint;
        left = check(*b.left, t);
        right = check(*b.right, t != nullptr ? t : left->type);
    } else if (l) {
        right = check(*b.right, nullptr);
        left = check(*b.left, std::holds_alternative<NilLiteral>(b.left->form) || !is_optional(right->type) ? right->type : right->type);
    } else {
        left = check(*b.left, arithmetic && !std::holds_alternative<BinaryExpr>(b.left->form) ? nullptr : hint);
        ty::Type t = left->type;
        if (is_optional(t) && !std::holds_alternative<NilLiteral>(b.right->form) && r) t = left->type;
        const bool scalar = is_number(t) || is(t, "Character") || !o || r || compares(*o) || t->form == ty::TypeForm::Nominal;
        // a literal beside a type of the program's own may be a number: `vector * 2`
        if (r && t->form == ty::TypeForm::Nominal && !t->nominal->of_prelude && t->nominal->prim == ty::Prim::None && !compares(o.value_or(ty::Op::Add)) && !std::holds_alternative<ImplicitMember>(b.right->form)) {
            right = check(*b.right);
        } else right = check(*b.right, scalar ? t : nullptr);
    }
    return operate(at, b.op, left, right, expected);
}

const ty::Expr* Impl::assign_self(Position at, const ty::Expr* self, const ty::Expr* made) {
    // (an optional one: nil ends this initialiser too; the lowering sees to it)
    return node(at, void_(), ty::AssignE{self, made});
}

const ty::Expr* Impl::assign(const Expr& e, const AssignExpr& a) {
    const Position at = e.at;
    if (a.op == "=") {
        if (const auto* n = std::get_if<NameExpr>(&a.target->form); n != nullptr && n->name == "_") {
            const ty::Expr* v = check(*a.value);
            return node(at, void_(), ty::IntrinsicE{"discard", {v}, nullptr});
        }
        if (const auto* t = std::get_if<TupleExpr>(&unbracketed(*a.target).form); t != nullptr && t->elements.size() > 1) {   // `(a, b) = (b, a)`
            const ty::Expr* v = check(*a.value);
            if (v->type->form != ty::TypeForm::Tuple || v->type->args.size() != t->elements.size()) fail(at, "this gives " + ty::to_text(v->type) + " to " + std::to_string(t->elements.size()) + " places");
            ty::Variable* whole = new_variable("", v->type, true);
            ty::SequenceE s;
            s.body.push_back(stmt_node(at, ty::VariableS{pattern_node(at, v->type, ty::BindP{whole}), v}));
            for (std::size_t i = 0; i < t->elements.size(); ++i) {
                if (const auto* n = std::get_if<NameExpr>(&t->elements[i].value->form); n != nullptr && n->name == "_") continue;
                const ty::Expr* place = check(*t->elements[i].value);
                want_place(place, place->at);
                const ty::Expr* part = node(at, v->type->args[i], ty::ElementE{node(at, v->type, ty::VariableE{whole}), static_cast<std::uint32_t>(i)});
                s.body.push_back(stmt_node(at, ty::ExprS{node(at, void_(), ty::AssignE{place, coerce(part, place->type)})}));
            }
            return node(at, void_(), std::move(s));
        }
        const ty::Expr* target = check(*a.target);
        want_place(target, a.target->at);
        return node(at, void_(), ty::AssignE{target, check_to(*a.value, target->type)});
    }
    const std::string op = a.op.substr(0, a.op.size() - 1);
    const ty::Expr* target = check(*a.target);
    want_place(target, a.target->at);
    const bool shift = op.ends_with("<<") || op.ends_with(">>");
    const bool own = target->type->form == ty::TypeForm::Nominal && !target->type->nominal->of_prelude && literal(*a.value) && !std::holds_alternative<ImplicitMember>(a.value->form);
    const ty::Expr* value = check(*a.value, shift || own ? nullptr : target->type);
    if (!is_number(target->type))
        if (const ty::Expr* r = user_operator(at, a.op, {target, value}, nullptr)) return r;
    ty::Variable* place = new_variable("", target->type, false);
    place->by_address = true;
    const ty::Expr* result = operate(at, op, node(at, target->type, ty::VariableE{place}), value, target->type);
    return node(at, void_(), ty::UpdateE{target, place, coerce(result, target->type)});
}

// ---- literals of several values

const ty::Expr* Impl::array(const Expr& e, const ArrayLiteral& a, ty::Type expected) {
    ty::Type wanted = expected;
    while (wanted != nullptr && is_optional(wanted)) wanted = wanted->args[0];
    const bool set = wanted != nullptr && is(wanted, "Set");
    const bool known = wanted != nullptr && (set || is(wanted, "Array")) && !open(wanted);
    ty::ArrayE out;
    ty::Type element = known ? wanted->args[0] : nullptr;
    if (element == nullptr) {
        if (a.elements.empty()) fail(e.at, "what this empty array holds cannot be told here: give it a type");
        // the first element that is not a mere literal says the type, else the literals together
        bool floats = false, nils = false;
        for (const Expr* x : a.elements) {
            floats |= literal_float(*x);
            nils |= std::holds_alternative<NilLiteral>(x->form);
        }
        for (const Expr* x : a.elements)
            if (!literal(*x) && element == nullptr) element = check(*x)->type;
        for (const Expr* x : a.elements)
            if (element == nullptr && !std::holds_alternative<NilLiteral>(x->form)) element = check(*x, floats ? double_() : nullptr)->type;
        if (element == nullptr) fail(e.at, "what this array holds cannot be told here: give it a type");
        if (nils && !is_optional(element)) element = optional(element);
        // elements of several classes: the class they share
        for (const Expr* x : a.elements) {
            const ty::Expr* v = check(*x, element);
            if (try_coerce(v, element) != nullptr) continue;
            if (try_coerce(node(v->at, element, ty::VariableE{}), v->type) != nullptr) element = v->type;
            else if (is_class(v->type) && is_class(element)) {
                while (element != nullptr && !derives(v->type, element)) element = base_class(element);
                if (element == nullptr) fail(x->at, "the elements of this array have no type in common: give it one");
            } else fail(x->at, "the elements of this array have no type in common: give it one");
        }
    }
    for (const Expr* x : a.elements) out.elements.push_back(check_to(*x, element));
    const ty::Expr* list = node(e.at, prelude("Array", {element}), std::move(out));
    if (!set) return list;
    return pick_init(e.at, wanted, "_elements", {list});
}

const ty::Expr* Impl::dictionary(const Expr& e, const DictionaryLiteral& d, ty::Type expected) {
    ty::Type wanted = expected;
    while (wanted != nullptr && is_optional(wanted)) wanted = wanted->args[0];
    ty::Type key = nullptr, value = nullptr;
    if (wanted != nullptr && is(wanted, "Dictionary") && !open(wanted)) {
        key = wanted->args[0];
        value = wanted->args[1];
    } else if (d.entries.empty()) fail(e.at, "what this empty dictionary holds cannot be told here: give it a type");
    else {
        key = check(*d.entries[0].first)->type;
        bool floats = false;
        for (const auto& [k, v] : d.entries) floats |= literal_float(*v);
        value = check(*d.entries[0].second, floats ? double_() : nullptr)->type;
        for (const auto& [k, v] : d.entries)
            if (const ty::Expr* x = check(*v, value); try_coerce(x, value) == nullptr) fail(v->at, "the values of this dictionary have no type in common: give it one");
    }
    ty::ArrayE keys, values;
    for (const auto& [k, v] : d.entries) {
        keys.elements.push_back(check_to(*k, key));
        values.elements.push_back(check_to(*v, value));
    }
    return pick_init(e.at, prelude("Dictionary", {key, value}), "_keys", {node(e.at, prelude("Array", {key}), std::move(keys)), node(e.at, prelude("Array", {value}), std::move(values))});
}
// The initialiser of a prelude type whose first parameter has this label.
const ty::Expr* Impl::pick_init(Position at, ty::Type type, std::string_view label, std::vector<const ty::Expr*> args) {
    for (const ty::Member& m : type->nominal->members)
        if (m.kind == ty::MemberKind::Initializer)
            if (const auto& f = std::get<FunctionDecl>(m.decl->form); !f.params.empty() && f.params[0].label == label) {
                ty::CallE c;
                c.function = instance(m.decl, f, &m, type, names_in(m, type), {});
                c.args = std::move(args);
                return node(at, type, std::move(c));
            }
    throw Error("the Swift prelude's " + type->nominal->name + " has no initialiser '" + std::string(label) + "'");
}

// ---- casts

const ty::Expr* Impl::cast(const Expr& e, const CastExpr& c) {
    const ty::Type to = resolve(*c.to, names);
    const ty::Expr* v = check(*c.of, c.kind == CastKind::As ? to : nullptr);
    if (c.kind == CastKind::As) return coerce(v, to);
    // what can be known now is
    const ty::Type from = v->type;
    const ty::Type inner = is_optional(from) ? from->args[0] : from;
    const bool dynamic = inner->form == ty::TypeForm::Existential || (is_class(inner) && (to->form == ty::TypeForm::Existential || derives(to, inner) || derives(inner, to)));
    if (!dynamic && inner != to && try_coerce(node(e.at, inner, ty::VariableE{}), to) == nullptr && c.kind != CastKind::Is) {
        if (is(inner, "Array") || is(inner, "Dictionary")) fail(e.at, "this cast of " + ty::to_text(from) + " to " + ty::to_text(to) + " is not supported yet");
    }
    const ty::Type result = c.kind == CastKind::Is ? bool_() : c.kind == CastKind::Try ? optional(to) : to;
    return node(e.at, result, ty::CastE{c.kind, v, to});
}

// ---- closures

const ty::Expr* Impl::closure(const Expr& e, const ClosureExpr& c, ty::Type expected) {
    const Mark before = mark();
    try {
        return closure(e, c, expected, false);
    } catch (const NamesParts& n) {
        if (n.closure != before.shorthand + 1) throw;
        back_to(before);
        return closure(e, c, expected, true);
    }
}
const ty::Expr* Impl::closure(const Expr& e, const ClosureExpr& c, ty::Type expected, bool parts) {
    ty::Type wanted = expected;
    while (wanted != nullptr && is_optional(wanted)) wanted = wanted->args[0];
    if (wanted != nullptr && wanted->form != ty::TypeForm::Function) wanted = nullptr;
    auto* cl = arena.make<ty::Closure>();
    cl->id = ++next_id;
    cl->outer = places.empty() ? nullptr : places.back().owner();
    for (const Capture& k : c.captures) {
        if (k.name == "self" && k.value == nullptr && k.ownership.empty()) continue;
        const ty::Expr* v = k.value != nullptr ? check(*k.value) : check(*arena.make<Expr>(Expr{e.at, NameExpr{k.name, {}}}));
        ty::Type t = v->type;
        const bool weak = k.ownership == "weak";
        if (weak && !is_optional(t)) {
            t = optional(t);
            v = coerce(v, t);
        }
        ty::Variable* x = new_variable(k.name, t, !weak);
        x->weak = weak;
        x->unowned = k.ownership.starts_with("unowned");
        x->owner = cl;
        cl->taken.push_back({x, v});
    }
    Scoped scope(*this);
    places.push_back({.closure = cl, .result = nullptr, .throws = wanted == nullptr || wanted->throws});
    struct Pop {
        Impl& i;
        ~Pop() {
            i.places.pop_back();
            i.shorthand.pop_back();
        }
    };
    shorthand.emplace_back();
    std::vector<ty::Type> params;
    std::vector<bool> inout;
    ty::Type result = nullptr;
    bool throws = false;
    {
        const Pop pop{*this};
        const std::size_t here = places.size() - 1;
        closure_throws.push_back(false);
        struct Flag {
            std::vector<bool>& list;
            ~Flag() { list.pop_back(); }
        } flag{closure_throws};
        for (const auto& k : cl->taken) bind(k.variable->name, k.variable);
        const auto add = [&](std::string name, ty::Type t, bool by_address) {
            ty::Variable* v = new_variable(std::move(name), t, !by_address);
            v->parameter = true;
            v->by_address = by_address;
            cl->params.push_back(v);
            params.push_back(t);
            inout.push_back(by_address);
            return v;
        };
        const auto spread_ = [&](std::size_t count, auto&& name_of) {
            ty::Variable* whole = add("", wanted->args[0], false);
            for (std::size_t i = 0; i < count; ++i) {
                ty::Variable* v = new_variable(name_of(i), whole->type->args[i], true);
                cl->body.push_back(stmt_node(e.at, ty::VariableS{pattern_node(e.at, v->type, ty::BindP{v}), node(e.at, v->type, ty::ElementE{node(e.at, whole->type, ty::VariableE{whole}), static_cast<std::uint32_t>(i)})}));
                if (v->name.starts_with('$')) shorthand.back().push_back(v);
                else if (v->name != "_") bind(v->name, v);
            }
        };
        if (parts) spread_(wanted->args[0]->args.size(), [](std::size_t i) { return "$" + std::to_string(i); });
        else if (c.params.empty() && !c.has_signature) {   // `$0`
            if (wanted != nullptr)
                for (std::size_t i = 0; i < wanted->args.size(); ++i) {
                    if (open(wanted->args[i])) fail(e.at, "what this closure is given cannot be told here");
                    shorthand.back().push_back(add("$" + std::to_string(i), wanted->args[i], wanted->inout[i]));
                }
        } else {
            const bool spread = wanted != nullptr && wanted->args.size() == 1 && c.params.size() > 1 && wanted->args[0]->form == ty::TypeForm::Tuple && wanted->args[0]->args.size() == c.params.size();
            if (spread) {   // `{ key, value in ... }` given one pair
                spread_(c.params.size(), [&](std::size_t i) { return c.params[i].name; });
            } else {
                if (wanted != nullptr && wanted->args.size() != c.params.size()) fail(e.at, "this closure is given " + std::to_string(wanted->args.size()) + " values and names " + std::to_string(c.params.size()));
                for (std::size_t i = 0; i < c.params.size(); ++i) {
                    ty::Type t = nullptr;
                    bool by_address = wanted != nullptr && wanted->inout[i];
                    if (c.params[i].type != nullptr) {
                        const Type* w = c.params[i].type;
                        while (const auto* q = std::get_if<QualifiedType>(&w->form)) {
                            by_address |= q->word == "inout";
                            w = q->of;
                        }
                        t = resolve(*w, names);
                    } else if (wanted != nullptr) t = wanted->args[i];
                    if (t == nullptr || open(t)) fail(e.at, "the type of '" + c.params[i].name + "' cannot be told here: write it");
                    ty::Variable* v = add(c.params[i].name, t, by_address);
                    if (v->name != "_") bind(v->name, v);
                }
            }
        }
        if (c.result != nullptr) places[here].result = resolve(*c.result, names);
        else if (wanted != nullptr && !open(wanted->result)) places[here].result = wanted->result;
        const Expr* only = places[here].result != nullptr && is_void(places[here].result) && c.body.size() == 1 && !std::holds_alternative<ExprStmt>(c.body[0]->form) ? nullptr : only_value(c.body);
        if (only != nullptr) {
            const ty::Type known = places[here].result;
            const ty::Expr* v = check(*only, known != nullptr && !is_void(known) ? known : wanted != nullptr && known == nullptr ? (wanted->result->form == ty::TypeForm::Variable || wanted->result->form == ty::TypeForm::Dependent ? nullptr : wanted->result) : nullptr);
            if (known != nullptr && is_void(known) && !is_void(v->type)) cl->body.push_back(stmt_node(e.at, ty::ExprS{v}));
            else {
                if (known != nullptr) v = coerce(v, known);
                else places[here].result = is_never(v->type) && wanted != nullptr && !open(wanted->result) ? wanted->result : v->type;
                cl->body.push_back(is_void(v->type) ? stmt_node(e.at, ty::ExprS{v}) : stmt_node(e.at, ty::ReturnS{v}));
            }
        } else {
            const ty::Body rest = block(c.body);
            cl->body.insert(cl->body.end(), rest.begin(), rest.end());
            if (places[here].result == nullptr) places[here].result = void_();
        }
        result = places[here].result;
        throws = closure_throws.back();
    }
    cl->type = function(std::move(params), result, throws, std::move(inout));
    return node(e.at, cl->type, ty::ClosureE{cl});
}

}  // namespace cb::translate::frontends::swift
