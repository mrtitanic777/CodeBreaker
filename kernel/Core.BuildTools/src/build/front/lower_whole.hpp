// A function's syntax tree made the tree of the 32-bit generator that takes every function (build/codegen32/whole.hpp).
#pragma once

#include <deque>
#include <map>
#include <memory>
#include <vector>

#include "build/codegen32/whole.hpp"
#include "build/front/lower.hpp"

namespace cb::build::front {

struct LoweredWhole {
    codegen32::whole::Function function;
    std::vector<Symbol> symbols;        // symbols[n] is SymbolId n + 1; the generator adds some
    std::deque<codegen32::whole::InPlaceCode> assembled;    // of _asm: the function's nodes lead to them
    std::deque<codegen32::whole::Passing> passings;        // of #pragma aux, likewise
    std::map<const VariableDeclaration*, int> locals;       // which of the function's locals each is
    bool joins_texts = false;           // equal texts are one
    LineNumbers lines;
};

// (it stays where it is made: the function asks it for symbols)
std::unique_ptr<LoweredWhole> lower_whole(Unit& unit, const FunctionDeclaration& function);

}  // namespace cb::build::front
