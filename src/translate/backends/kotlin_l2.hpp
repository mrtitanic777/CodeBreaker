// translate/backends/kotlin_l2.hpp -- the Kotlin back end for class-shaped L2: a Java program, or any managed program a rule set has restated as one (rules/csharp_java,
// rules/python_java), written as Kotlin source for the JVM (docs/EMIT_ALL_LANGUAGES.md, part 4.5).
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                 // Unit nodes of Java-shaped L2
//     std::vector<kotlin_l2::File> out = kotlin_l2::files(units);       // one Name.kt for each top-level class, and Main.kt; throws Decline
//
// Kotlin and Java share the JVM and its library, so the library's calls are written as they are (`System.out.println`, `Math.abs`, `java.util.ArrayList<Long>()`);
// what Kotlin says differently the emitter writes out:
//   * a class is `open` (Java's methods are virtual), its constructors are secondary constructors (`constructor(a: Int) : super(...) { ... }`), a method that overrides
//     one of the program's (or Object's toString, equals, hashCode) is `override`, statics are in a `companion object` (`@JvmStatic` on its functions);
//   * `static` members are reached as `Owner.name`, `new T(a)` is `T(a)`, a ternary `if (c) a else b`, a cast `x.toInt()`, and no number is ever converted by Kotlin itself:
//     an operand, an argument, an assigned value or a returned one is converted to the type the Java gave it (`x.toLong()`, `(c.code + 1).toChar()`), a char is a number only
//     through `.code`; `==` on references is `===`;
//   * `<<`, `>>`, `>>>`, `&`, `|`, `^`, `~` are `shl`, `shr`, `ushr`, `and`, `or`, `xor`, `inv()`; String.length() is `length`, charAt(i) `[i]`, List.size() `size`, toUpperCase()
//     `uppercase()`, Throwable.getMessage() `message`;
//   * a counted for loop (`for (int i = a; i < b; i++)` whose body does not assign i) is `for (i in a until b)`, any other is a `while` and may not `continue`.
//
// What it declines, each with its reason: a null where Kotlin's types forbid it (a null literal, a reference field with no initialiser is `lateinit`), anonymous and local
// classes, inner classes that reach their outer instance, try-with-resources, synchronized, assert, a switch that falls through, an assignment used as a value, a `continue`
// in a for loop that has an update, arrays of objects made by size, generics of the program, lambdas with statements.
//
// Built and run by `translate conform` with kotlinc (toolchains/kotlin, CB_KOTLINC or the PATH); where it is missing the proof is the golden text (translate.kotlin_l2).
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::kotlin_l2 {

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

// The files of the program `units`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// The Kotlin compiler where it is installed (CB_KOTLINC, else kotlinc on the PATH), else nothing.
std::optional<std::filesystem::path> find_kotlinc();

}  // namespace cb::translate::backends::kotlin_l2
