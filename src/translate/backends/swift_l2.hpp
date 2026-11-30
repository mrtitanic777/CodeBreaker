// translate/backends/swift_l2.hpp -- the Swift back end for class-shaped L2: a C# or Java program (and, through the rule set c, a C program) written as Swift source
// (docs/EMIT_ALL_LANGUAGES.md, part 4.4).
//
//     std::vector<swift_l2::File> out = swift_l2::files(units);      // main.swift; throws Decline
//
// Swift is stricter than the languages it is written from, and the emitter writes out what they leave implicit: the wrapping operators (`&+ &- &*`: Swift traps on overflow,
// the source wraps), `Int64(x)` where the source widens by itself (Swift never converts between integer types), `T(truncatingIfNeeded: x)` for a narrowing cast, the
// default value of every stored property (so that the initialisers' order is the source's), `override` where a method overrides, `inout` and `&` for ByRef, `x &+= 1` for
// `x++` as a statement. Classes are classes, structs structs (value semantics as in C# and C), `static func`/`static var` for statics, reference types are written `Foo!` so
// that `nil` has a place, unlabelled parameters (`func f(_ a: Int32)`), a switch with a `default: break` where the source has none.
//
// The rule sets, by `Unit.lang`: csharp (Console.Write/WriteLine, string.Length), java (System.out.print/println, String.length, Math.abs), c (through rules/c_csharp). A boolean in text
// is True/False for C# and true/false for Java.
//
// What it declines, each with its reason: exceptions (Swift's are values thrown by `throws` functions), arrays and collections, characters, floating-point numbers in text
// (Swift writes them its own way), interfaces, generics, lambdas, delegates, properties, a method that hides one of its base class (C#'s `new`), a `for` that continues, labelled
// jumps, goto, a switch that falls through, an increment or assignment whose value is used, an unsigned shift to the right of a signed value, library members outside the table.
//
// Proof: the project keeps Swift 6.4.3 for Windows under toolchains/swift; the adapters build the file with it (under the MSVC environment) and run it; the golden text and the refusals'
// reasons are held by `translate.swift_l2`. Without the toolchain the suite reports `skipped`.
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::swift_l2 {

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

// The files of the program `units`: `main.swift`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// swiftc: CB_SWIFTC, the project's toolchains/swift (Swift for Windows unpacked from its installer without admin), the PATH. Nothing when it is not there.
std::optional<std::filesystem::path> find_swiftc();

// What a build and a run need besides the compiler: the SDK, the PATH holding the runtime's DLLs, the MSVC environment's script (vcvars64.bat: swiftc links with the MSVC linker).
struct Environment {
    std::filesystem::path swiftc, sdk, vcvars;
    std::string path;
};
std::optional<Environment> find_environment();

}  // namespace cb::translate::backends::swift_l2
