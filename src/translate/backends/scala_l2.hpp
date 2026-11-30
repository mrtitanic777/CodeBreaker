// translate/backends/scala_l2.hpp -- the Scala 3 back end for class-shaped L2: a Java program, or any managed program a rule set has restated as one (rules/csharp_java,
// rules/python_java), written as Scala source for the JVM (docs/EMIT_ALL_LANGUAGES.md, part 4.5).
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                 // Unit nodes of Java-shaped L2
//     std::vector<scala_l2::File> out = scala_l2::files(units);         // one Name.scala for each top-level class; throws Decline
//
// Scala shares the JVM and its library with Java, so the library is used as it is (`System.out.println`, `java.util.ArrayList[java.lang.Long]()`, `s.length()`); what Scala
// says differently the emitter writes out:
//   * a class has one primary constructor: its parameters are the constructor's, its body statements follow the field declarations, `extends Base(args)` passes the super
//     arguments (a class with several constructors is declined); an interface is a `trait`; a statics holder is the `object` of the same name (`object Program { def main(...) }`), which also holds the nested classes (`Outer.Inner`); the constructor's parameters are named `_x` where they would meet a field `x`, and a parameter the body assigns comes in as `_x` and is copied into a `var x`;
//   * `x++` is `x += 1` (a char: `c = (c + 1).toChar`), a ternary is `if (c) a else b`, `new T(a)` is `new T(a)`, a cast is `x.toInt`, a number is converted to the type the Java
//     gave it where Scala would not (`x.toLong`), `==` on references is `eq`;
//   * Scala 3 has no do-while, break or continue: a do-while is `while ({ body; cond }) ()`, a loop with a `break` is wrapped in `boundary`, a loop with a `continue` has its body
//     in one (a loop with both is declined);
//   * a switch is `match` with no fall through, a for loop is a `while` that runs the update at the end of the body (so it may not `continue`).
//
// What it declines, each with its reason: anonymous and local classes, inner classes that reach their outer instance, try-with-resources, synchronized, assert, a switch that
// falls through, an assignment used as a value, a class with more than one constructor, generics of the program, lambdas with statements, labelled break and continue.
//
// Built and run by `translate conform` with scalac (toolchains/scala, CB_SCALAC or the PATH); where it is missing the proof is the golden text (translate.scala_l2).
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::scala_l2 {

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

// The Scala compiler where it is installed (CB_SCALAC, else scalac on the PATH), else nothing.
std::optional<std::filesystem::path> find_scalac();

}  // namespace cb::translate::backends::scala_l2
