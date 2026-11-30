// translate/backends/objc_l2.hpp -- the Objective-C back end for class-shaped L2: a C# or Java program (and, through the rule set c, a C program) written as Objective-C
// source (docs/EMIT_ALL_LANGUAGES.md, part 4.4).
//
//     std::vector<objc_l2::File> out = objc_l2::files(units);       // Program.m; throws Decline
//
// Objective-C is C with classes, so the emitter keeps C's own statements and operators (a `for` that continues, a `switch` that falls through, `goto`, `++` inside an
// expression, `&&`, `?:` are written as they are) and writes what Objective-C adds: `@interface`/`@implementation`, instance variables, `-` and `+` methods with their
// selectors (the first part is the method's name, the others `arg1:`, `arg2:` ...), `[recv sel:a arg1:b]` messages, `[[Foo alloc] initWithArg0:a arg1:b]` for `new`, `[super ...]`,
// `self`. Text is printed with printf (a string is a `const char *`, so a program's text is its literals and the values it formats); there is no String class to map.
// Integer types are C's (`-fwrapv`: signed overflow wraps as the source's does); `bool` is C99's.
//
// The rule sets, by `Unit.lang`: csharp (Console.Write/WriteLine), java (System.out.print/println, Math.abs), c (rules/c_csharp first). A boolean in text is True/False for C#
// and true/false for Java.
//
// What it declines, each with its reason: strings other than literals and values formatted into printf, floating-point numbers in text (printf's differ), arrays (C has no
// length and NSArray needs Foundation), exceptions, interfaces, generics, lambdas, delegates, properties, enumerations with data, inner classes, labelled jumps, an unsigned
// shift to the right of a signed value, library members outside the table.
//
// Proof: the project keeps libobjc2 and clang under toolchains/msys2 (MSYS2's packages, unpacked without admin); the adapters build the program with `-fobjc-runtime=gnustep-2.0 -fuse-ld=lld -lobjc`
// against a root class standing for NSObject (the stub Foundation header: libobjc2 has no root class of its own) and run it. Where that runtime is absent they type-check with `clang -fsyntax-only`
// and report `skipped`.
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::objc_l2 {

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

// The files of the program `units`: `Program.m`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// The stand-in for <Foundation/Foundation.h> the type check uses where no runtime is installed (NSObject and the printf family).
std::string stub_foundation_header();

// clang: CB_CLANG, the project's toolchains/msys2/mingw64, the PATH, Visual Studio's LLVM; else nothing.
std::optional<std::filesystem::path> find_clang();

// The folder (mingw64) of the Objective-C runtime the project keeps (libobjc2 from MSYS2, under toolchains/msys2), where there is one to link against and run.
std::optional<std::filesystem::path> find_runtime();

}  // namespace cb::translate::backends::objc_l2
