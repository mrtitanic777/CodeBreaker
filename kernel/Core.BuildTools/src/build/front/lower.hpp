// A function's syntax tree made the tree CodeBreaker's own code generators take (build/codegen16/tree.hpp).
#pragma once

#include <cstdint>
#include <map>
#include <tuple>
#include <optional>
#include <stdexcept>
#include <utility>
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

// The place a debugger is told, Microsoft's: of a statement the one where it ends, or, when there are others in it, where its head ends.
Position place_of(const Statement* s);

// The lines a function has code of. They may be of several files, so the generators know each by its number here.
class LineNumbers {
public:
    int of(const Position& at);     // from 1 on; 0: a place that is not known
    int of(const Statement* s) { return of(place_of(s)); }
    const Position& operator[](int number) const { return places_.at(static_cast<std::size_t>(number) - 1); }
    // From here on the lines are in this block: one with two blocks on it has a number for each.
    void enter(int block) { block_ = block; }
    int block_of(int number) const { return blocks_.at(static_cast<std::size_t>(number) - 1); }

private:
    std::vector<Position> places_;
    std::vector<int> blocks_;       // of each place
    int block_ = 0;
    std::map<std::tuple<std::uint32_t, std::uint32_t, int>, int> known_;      // by file, line and block
};

struct Lowered {
    codegen16::Function function;
    std::vector<Symbol> symbols;        // symbols[n] is SymbolId n + 1
    std::map<const VariableDeclaration*, int> locals;       // which of the function's locals each is
    bool joins_texts = false;           // equal texts are one
    LineNumbers lines;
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

// `may_be_quick`: a function that is not to be optimized is for the generator for those (codegen16/quick.hpp), else it is made as any other.
Lowered lower(Unit& unit, const FunctionDeclaration& function, bool may_be_quick = true);

}  // namespace cb::build::front
