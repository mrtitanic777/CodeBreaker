// Makes the nodes of expressions: their types are worked out, their operands converted, what is constant is folded, and what is wrong is said.
#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "build/front/mismatches.hpp"
#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

class Expressions {
public:
    explicit Expressions(Unit& unit) : unit_(unit) {}

    Expression* error(Position at);
    IntegerExpression* integer(const Type* type, std::uint64_t value, Position at);     // cut to the type
    FloatingExpression* floating(const Type* type, const Real& value, Position at);
    Expression* text(std::string bytes, bool is_wide, Position at);                     // (the 0 is added)
    Expression* reference(Declaration* declaration, Position at);                       // a variable, function or enumerator
    bool only_measures() const { return only_measures_; }
    bool set_only_measures(bool on) { return std::exchange(only_measures_, on); }       // in the operand of sizeof; what it was before

    // What an operand is worth: what an lvalue holds, an array's or a function's address.
    Expression* value(Expression* e);
    const IntegerExpression* constant_of(const Expression* e) const;
    Expression* promoted(Expression* e);        // (value, and the integer promotion)

    // As the language converts by itself: for an assignment, an argument, a return. It says what does not fit.
    enum class For : std::uint8_t { Assignment, Argument, Return, Initializer };
    Expression* convert(Expression* e, QualifiedType to, For why);
    Expression* cast(QualifiedType to, Expression* e, Position at);
    // A number made another type without a written cast.
    Expression* converted_number(const Type* to, Expression* e);
    // An argument no parameter is known for: char and short as int, float as double, a near pointer as the model has them.
    Expression* unprototyped(Expression* e);

    Expression* unary(UnaryOperator op, Expression* operand, Position at);
    Expression* binary(BinaryOperator op, Expression* left, Expression* right, Position at);
    Expression* assign(Expression* to, Expression* value, Position at);
    Expression* assign_with(BinaryOperator op, Expression* to, Expression* value, Position at);
    Expression* conditional(Expression* test, Expression* then, Expression* otherwise, Position at);
    Expression* call(Expression* function, std::vector<Expression*> arguments, Position at);
    Expression* index(Expression* array, Expression* index, Position at);
    Expression* member(Expression* object, bool through_pointer, Name name, Position at);
    Expression* size_of(QualifiedType type, Position at);
    Expression* segment_offset(Expression* segment, Expression* offset, Position at);
    // What if, while, for, !, && and || look at: a scalar's value, not made 0 or 1.
    Expression* test(Expression* e);

    // A node of no more work than putting it round another (C++ makes its conversions with it).
    CastExpression* cast_node(CastKind kind, QualifiedType to, Expression* operand);

    // An integer's value where the language wants a constant; none: it is none.
    std::optional<std::int64_t> constant(const Expression* e) const;

    // Whether two types are the same to C: near is what the model says anyway, a list of parameters fits none.
    bool same(QualifiedType a, QualifiedType b, bool with_qualifiers = true) const;
    // What two pointers lead to, for 4.0: it does not look at how parameters are written behind a second pointer or in a result.
    bool same_to_4(QualifiedType a, QualifiedType b) const;
    // How a declaration goes with an earlier one of the same name.
    enum class Likeness { Same, OtherModifiers, OtherType };
    Likeness likeness(QualifiedType before, QualifiedType now) const;
    // What is known of both together (an array's count, a function's parameters).
    QualifiedType merged(QualifiedType a, QualifiedType b);

    // The type of a pointer to what `e` is (the distance: where the variable is).
    const Type* pointer_to(const Expression* e);

private:
    Expression* folded(UnaryExpression* e);
    Expression* folded(BinaryExpression* e);
    Expression* folded(CastExpression* e);
    bool is_null(const Expression* e) const;
    bool is_changeable(const Expression* e, std::string_view sign, Position at);       // by that sign; else it is said
    // An operator that cannot work on what stands beside it.
    Expression* wrong_operand(std::string_view sign, const Expression* operand, Position at);
    Expression* wrong_operands(std::string_view sign, const Expression* left, const Expression* right, Position at, bool only_whole);
    Expression* convert(Expression* e, QualifiedType to, For why, Mismatches::Added& added);
    Expression* add(BinaryOperator op, Expression* left, Expression* right, Position at);
    Expression* compare(BinaryOperator op, Expression* left, Expression* right, Position at);
    Expression* node(BinaryOperator op, const Type* type, Expression* left, Expression* right, Position at);

    Unit& unit_;
    bool only_measures_ = false;
};

}  // namespace cb::build::front
