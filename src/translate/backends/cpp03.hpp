// translate/backends/cpp03.hpp -- the Java transpiler's C++03 / C++17 body writer (java/cpp03/cpp03.hpp) as the back ends here name it.
//
// The writer lives in java, under the translator: it is written in terms of the Java front end's types and emitters. The C, Go and Rust
// back ends of Java programs share its rules (operand order, what is declined, the literals), as `cpp03::`.
#pragma once

#include "java/cpp03/cpp03.hpp"

namespace cb::translate::backends {
namespace cpp03 = ::cb::java::cpp03;
}  // namespace cb::translate::backends
