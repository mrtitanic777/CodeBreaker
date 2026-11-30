// translate/backends/java_l2.hpp -- the Java back end for class-shaped L2: a Java program (or any managed program a rule set has restated as one)
// written as Java source (docs/EMIT_ALL_LANGUAGES.md, part 1).
//
// backends/java is the C and C++ source's rules (emulated memory, C's arithmetic); this is the other half of "one back end per language": the emitter
// that writes Java's own forms -- classes, interfaces, enums, records, generics, lambdas, method references, anonymous and local classes, try-with-resources,
// labelled jumps -- from the typed tree. What reaches it is Java-shaped: the units of the Java front end as they are, or the units of another managed
// language after its rule set (translate/rules/csharp_java) restated its types and library as Java's. It reads no text and knows no source language.
//
// The files mirror the program's: a top-level class Foo in package a.b is a/b/Foo.java. Types are written with their qualified names (java.lang's without),
// so the files need no imports of their own beyond the unit's.
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                 // Unit nodes
//     std::vector<java_l2::File> out = java_l2::files(units);           // throws Decline for what Java cannot carry
//
// What it cannot write is a `Decline` with the reason (a goto, a region, an unsigned or C type, a pointer, an await ...); nothing is dropped silently.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::java_l2 {

namespace ir = cb::translate::ir;

// The program is one this back end does not write; the reason says why.
class Decline : public Error {
public:
    explicit Decline(const std::string& why) : Error(why) {}
    CB_ERROR_BOILERPLATE(Decline)
};

// One file of the program: its path under the program's folder (with `/`) and its text.
struct File {
    std::string path;
    std::string text;
};

// The files of the program `units` (Unit nodes), one for each top-level type. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// A type as Java writes it (`int`, `java.util.List<String>`, `int[]`). Throws Decline for one Java has no word for.
std::string type_text(const ir::TypeP& type);

}  // namespace cb::translate::backends::java_l2
