// The order of operands that may change places. Visual C++ 2.0 gives every tree a key, made of the numbers of the names in it, and puts the larger key left.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// A tree's key: its weight in steps of 16 and a digit that spreads equal ones.
int key_of(const Function& f, const Node* n);
// The key of a term that is taken away in a sum, from the key of the term.
int key_of_negated(int key);

// Puts the operands of every operator in their order. (Sums are put in order as they are written out: lower.cpp.)
void put_in_order(const Function& f, Node* n);

}  // namespace cb::build::codegen32
