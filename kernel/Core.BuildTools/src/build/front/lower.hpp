// A function's syntax tree made the tree CodeBreaker's own code generators take (build/codegen16/tree.hpp).
#pragma once

#include <optional>
#include <stdexcept>
#include <vector>

#include "build/codegen16/tree.hpp"
#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

// What a SymbolId of the generator stands for.
struct Symbol {
    enum class Kind : std::uint8_t {
        Declaration,    // a function or a variable
        Text,           // a string
        Routine,        // one of the compiler's library, by its name in the object file
        DataGroup,      // DGROUP
        Import,         // where the address of a declaration of another module is (__imp__x)
        Segment,        // a segment by its name
        Thread,         // a variable each thread has for itself: where it is among those
        Number,         // a floating number among the constants
        ScopeTable,     // of the function's __try
    };
    Kind kind = Kind::Declaration;
    const ValueDeclaration* declaration = nullptr;
    const TextExpression* text = nullptr;
    Name name = nullptr;
    double number = 0;
    bool is_single = false;     // the number has 4 bytes
};

struct Lowered {
    codegen16::Function function;
    std::vector<Symbol> symbols;        // symbols[n] is SymbolId n + 1
};

// Thrown for what the generators are not told of yet.
class NotTaken : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

std::optional<codegen16::Relation> relation_of(BinaryOperator op);

Lowered lower(Unit& unit, const FunctionDeclaration& function);

}  // namespace cb::build::front
