// Sums and products with numbers in them, put together as Microsoft C 8 does before it chooses instructions: x * 6 + 6 is (x + 1) * 6. What makes an
// address goes the other way, so that the number is part of the instruction: p + (i + 1) * 6 is p + i * 6 + 6.
#pragma once

#include <functional>

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// Makes an operator of two values, simplified.
using MakeNode = std::function<Node*(Op op, Type type, Node* a, Node* b)>;

// `e`, an operator of two values, put together; null when there is nothing to do.
Node* put_together(Function& f, const Node& e, const MakeNode& make);
// A product or quotient by a number, less than 0 instead: what `-(x / 7)` is. Null for any other, and for a small factor, whose sign is turned at the end.
Node* turned_over(Function& f, const Node& e, const MakeNode& make);
// What is added to an address, its numbers taken out of the products.
Node* taken_out(Function& f, Node* e, const MakeNode& make);

}  // namespace cb::build::codegen16
