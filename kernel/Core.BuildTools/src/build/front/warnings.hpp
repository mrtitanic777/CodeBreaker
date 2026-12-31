// What Microsoft's compilers warn of at the levels 2 to 4 in code that is right: numbers that may be cut off, parameters nobody names,
// conditions that are constant and the like. What they say and at which level was measured with 1.52c, 2.0 and 4.0.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

// char 1, short 2, int 3, long 4: a long is longer than an int to 1.52c, and to the others as long.
int number_rank(const Type* type);
// The type of a number as Microsoft's compilers name it.
QualifiedType named_type(const TypeTable& types, const Expression* e);

class Warnings {
public:
    explicit Warnings(Unit& unit) : unit_(unit) {}

    // A number that the language converts by itself. `place` is what does it: "=", "return" ...
    void of_conversion(const Expression* from, QualifiedType to, std::string_view place) const;

    enum class Condition : std::uint8_t { If, Loop, EndOfLoop };    // EndOfLoop: do ... while
    void of_condition(const Expression* test, Condition where, const FunctionDeclaration* in) const;

    // Two numbers that are compared, or a minus before one.
    void of_signs(const Expression* left, const Expression* right, std::string_view sign, Position at) const;
    void of_minus(const Expression* operand, Position at) const;
    // An argument (before it is converted) whose size is not the parameter's.
    void of_argument_size(const Expression* argument, const Type* parameter) const;
    // A far pointer that is made a near one, and in 16 bits a pointer that becomes a number of another size.
    void of_lost_segment(const Expression* pointer) const;
    void of_pointer_as_number(const Expression* pointer, const Type* to) const;
    // (type)x: a pointer and a number that are not as long. `made` is what the cast gave.
    void of_cast(const Expression* from, QualifiedType to, const Expression* made, Position at, const FunctionDeclaration* in) const;

    // An expression that is a statement.
    void of_statement(const Expression* e, Position at, const FunctionDeclaration* in) const;

    // What a function's returns gave.
    struct Returns {
        bool any = false, with_value = false, has_assembly = false;
    };
    // At a function's end: labels and variables nobody names, and the value that is not given back.
    void of_end(const FunctionDeclaration& f, std::span<const LabelDeclaration* const> labels, std::span<const VariableDeclaration* const> variables, const Returns& returns) const;
    // `return;` where a value is due.
    void of_empty_return(const FunctionDeclaration& f, Position at) const;
    // `int;`, `struct { int a; };`: nothing is declared.
    void of_empty_declaration(QualifiedType type, const Declaration* defined, Position at) const;
    // One that is const and is given no value.
    void of_constant(const VariableDeclaration& v) const;

    void of_nameless_record(Position at) const;
    void of_parameters(const FunctionDeclaration& f, Position end) const;
    void of_unused_function(const FunctionDeclaration& f, Position end) const;
    // At the end of the file: what was said of functions that are made.
    void say_held() const;

private:
    void hold(const FunctionDeclaration* in, Position at, int number, std::string text, int level = 4) const;
    bool is_16() const { return unit_.target.is_16(); }

    Unit& unit_;
};

} // namespace cb::build::front
