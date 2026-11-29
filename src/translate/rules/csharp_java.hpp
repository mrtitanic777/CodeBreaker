// translate/rules/csharp_java.hpp -- the rule set csharp of the Java-shaped back ends (docs/EMIT_ALL_LANGUAGES.md, part 1): C# units restated as Java-shaped
// L2, which the Java back end (backends/java_l2) and the C back end (backends/c_java) write.
//
//     Arena arena;
//     csharp_java::Result r = csharp_java::lower(arena, units);       // copies: the units are not changed
//     // r.units: lang "java", every type and library member Java's; r.declined: what C# has that Java cannot carry faithfully, each with its reason
//
// What it carries over from C# (a managed language with the same object model, so most of the tree is kept as it is):
//   * types: string is java.lang.String, List<T> java.util.List<T> (made as an ArrayList), char a UTF-16 char, sbyte byte, the exceptions the .NET ones' Java
//     counterparts (every one unchecked: System.Exception is RuntimeException, as C# has no checked exceptions);
//   * members: a property is its getter and its setter (a method each, over a field for an auto-property), the access words (internal, virtual, override,
//     sealed, readonly, const) become Java's (package access, none, final, static final), the nested classes are static, `Main` is `main(String[])`;
//   * the library through a small table: Console.Write/WriteLine to System.out, string, StringBuilder, List<T>, Math and Char members;
//   * text: bool in a string is "True"/"False" as .NET writes it (Java writes true/false), `==` on strings is value equality (Objects.equals).
//
// What it cannot carry it declines, each with its reason (the caller refuses the program with the list): unsigned integers and structs (Java has none),
// checked arithmetic, a double or a float turned into text (the two runtimes print them differently), Dictionary (iteration order differs), delegates and
// lambdas, events, iterators, async, goto, pattern forms, operators and indexers a program defines, tuples, `decimal`, a library member the table lacks.
//
// Known departures (behaviour the translation does not reproduce, none met by the corpus): a string that is null in a concatenation is "" in C# and "null"
// in Java; a method that hides a base method without `override` overrides it in Java; static initialisation runs on first use in Java, before it in C#;
// the text of a library exception's message is the runtime's own.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "translate/ir.hpp"

namespace cb::translate::rules::csharp_java {

struct Result {
    std::vector<ir::Node*> units;       // in the arena given; Unit::lang "java"
    std::vector<std::string> declined;  // what could not be restated: "where: reason"; the units must not be written when this is not empty
};

// The C# units (Unit::lang "csharp") restated as Java-shaped L2. Units of any other language are passed through as they are.
Result lower(Arena& arena, std::span<ir::Node* const> units);

}  // namespace cb::translate::rules::csharp_java
