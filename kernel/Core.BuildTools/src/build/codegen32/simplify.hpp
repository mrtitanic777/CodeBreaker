// The tree made simpler before it is written out: numbers worked out, conversions taken away, operators changed for cheaper ones, and the values of
// variables carried forward to where they are used.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

void simplify(Function& f);

// The same tree, with nothing in it that changes anything.
bool same_tree(const Node* a, const Node* b);
// Whether working it out changes anything, or may.
bool changes_something(const Node* n);

}  // namespace cb::build::codegen32
