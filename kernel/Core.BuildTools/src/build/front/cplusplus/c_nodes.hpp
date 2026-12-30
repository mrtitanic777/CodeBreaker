// Nodes of plain C for what C++ leaves to the compiler, and the types of C for its references and pointers to members.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "build/front/expressions.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front::cplusplus {

// Makes the same expression again each time it is asked for: a node stands in one place of a tree only.
using Again = std::function<Expression*()>;

class CNodes {
public:
    CNodes(Unit& unit, Expressions& make) : unit_(unit), make_(make), order_(1 << 20) {}

    // ---- types
    const Type* basic(TypeKind kind) const { return unit_.types.basic(kind); }
    const Type* word() const { return basic(TypeKind::Int); }
    // A reference as the pointer it is, a pointer to a member as a number, an address or a record of them.
    QualifiedType type(QualifiedType t);
    // `void (*)()`, for tables: no call goes through one before it is made another.
    const Type* code_pointer(Distance distance = Distance::Default);
    // A pointer to bytes, as far as this one leads.
    const Type* pointer_like(const Expression* pointer, QualifiedType to); // to something else that is as far away
    const Type* byte_pointer(const Type* like);
    const Type* pointer_to(QualifiedType to) { return unit_.types.pointer_to(to); }
    // A record of so many bytes, to copy with.
    const Type* block(std::uint32_t size, std::uint32_t alignment);
    // A record with these members, named m0, m1 ...
    ClassDeclaration* record(const std::string& name, const std::vector<QualifiedType>& members);
    static FieldDeclaration* field(const Type* record, std::size_t index);

    // ---- expressions
    Expression* number(std::int64_t value, const Type* type = nullptr);
    Expression* name(ValueDeclaration* d); // the place; its type is that of C
    Expression* load(Expression* place);
    Expression* address(Expression* place);
    Expression* at(Expression* pointer);                      // *pointer
    Expression* behind(Expression* first, Expression* place); // the place, when `first` is done
    Expression* pointer(Expression* e, const Type* to);
    Expression* plus(Expression* pointer, Expression* bytes); // as a pointer to bytes
    Expression* plus(Expression* pointer, std::int64_t bytes);
    // What of type `t` lies so many bytes behind a pointer.
    Expression* part(Expression* pointer, std::int64_t bytes, QualifiedType t);
    Expression* member(Expression* place, FieldDeclaration* f);
    Expression* assign(Expression* to, Expression* value);
    Expression* binary(BinaryOperator op, Expression* a, Expression* b, const Type* type = nullptr);
    Expression* comma(Expression* a, Expression* b); // (null: only the other)
    Expression* choose(Expression* test, Expression* then, Expression* otherwise, const Type* type);
    Expression* when(Expression* test, Expression* then); // then nothing comes of it
    Expression* nothing();                                // of type void
    Expression* call(FunctionDeclaration* f, std::vector<Expression*> arguments, const Type* result = nullptr);
    Expression* call(Expression* pointer, std::vector<Expression*> arguments, const Type* result);
    Expression* address_of(FunctionDeclaration* f);

    // ---- variables of the compiler's own
    VariableDeclaration* temporary(QualifiedType type, const char* name = "$T");
    VariableDeclaration* data(const std::string& name, QualifiedType type); // outside functions
    // The value, worked out once: `first` gets what puts it into a variable when it could change or costs something.
    Again once(Expression* value, Expression*& first);

    // ---- statements
    Statement* statement(Expression* e);
    CompoundStatement* compound(std::vector<Statement*> statements);
    Statement* give_back(Expression* e);
    Statement* unless(Expression* test, Statement* then);
    Statement* when(Expression* test, Statement* then);

    Unit& unit() { return unit_; }
    int next_order() { return ++order_; }

private:
    template <class T> T* node(const Type* type) {
        T* const n = unit_.arena.make<T>();
        n->type = type;
        n->at = at_;
        return n;
    }

public:
    Position at_; // of what is made now
    // What a function is in C: its own type is changed only when nobody asks for it as C++ any more.
    std::function<const Type*(const FunctionDeclaration&)> function_type;

private:
    Unit& unit_;
    Expressions& make_;
    int order_;
    int temporaries_ = 0;
    std::map<std::pair<std::uint32_t, std::uint32_t>, const Type*> blocks_;
    std::map<std::vector<const Type*>, const Type*> member_pointers_;
};

// Whether a node of C can be worked out twice, and gives the same as long as nobody assigns to its variables.
bool is_simple(const Expression* e);
bool is_bit_field(const Expression* place); // it has no address

} // namespace cb::build::front::cplusplus
