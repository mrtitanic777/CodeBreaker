// translate/backends/d_l2.hpp -- the D back end for class-shaped L2: a C# or Java program (and, through the rule set c, a C program) written as D source
// (docs/EMIT_ALL_LANGUAGES.md, part 4.7).
//
//     std::vector<d_l2::File> out = d_l2::files(units);      // app.d; throws Decline
//
// D is the closest of the new languages to Java and C#: classes with single inheritance, interfaces, `override`, `static`, `this(...)` constructors with `super(...)`, structs with
// value semantics, `try`/`catch`/`finally`, `switch` with `case a, b:` (no fall-through: each case ends in break, return, goto or throw), `for`/`while`/`do`, `goto`, `cast(T)`, `is`,
// `~` for string concatenation, `writeln`/`write` for output. Integers wrap as the source's do. What the emitter writes out: `string` text built with `to!string` for non-strings, a boolean in
// text as `True`/`False` (C#) or `true`/`false` (Java), `Foo.init` for a struct's default, `new Foo(args)` for objects, `(cast(Foo) x) !is null` for `instanceof`.
//
// The rule sets, by `Unit.lang`: csharp (Console.Write/WriteLine, string.Length, Exception.Message), java (System.out.print/println, String.length, Math.abs, Throwable.getMessage, the
// common exceptions as D's `Exception`), c (through rules/c_csharp).
//
// What it declines, each with its reason: arrays and collections, characters, floating-point numbers in text (D writes them its own way), generics, lambdas, delegates, properties,
// enumerations, operators a program defines, a switch that falls through, labelled jumps, an `unsigned` shift of a signed value, library members outside the table.
//
// Proof: LDC (the LLVM D compiler, toolchains/ldc, built with the MSVC linker) builds the files and the adapters run them (`translate conform --backends d`).
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::d_l2 {

namespace ir = cb::translate::ir;

class Decline : public Error {
public:
    explicit Decline(const std::string& why) : Error(why) {}
    CB_ERROR_BOILERPLATE(Decline)
};

struct File {
    std::string path;
    std::string text;
};

// The files of the program `units`: `app.d`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// The D helpers that write a double or float the way Java (cb_jfloat) and C# (cb_cfloat) do; the program carries them when it prints one.
std::string float_helpers();

// ldc2: CB_LDC2, the project's toolchains/ldc, the PATH. Nothing when it is not there.
std::optional<std::filesystem::path> find_ldc();

}  // namespace cb::translate::backends::d_l2
