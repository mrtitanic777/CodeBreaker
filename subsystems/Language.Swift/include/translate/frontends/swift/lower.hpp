// translate/frontends/swift/lower.hpp -- a typed Swift program as L2 that C can say: structs, unions, functions and plain calls.
//
//     ir::Node* unit = swift::lower(arena, sema);      // a Unit of language "c"; backends/c_l2.hpp writes it
//
// What Swift does by itself is written out: references are counted (sw_retain, sw_release and a copy and a drop function for each type
// that needs them), arithmetic is checked, an error is looked for after each call that may throw. What every program needs is
// config/swift/runtime.h and runtime.c, which the unit names and does not declare. Parameters are lent, results are given.
#pragma once

#include "core/arena.hpp"
#include "l2/ir.hpp"
#include "translate/frontends/swift/sema.hpp"

namespace cb::translate::frontends::swift {

struct LowerOptions {
    bool drop_globals = false;   // lets the program's variables go at its end, so that what is left was leaked (for tests)
};
ir::Node* lower(Arena& arena, Sema& sema, const LowerOptions& options = {});

}  // namespace cb::translate::frontends::swift
