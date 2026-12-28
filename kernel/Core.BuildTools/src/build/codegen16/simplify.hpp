// The tree of a 16-bit function put into the form Microsoft C 8 works from: constants worked out, conversions that change nothing taken away,
// bytes kept bytes, a loop's test at its bottom.
#pragma once

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

void simplify(Function& function);

// The bits of a constant, as its type has them.
std::int32_t as_type(std::int32_t value, Type type);

// True when working the expression out changes something: memory, or what a call does.
bool has_effect(const Node& e);
bool has_call(const Node& e);
// Whether a call is given the address of a variable of the function's own (not a parameter's): Microsoft C then leaves its other variables' stores be.
bool lends_a_variable(const Function& f);
bool same_tree(const Node& a, const Node& b);

}  // namespace cb::build::codegen16
