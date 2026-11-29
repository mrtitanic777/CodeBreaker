// translate/backends/pascal_l2.hpp -- the Object Pascal back end for class-shaped L2: a Java or C# program (and, through the rule set c, a C program)
// written as Delphi-mode Object Pascal source (docs/EMIT_ALL_LANGUAGES.md, part 4.2).
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                    // Unit nodes (lang "java" or "csharp")
//     std::vector<pascal_l2::File> out = pascal_l2::files(units);          // Prog.pas (one unit) and Main.lpr (the program); throws Decline
//
// The output is one unit with an interface section (forward declarations of every type, then the enumerations, records, interfaces and classes) and an
// implementation section (the bodies), and a program file that calls the entry. It is written for Free Pascal in Delphi mode (`fpc -Mdelphi Main.lpr`) and
// keeps to what Delphi reads too, except where it says so: `{$INTERFACES CORBA}` (interfaces without reference counting, so that objects stay plain
// objects) and `{$SCOPEDENUMS ON}` are directives both compilers know.
//
// The rule sets: the library calls, string conversions (Concat) and value kinds of the unit's source language are mapped by `Unit.lang`:
//   * java    System.out.println/print, String.length/charAt/equals/isEmpty/substring, Math.abs, Throwable.getMessage, Enum.ordinal/name; its types
//             (int is Integer, long Int64, boolean Boolean, char Word, String string, an array a named dynamic array); a boolean in text is true/false;
//   * csharp  Console.Write/WriteLine, string.Length, Exception.Message; unsigned integers (Byte, Word, Cardinal, QWord) and structs (Pascal records,
//             copied on assignment) are Pascal's own; a boolean in text is True/False; properties are Pascal properties;
//   * c       restated as C# by rules/c_csharp first (the pointer-free subset), then written as csharp.
//
// What it writes: classes with virtual and override, abstract classes and methods, interfaces, constructors (overloaded, chained, with the field
// initialisers after the inherited call), static members (class var, class procedures, the static initialisers in the unit's initialization), simple
// enumerations, records (C# structs, C structs), properties (auto and with bodies), arrays (dynamic, fixed), strings, try/except/finally (nested, as
// Pascal has no combined form), switch on integers, characters and enumerations (as `case`, when no case falls through), loops, integer arithmetic that
// wraps as the source's does (a cast to the type around + - * <<), `div` and `mod`.
//
// What it declines, each with its reason (never silently): generics, lambdas and delegates, library types other than the mapped ones, floating-point numbers in
// text (Pascal's text differs from Java's and .NET's), signed shifts to the right, labelled jumps, goto, a switch on strings or one that falls through,
// multi-dimensional arrays, varargs, operators a program defines, an enum with data, a Java record, an assignment or an increment whose value is used,
// a loop condition that needs a temporary, text that is not ASCII.
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::pascal_l2 {

namespace ir = cb::translate::ir;

// The program is one this back end does not write; the reason says why.
class Decline : public Error {
public:
    explicit Decline(const std::string& why) : Error(why) {}
    CB_ERROR_BOILERPLATE(Decline)
};

// One file of the program: its path under the program's folder and its text.
struct File {
    std::string path;
    std::string text;
};

// The files of the program `units` (Unit nodes): `Prog.pas`, and `Main.lpr` when a static main/Main is among the classes. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// Free Pascal's compiler: CB_FPC, else fpc on the PATH, else the project's toolchains/fpc (found from the working folder upwards), else the usual install folders (C:/FPC/<version>/bin/<target>, Lazarus's fpc). Nothing when it is not there.
std::optional<std::filesystem::path> find_fpc();

// The Free Pascal compiler's arguments that build the files written to a folder (relative to it).
std::vector<std::string> compile_arguments();

}  // namespace cb::translate::backends::pascal_l2
