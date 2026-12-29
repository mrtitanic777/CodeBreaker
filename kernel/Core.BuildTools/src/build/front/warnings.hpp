// What Microsoft's compilers warn of at the levels 2 to 4 in code that is right: numbers that may be cut off, parameters nobody names,
// conditions that are constant and the like. What they say and at which level was measured with 1.52c, 2.0 and 4.0.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

class Warnings {
public:
    explicit Warnings(Unit& unit) : unit_(unit) {}

    // A number that the language converts by itself. `place` is what does it: "=", "return" ...
    void of_conversion(const Expression* from, QualifiedType to, std::string_view place) const;

    enum class Condition : std::uint8_t { If, Loop, EndOfLoop };    // EndOfLoop: do ... while
    void of_condition(const Expression* test, Condition where, const FunctionDeclaration* in) const;

    // An expression that is a statement.
    void of_statement(const Expression* e, Position at, const FunctionDeclaration* in) const;

    void of_nameless_record(Position at) const;
    void of_parameters(const FunctionDeclaration& f, Position end) const;
    void of_unused_function(const FunctionDeclaration& f, Position end) const;
    // At the end of the file: what was said of functions that are made.
    void say_held() const;

private:
    void hold(const FunctionDeclaration* in, Position at, int number, std::string text) const;
    bool is_16() const { return unit_.target.is_16(); }

    Unit& unit_;
};

} // namespace cb::build::front
