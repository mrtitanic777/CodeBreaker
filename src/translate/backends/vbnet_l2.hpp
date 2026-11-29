// translate/backends/vbnet_l2.hpp -- the VB.NET back end for class-shaped L2: a C# program, a Java one, or (through the rule set c) a C one, written as Visual Basic
// source (docs/EMIT_ALL_LANGUAGES.md, part 4.3).
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                    // Unit nodes (lang "csharp" or "java")
//     std::vector<vbnet_l2::File> out = vbnet_l2::files(units);            // Program.vb; throws Decline
//
// VB.NET runs on the .NET the C# does, so a C# program's library is the same library: its calls are written as they are (`System.Console.WriteLine`, `List(Of T).Add`,
// `String.Join`), its types by their .NET names. What the language does differently the emitter writes out: `\` for integer division, `Mod`, `AndAlso`/`OrElse`,
// `Is`/`IsNot` for references, `If(c, a, b)`, `Select Case`, `For Each`, `CType`/`CInt`..., the conversions C# makes by itself between the narrow integers (VB's
// arithmetic on a Byte stays a Byte: the operands are widened to the type of the result), truncation for a float cast to an integer (`CInt` rounds), unchecked
// arithmetic (the program is built with -removeintchecks+, as C# is by default), `Implements I.m` on each member that implements an interface member.
//
// The rule sets, by `Unit.lang`:
//   * csharp  as it is (the whole of the C# model that VB has a form for: classes, structs, interfaces, enums, delegates, properties, generics with constraints,
//             lambdas, try/catch/finally with filters, goto, ParamArray, ByRef);
//   * java    System.out.println/print, String's basic members, Math.abs/max/min, Integer.MAX_VALUE/MIN_VALUE, Throwable.getMessage, Enum.ordinal/name, the common
//             exceptions as .NET's; a boolean in text is true/false; a double in text is declined (Java and .NET write it differently);
//   * c       restated as C# by rules/c_csharp first.
//
// What it declines, each with its reason: operators and indexers a program defines, events, records, iterators and async methods, checked arithmetic, pattern variables,
// a switch that falls through, labelled break and continue, an assignment or increment whose value is used inside a loop condition or the right of && or ||, library
// members of Java outside the table, generics of the Java library, text that is not valid in a VB string literal.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::vbnet_l2 {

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

// The files of the program `units`: `Program.vb`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// The compiler's switches that go with the source: the language options of the file are in it; these are the project's (-removeintchecks+ ...).
std::vector<std::string> compile_arguments();

}  // namespace cb::translate::backends::vbnet_l2
