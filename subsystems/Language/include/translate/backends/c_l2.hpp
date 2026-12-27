// translate/backends/c_l2.hpp -- an L2 unit of language "c" as C source.
//
//     std::string text = c_l2::write(*unit);
//
// For units already in C's own terms, as the Swift compiler's lowering makes them (frontends/swift/lower.hpp): structs and unions
// (ClassDecl), variables (FieldDecl), functions (MethodDecl of kind "function"), pointers and calls. Nothing is worked out here: a
// node C has no words for is a Decline. The C is C89 with `long long`, which OpenWatcom, GCC and Clang build. (The "c" back end
// writes Java and C# as C, which is another matter.)
#pragma once

#include <string>

#include "l2/ir.hpp"

namespace cb::translate::backends::c_l2 {

std::string write(const ir::Node& unit);

}  // namespace cb::translate::backends::c_l2
