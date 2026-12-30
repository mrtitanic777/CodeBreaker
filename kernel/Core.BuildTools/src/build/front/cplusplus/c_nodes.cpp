#include "build/front/cplusplus/c_nodes.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/tree_walk.hpp"

namespace cb::build::front::cplusplus {

bool is_simple(const Expression* e) {
    switch (e->kind) {
    case ExpressionKind::Integer:
    case ExpressionKind::Text: return true;
    case ExpressionKind::Reference: return true;
    case ExpressionKind::Cast: {
        const auto* const c = static_cast<const CastExpression*>(e);
        // (what a pointer leads to may change; a variable of the compiler's own does not)
        if (c->cast == CastKind::LvalueToValue) return c->operand->kind == ExpressionKind::Reference;
        return is_simple(c->operand);
    }
    case ExpressionKind::Member: return is_simple(static_cast<const MemberExpression*>(e)->object);
    case ExpressionKind::Unary: {
        const auto* const u = static_cast<const UnaryExpression*>(e);
        return (u->op == UnaryOperator::AddressOf || u->op == UnaryOperator::Dereference) && is_simple(u->operand);
    }
    case ExpressionKind::Binary: {
        const auto* const b = static_cast<const BinaryExpression*>(e);
        return b->op == BinaryOperator::Add && is_simple(b->left) && is_simple(b->right);
    }
    default: return false;
    }
}

bool is_bit_field(const Expression* place) {
    const auto* const m = as<MemberExpression>(place);
    const auto* const f = m != nullptr ? as<FieldDeclaration>(m->member) : nullptr;
    return f != nullptr && f->is_bit_field;
}

// ---- types

ClassDeclaration* CNodes::record(const std::string& name, const std::vector<QualifiedType>& members) {
    auto* const c = unit_.arena.make<ClassDeclaration>();
    c->name = unit_.arena.name(name);
    c->type = unit_.types.class_type(c);
    c->members = unit_.arena.make<Scope>(ScopeKind::Class, unit_.file_scope, c);
    std::uint32_t offset = 0, alignment = 1;
    for (std::size_t i = 0; i < members.size(); ++i) {
        auto* const f = unit_.arena.make<FieldDeclaration>();
        f->name = unit_.arena.name("m" + std::to_string(i));
        f->type = members[i];
        f->of = c;
        const std::uint32_t to =
            std::min<std::uint32_t>(unit_.types.alignment_of(f->type), unit_.target.is_16() ? 2 : 4);
        offset = (offset + to - 1) / to * to;
        f->offset = offset;
        offset += unit_.types.size_of(f->type);
        alignment = std::max(alignment, to);
        c->members->add(f);
        c->in_order.push_back(f);
    }
    c->layout = c->without_virtual_bases = {(offset + alignment - 1) / alignment * alignment, alignment};
    c->is_defined = true;
    return c;
}

FieldDeclaration* CNodes::field(const Type* record, std::size_t index) {
    return static_cast<FieldDeclaration*>(class_of(record)->in_order[index]);
}

const Type* CNodes::block(std::uint32_t size, std::uint32_t alignment) {
    const Type*& known = blocks_[{size, alignment}];
    if (known == nullptr) {
        ClassDeclaration* const c =
            record("$B" + std::to_string(size), {unit_.types.array_of(basic(TypeKind::Char), size)});
        c->layout = c->without_virtual_bases = {size, alignment};
        known = c->type;
    }
    return known;
}

const Type* CNodes::code_pointer(Distance distance) {
    FunctionType f;
    f.result = basic(TypeKind::Void);
    f.distance = distance;
    f.convention = Convention::Cdecl;
    return pointer_to(unit_.types.function(f));
}

const Type* CNodes::pointer_like(const Expression* pointer, QualifiedType to) {
    if (const auto* const p = as<PointerType>(pointer->type.type); p != nullptr)
        to.qualifiers.distance = p->to.qualifiers.distance;
    return pointer_to(to);
}
const Type* CNodes::byte_pointer(const Type* like) {
    QualifiedType to = basic(TypeKind::Char);
    if (const auto* const p = as<PointerType>(like); p != nullptr && !p->to->is_function()) {
        to.qualifiers.distance = p->to.qualifiers.distance;
        to.qualifiers.based = p->to.qualifiers.based;
    }
    return pointer_to(to);
}

QualifiedType CNodes::type(QualifiedType t) {
    if (const auto* const r = as<ReferenceType>(t.type)) return {pointer_to(r->to), t.qualifiers};
    if (const auto* const a = as<ArrayType>(t.type)) {
        const QualifiedType element = type(a->element);
        return element == a->element ? t : QualifiedType(unit_.types.array_of(element, a->count), t.qualifiers);
    }
    if (t->kind == TypeKind::Bool) return {basic(TypeKind::UnsignedChar), t.qualifiers};
    const auto* const m = as<MemberPointerType>(t.type);
    if (m == nullptr) return t;
    // One word: a number for a member, an address for a function. The others are a record: the address, then numbers.
    const auto* const f = as<FunctionType>(m->to.type);
    const Type* const address = f != nullptr ? code_pointer(f->distance) : nullptr;
    std::uint32_t size = unit_.types.size_of(t);
    std::vector<QualifiedType> members;
    if (address != nullptr) {
        members.push_back(address);
        size -= std::min(size, unit_.types.size_of(address));
    }
    const std::uint32_t one = unit_.types.size_of(word());
    for (; size >= one; size -= one) members.push_back(word());
    if (members.size() == 1) return {members[0].type, t.qualifiers};
    std::vector<const Type*> key;
    for (const QualifiedType& member : members) key.push_back(member.type);
    const Type*& known = member_pointers_[key];
    if (known == nullptr) known = record("$M" + std::to_string(members.size()), members)->type;
    return {known, t.qualifiers};
}

// ---- expressions

Expression* CNodes::number(std::int64_t value, const Type* type) {
    return make_.integer(type != nullptr ? type : word(), static_cast<std::uint64_t>(value), at_);
}

Expression* CNodes::name(ValueDeclaration* d) {
    auto* const e = node<ReferenceExpression>(nullptr);
    e->declaration = d;
    const auto* const f = as<FunctionDeclaration>(d);
    e->type = f == nullptr ? type(d->type) : function_type ? function_type(*f) : f->type;
    e->is_lvalue = d->kind != DeclarationKind::Function;
    return e;
}

Expression* CNodes::load(Expression* place) {
    auto* const e = node<CastExpression>(place->type.type);
    e->cast = CastKind::LvalueToValue;
    e->operand = place;
    return e;
}

Expression* CNodes::address(Expression* place) {
    if (auto* const u = as<UnaryExpression>(place); u != nullptr && u->op == UnaryOperator::Dereference)
        return u->operand;
    if (is_bit_field(place)) throw std::logic_error("the address of a bit field");
    auto* const e = node<UnaryExpression>(make_.pointer_to(place));
    e->op = UnaryOperator::AddressOf;
    e->operand = place;
    for (Expression* inner = place; inner != nullptr;) {
        if (const auto* const m = as<MemberExpression>(inner)) {
            inner = m->through_pointer ? nullptr : m->object;
        } else {
            const auto* const r = as<ReferenceExpression>(inner);
            if (auto* const v = r != nullptr ? as<VariableDeclaration>(r->declaration) : nullptr)
                v->has_address_taken = true;
            inner = nullptr;
        }
    }
    return e;
}

Expression* CNodes::behind(Expression* first, Expression* place) {
    if (first == nullptr) return place;
    if (!is_bit_field(place)) return at(comma(first, address(place)));
    auto* const m = static_cast<MemberExpression*>(place);
    m->object = at(comma(first, address(m->object)));
    return m;
}

Expression* CNodes::at(Expression* pointer) {
    if (auto* const u = as<UnaryExpression>(pointer); u != nullptr && u->op == UnaryOperator::AddressOf)
        if (are_same(u->operand->type.type, static_cast<const PointerType*>(pointer->type.type)->to.type)) return u->operand;
    auto* const e = node<UnaryExpression>(nullptr);
    e->op = UnaryOperator::Dereference;
    e->operand = pointer;
    e->type = static_cast<const PointerType*>(pointer->type.type)->to;
    e->is_lvalue = !e->type->is_function();
    return e;
}

Expression* CNodes::pointer(Expression* e, const Type* to) {
    if (are_same(e->type.type, to)) return e;
    if (auto* const c = as<CastExpression>(e);
        c != nullptr && c->cast == CastKind::Pointer && are_same(c->operand->type.type, to))
        return c->operand;
    CastKind kind = CastKind::Pointer;
    if (e->type->is_integer()) {
        kind = CastKind::IntegerToPointer;
    } else if (!to->is_pointer()) {
        kind = CastKind::PointerToInteger;
    } else {
        const QualifiedType a = static_cast<const PointerType*>(e->type.type)->to,
                            b = static_cast<const PointerType*>(to)->to;
        if (a.qualifiers.based != b.qualifiers.based)
            kind = CastKind::PointerBased;
        else if (unit_.types.size_of(e->type) != unit_.types.size_of(to))
            kind = CastKind::PointerDistance;
    }
    return make_.cast_node(kind, to, e);
}

Expression* CNodes::plus(Expression* p, Expression* bytes) {
    const Type* const type = byte_pointer(p->type.type);
    auto* const e = node<BinaryExpression>(type);
    e->op = BinaryOperator::Add;
    e->left = pointer(p, type);
    e->right = bytes;
    return e;
}
Expression* CNodes::plus(Expression* p, std::int64_t bytes) {
    if (bytes == 0) return p;
    // (one number of two in a row)
    if (auto* const b = as<BinaryExpression>(p);
        b != nullptr && b->op == BinaryOperator::Add && b->type.type == byte_pointer(p->type.type))
        if (const auto* const n = as<IntegerExpression>(b->right)) {
            const std::int64_t sum = static_cast<std::int64_t>(n->value) + bytes;
            if (sum == 0) return b->left;
            b->right = number(sum);
            return b;
        }
    return plus(p, number(bytes));
}

Expression* CNodes::part(Expression* p, std::int64_t bytes, QualifiedType t) {
    t = type(t);
    if (const auto* const from = as<PointerType>(p->type.type); from != nullptr && !from->to->is_function()) {
        t.qualifiers.distance = from->to.qualifiers.distance;
        t.qualifiers.based = from->to.qualifiers.based;
    }
    return at(pointer(plus(p, bytes), pointer_to(t)));
}

Expression* CNodes::member(Expression* place, FieldDeclaration* f) {
    auto* const e = node<MemberExpression>(nullptr);
    e->object = place;
    e->member = f;
    e->type = type(f->type);
    e->type.qualifiers.distance = place->type.qualifiers.distance;
    e->type.qualifiers.based = place->type.qualifiers.based;
    e->is_lvalue = true;
    return e;
}

Expression* CNodes::assign(Expression* to, Expression* value) {
    auto* const e = node<AssignExpression>(to->type.type);
    e->to = to;
    e->value = to->type->is_pointer() && value->type->is_pointer() ? pointer(value, to->type.type) : value;
    return e;
}

Expression* CNodes::binary(BinaryOperator op, Expression* a, Expression* b, const Type* type) {
    auto* const e = node<BinaryExpression>(type != nullptr ? type : word());
    e->op = op;
    e->left = a;
    e->right = b;
    return e;
}

Expression* CNodes::comma(Expression* a, Expression* b) {
    if (a == nullptr) return b;
    if (b == nullptr) return a;
    if (is_simple(a)) return b;
    return binary(BinaryOperator::Comma, a, b, b->type->is_class() ? basic(TypeKind::Void) : b->type.type);
}

Expression* CNodes::choose(Expression* test, Expression* then, Expression* otherwise, const Type* type) {
    auto* const e = node<ConditionalExpression>(type);
    e->test = test;
    e->then = then;
    e->otherwise = otherwise;
    return e;
}

Expression* CNodes::nothing() {
    return make_.cast_node(CastKind::ToVoid, basic(TypeKind::Void), number(0));
}

Expression* CNodes::when(Expression* test, Expression* then) {
    return choose(test, then, nothing(), basic(TypeKind::Void));
}

Expression* CNodes::address_of(FunctionDeclaration* f) {
    Expression* const it = name(f);
    return make_.cast_node(CastKind::FunctionToPointer, pointer_to(it->type), it);
}

Expression* CNodes::call(FunctionDeclaration* f, std::vector<Expression*> arguments, const Type* result) {
    auto* const e = node<CallExpression>(result != nullptr ? result : f->function_type()->result.type);
    e->function = name(f);
    e->arguments = std::move(arguments);
    return e;
}
Expression* CNodes::call(Expression* pointer, std::vector<Expression*> arguments, const Type* result) {
    auto* const e = node<CallExpression>(result);
    e->function = pointer;
    e->arguments = std::move(arguments);
    return e;
}

// ---- variables

VariableDeclaration* CNodes::temporary(QualifiedType t, const char* name) {
    auto* const v = unit_.arena.make<VariableDeclaration>();
    v->name = unit_.arena.name(name + std::to_string(++temporaries_));
    v->at = at_;
    v->type = type(t).type;
    v->is_local = v->is_defined = true;
    v->is_implicit = true;
    v->order = next_order();
    return v;
}

VariableDeclaration* CNodes::data(const std::string& name, QualifiedType t) {
    auto* const v = unit_.arena.make<VariableDeclaration>();
    v->name = v->link_name = unit_.arena.name(name);
    v->type = t;
    v->is_defined = v->is_implicit = true;
    v->order = next_order();
    return v;
}

Again CNodes::once(Expression* value, Expression*& first) {
    if (is_simple(value)) return [this, value] { return copy_of(unit_.arena, value); };
    VariableDeclaration* const v = temporary(value->type);
    first = comma(first, assign(name(v), value));
    return [this, v] { return load(name(v)); };
}

// ---- statements

Statement* CNodes::statement(Expression* e) {
    auto* const s = unit_.arena.make<ExpressionStatement>();
    s->at = at_;
    s->expression = e;
    return s;
}
CompoundStatement* CNodes::compound(std::vector<Statement*> statements) {
    auto* const s = unit_.arena.make<CompoundStatement>();
    s->at = s->end = at_;
    s->statements = std::move(statements);
    return s;
}
Statement* CNodes::give_back(Expression* e) {
    auto* const s = unit_.arena.make<ReturnStatement>();
    s->at = at_;
    s->value = e;
    return s;
}
Statement* CNodes::when(Expression* test, Statement* then) {
    auto* const s = unit_.arena.make<IfStatement>();
    s->at = at_;
    s->test = test;
    s->then = then;
    return s;
}
Statement* CNodes::unless(Expression* test, Statement* then) {
    auto* const s = static_cast<IfStatement*>(when(test, unit_.arena.make<Statement>(StatementKind::Empty)));
    s->otherwise = then;
    return s;
}

} // namespace cb::build::front::cplusplus
