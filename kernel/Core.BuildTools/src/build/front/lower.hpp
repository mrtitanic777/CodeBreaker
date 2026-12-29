// A function's syntax tree made the tree CodeBreaker's own code generators take (build/codegen16/tree.hpp).
#pragma once

#include <map>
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
        Storage,        // where the function puts the record it gives back
    };
    Kind kind = Kind::Declaration;
    const ValueDeclaration* declaration = nullptr;
    const TextExpression* text = nullptr;
    Name name = nullptr;
    double number = 0;
    int size = 8;               // the bytes of the number (4, 8 or 10), or of the storage
};

struct Lowered {
    codegen16::Function function;
    std::vector<Symbol> symbols;        // symbols[n] is SymbolId n + 1
    std::map<const VariableDeclaration*, int> locals;       // which of the function's locals each is
    bool joins_texts = false;           // equal texts are one
    std::vector<const Scope*> blocks;   // the names of each of the function's blocks

    // The number of one that may be known already. `order`: where it is declared.
    codegen16::SymbolId symbol(const Symbol& s, int order = 0);
};

// Thrown for what the generators are not told of yet.
class NotTaken : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

std::optional<codegen16::Relation> relation_of(BinaryOperator op);

// The line a debugger is told, Microsoft's: of a statement the one where it ends, or, when there are others in it, where its head ends.
int line_of(const Position& at);
int line_of(const Statement* s);

// `may_be_quick`: a function that is not to be optimized is for the generator for those (codegen16/quick.hpp), else it is made as any other.
Lowered lower(Unit& unit, const FunctionDeclaration& function, bool may_be_quick = true);

}  // namespace cb::build::front
