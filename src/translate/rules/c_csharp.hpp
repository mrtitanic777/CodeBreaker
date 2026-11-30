// translate/rules/c_csharp.hpp -- the rule set c of the C# back end (docs/EMIT_ALL_LANGUAGES.md, part 1): the units the clang front end makes of a C program
// restated as C#-shaped L2, which the back end's plain lowering (dotnet/decompiler/csharp/l2_syntax_builder) writes.
//
//     Arena arena;
//     c_csharp::Result r = c_csharp::lower(arena, units);       // copies: the units are not changed
//     // r.units: lang "csharp", one static class holding the functions and globals, the structs as C# structs
//     // r.declined: what C has that this rule set cannot carry, each with its reason
//
// What it carries (the pointer-free subset):
//   * functions and globals become the static members of one class (`main` is `Main`, returning the exit code); enum constants are constants;
//   * C's integer types are C#'s (`char` is sbyte, `long` is what the front end made of it for its target), arithmetic wraps as the program was built to
//     (the judge builds it at -O0), conversions the front end made implicit are written as casts;
//   * C's truth values are int, C#'s are bool: a comparison or a logical operator is a bool where a condition wants one and `x ? 1 : 0` where the program
//     uses it as a number; a condition that is a number is `x != 0`;
//   * printf of a literal format with %d %i %u %ld %lu %lld %llu %x %X %c %s (a literal) %%, putchar and puts are Console.Write of the text built at translation
//     time;
//   * fixed arrays are `new T[n]`, structs are C# structs (no array members).
//
// What it declines, with the reason: pointers (they need `unsafe` code, which the plain lowering does not write yet), strings other than printf's, floating-point
// printf conversions, a width or a precision in a conversion, unions, goto, function pointers, static locals, a main with arguments, a library function the
// rule set does not know.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "translate/ir.hpp"

namespace cb::translate::rules::c_csharp {

struct Result {
    std::vector<ir::Node*> units;       // in the arena given; Unit::lang "csharp"
    std::vector<std::string> declined;  // "where: reason"; the units must not be written when this is not empty
};

Result lower(Arena& arena, std::span<ir::Node* const> units);

}  // namespace cb::translate::rules::c_csharp
