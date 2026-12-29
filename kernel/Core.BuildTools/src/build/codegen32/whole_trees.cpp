#include "build/codegen32/whole_trees.hpp"

#include <algorithm>

namespace cb::build::codegen32::whole {

using Kind = Step::Kind;

std::int64_t as(Type t, std::int64_t v) {
    switch (t) {
    case Type::I8: return static_cast<std::int8_t>(v);
    case Type::U8: return static_cast<std::uint8_t>(v);
    case Type::I16: return static_cast<std::int16_t>(v);
    case Type::U16: return static_cast<std::uint16_t>(v);
    case Type::I32: return static_cast<std::int32_t>(v);
    case Type::U32: return static_cast<std::uint32_t>(v);
    default: return v;
    }
}

Simple::Simple(const Function& f) : f_(f), is_(f.locals.size(), true) {
    for (const Step& s : f.body)
        if (s.value != nullptr) look(*s.value);
}
int Simple::of(const Node& n) const {
    if (!names(n)) return -1;
    return is_[static_cast<std::size_t>(n.a->local)] ? n.a->local : -1;
}
bool Simple::names(const Node& n) const {
    return (n.op == Op::Load || n.op == Op::Assign || n.op == Op::Update) && n.type != Type::Record && n.a->op == Op::LocalAddress && n.a->local >= 0 && n.a->value == 0 && !n.is_volatile
           && size_of(n.type) == f_.locals[static_cast<std::size_t>(n.a->local)].size;
}
void Simple::look(const Node& n) {
    if (n.op == Op::LocalAddress && n.local >= 0) is_[static_cast<std::size_t>(n.local)] = false;
    const bool whole = names(n);
    each_below(n, [&](const Node& x) {
        if (!whole || &x != n.a) look(x);
    });
}

Known::Known(const Function& f, const Simple& simple, std::size_t at) : simple_(simple) {
    std::size_t from = at;
    while (from > 0 && (f.body[from - 1].kind == Kind::Evaluate || f.body[from - 1].kind == Kind::Branch)) --from;
    for (; from < at; ++from)
        if (f.body[from].kind == Kind::Evaluate) done(*f.body[from].value);
        else forget(*f.body[from].value);
}
std::optional<std::int64_t> Known::value_of(int local) const {
    const auto k = numbers_.find(local);
    return k == numbers_.end() ? std::nullopt : std::optional(k->second);
}
std::optional<std::int64_t> Known::value_of(const Node& n) const {
    if (!is_small(n.type)) return std::nullopt;
    if (n.op == Op::Constant) return as(n.type, n.value);
    if (n.op == Op::Load) {
        const auto k = numbers_.find(simple_.of(n));
        return k == numbers_.end() ? std::nullopt : std::optional(as(n.type, k->second));
    }
    if (n.op == Op::Cast) {
        const std::optional<std::int64_t> v = value_of(*n.a);
        return v ? std::optional(as(n.type, *v)) : std::nullopt;
    }
    if (n.op != Op::Compare) return std::nullopt;
    const std::optional<std::int64_t> a = value_of(*n.a), b = value_of(*n.b);
    if (!a || !b) return std::nullopt;
    switch (n.relation) {
    case Relation::Equal: return *a == *b;
    case Relation::NotEqual: return *a != *b;
    case Relation::Less: return *a < *b;
    case Relation::LessEqual: return *a <= *b;
    case Relation::Greater: return *a > *b;
    case Relation::GreaterEqual: return *a >= *b;
    }
    return std::nullopt;
}
void Known::done(const Node& n) {
    if (n.op == Op::Comma) {
        done(*n.a);
        return done(*n.b);
    }
    std::optional<std::int64_t> v;
    if (n.op == Op::Assign && simple_.of(n) >= 0) v = value_of(*n.b);
    forget(n);
    if (v) numbers_[simple_.of(n)] = *v;
}
void Known::forget(const Node& n) {
    if (n.op == Op::RunCleanup) numbers_.clear();
    if (n.op == Op::Assign || n.op == Op::Update) numbers_.erase(simple_.of(n));
    each_below(n, [&](const Node& x) { forget(x); });
}

bool Sum::has_name_of(const Sum& o) const {
    return name == nullptr || o.name == nullptr ? name == o.name : name->op == o.name->op && name->local == o.name->local && name->symbol == o.name->symbol;
}
bool Sum::is_operand() const {
    const auto scales = [](std::uint32_t by) { return by == 1 || by == 2 || by == 4 || by == 8; };
    if (variables.size() > 2 || !std::ranges::all_of(variables, [&](const auto& v) { return scales(v.second); })) return false;
    return variables.size() < 2 || (name == nullptr && (variables.begin()->second == 1 || variables.rbegin()->second == 1));
}

std::optional<Change> change_of(const Node& n, const Simple& simple) {
    const int local = simple.of(n);
    if (n.op != Op::Update || local < 0 || !is_word(n.type) || !is_word(n.wide) || n.b->op != Op::Constant || !is_small(n.b->type)
        || (n.binary != Op::Add && n.binary != Op::Sub)) return std::nullopt;
    const auto by = static_cast<std::uint32_t>(as(n.b->type, n.b->value));
    return Change{local, n.binary == Op::Add ? by : 0u - by};
}

Node* copy(Function& f, const Node* n) {
    if (n == nullptr) return nullptr;
    Node* c = f.make(n->op, n->type);
    *c = *n;
    c->a = copy(f, n->a);
    c->b = copy(f, n->b);
    c->c = copy(f, n->c);
    for (Node*& a : c->arguments) a = copy(f, a);
    return c;
}
Node* place_of(Function& f, int local) {
    Node* n = f.make(Op::LocalAddress, Type::U32);
    n->local = local;
    return n;
}
Node* read(Function& f, int local) { return f.make(Op::Load, Type::U32, place_of(f, local)); }
Node* add_to(Function& f, int local, Node* by) {
    Node* n = f.make(Op::Update, Type::U32, place_of(f, local), by);
    n->binary = Op::Add;
    n->wide = Type::U32;
    return n;
}
Node* tree_of(Function& f, const Sum& sum, const Known& known) {
    std::uint32_t number = sum.number;
    Node* all = nullptr;
    const auto add = [&](Node* n) { all = all == nullptr ? n : f.make(Op::Add, Type::U32, all, n); };
    if (sum.name != nullptr) {
        Node* name = f.make(sum.name->op, Type::U32);
        name->local = sum.name->local;
        name->symbol = sum.name->symbol;
        add(name);
    }
    for (const auto& [local, times] : sum.variables) {
        if (const auto v = known.value_of(local)) {
            number += times * static_cast<std::uint32_t>(*v);
            continue;
        }
        Node* n = read(f, local);
        add(times == 1 ? n : f.make(Op::Mul, Type::U32, n, f.constant(Type::U32, static_cast<std::int32_t>(times))));
    }
    if (all == nullptr) return f.constant(Type::U32, static_cast<std::int32_t>(number));
    if (number != 0) all = f.make(Op::Add, Type::U32, all, f.constant(Type::U32, static_cast<std::int32_t>(number)));
    return all;
}
Step evaluate(Node* n) {
    Step s;
    s.value = n;
    return s;
}
int uses_of(const Function& f, int label) {
    int uses = 0;
    for (const Step& s : f.body) {
        if (s.kind == Kind::Jump || s.kind == Kind::Branch || s.kind == Kind::Switch || s.kind == Kind::EndCatch) uses += s.label == label;
        for (const Case& c : s.cases) uses += c.label == label;
    }
    return uses;
}
bool stands_at(const Function& f, std::size_t at, int label) {
    for (; at < f.body.size() && f.body[at].kind == Kind::Label; ++at)
        if (f.body[at].label == label) return true;
    return false;
}

}  // namespace cb::build::codegen32::whole
