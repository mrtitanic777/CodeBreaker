// translate/backends/fsharp_l2.hpp -- the F# back end for class-shaped L2: a C# program, or (through the rule set c) a C one, written as F# source
// (docs/EMIT_ALL_LANGUAGES.md, part 4.6).
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                  // Unit nodes (lang "csharp"; a C program after rules/c_csharp)
//     std::vector<fsharp_l2::File> out = fsharp_l2::files(units);       // Program.fs; throws Decline
//
// F# runs on the .NET the C# does, so a C# program's library is the same library: its calls are written as they are (`System.Console.WriteLine`,
// `List<T>.Add`, `s.ToUpper()`), its types by their .NET names. What the language does differently the emitter writes out:
//   * a program is a `namespace rec` (types in any order), one file; a class is a class with explicit constructors (`new(...) = { inherit Base(...); f = ... } then ...`)
//     and `val mutable` fields, `[<AllowNullLiteral>]` so null means what it does in C#; static fields live in a companion type (`Name__S`, `static member val`);
//     a static class is `[<AbstractClass; Sealed>]`; an abstract method is `abstract`, a virtual one `abstract` and `default`, an overriding one `override`;
//     an interface member is implemented by a public member of the class and an `interface I with` that calls it;
//   * statements are written as F#'s imperative forms (`let mutable`, `<-`, `while`, `for ... in`, `match`, `try ... with`), and the control flow F# has no
//     statement for -- `return` that is not the last statement, `break`, `continue` -- by flags (`__ret`, `__brkN`, `__contN`) that the loops and the
//     statements after a jump test, so every C# control flow that nests is carried;
//   * numbers are never converted by F# itself: an operand, an argument, an assigned value, a returned one is converted to the type C# gave it (`int64 x`,
//     `char (x + 1)`), a char is a number only through `int`; `==` on references is `obj.ReferenceEquals`, on strings and numbers `=`; a value in a string is
//     `String.Concat(box x)` (so a bool is True as in C#).
//
// What it declines, each with its reason: structs, records, delegates and lambdas, events, operators, indexers, iterators and async methods, generics, `using`,
// goto and labels, a break inside a switch that is not its last statement, checked arithmetic, pattern variables, library interfaces a class implements.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::fsharp_l2 {

namespace ir = cb::translate::ir;

// The program is one this back end does not write; the reason says why.
class Decline : public Error {
public:
    explicit Decline(const std::string& why) : Error(why) {}
    CB_ERROR_BOILERPLATE(Decline)
};

struct File {
    std::string path;
    std::string text;
};

// The files of the program `units`: `Program.fs`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

}  // namespace cb::translate::backends::fsharp_l2
