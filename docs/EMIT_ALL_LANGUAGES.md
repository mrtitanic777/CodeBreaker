# Emitting every typed language

The goal (Logan, 2026-11-29): CodeBreaker reconstructs any file into the language it was written in -- C, C++, Java, C#,
Pascal, whatever it was -- never "to C" by default. That needs every typed language to be emittable from L2, the one
typed tree every front end and every decompiler produces (docs/TRANSLATOR_DESIGN.md: "Back ends", "the language kit").

This is the plan and its scoreboard. Each part's details live in its own section below as it lands.

## The four parts

1. **One back end per language, fed from L2.** Every decompiler and every front end can then emit any of them. Today
   several back ends are wired to one source language (`c_java`, `go_java`, `rust_java` in src/translate/backends): they
   become L2 back ends whose source-language rules are a rule set chosen by `Unit.lang`, as the C++17 back end's are.
2. **One conformance suite.** L2 programs covering every construct (classes, interfaces, generics, exceptions,
   closures, unions, pointers, enums, records, integer widths and overflow, strings, arrays, switch, labelled breaks,
   varargs, operator overloading, properties ...). Every back end compiles and runs each one and must print what the
   reference prints; what a back end cannot express faithfully it refuses, with the reason, in the ledger. The suite's
   matrix (construct x back end: agrees / refused / wrong) is the scoreboard below.
3. **Detecting the original language of a native program.** Compiler and runtime fingerprints (MSVC C vs C++, GCC,
   Clang, Watcom, Borland/Delphi, VB5/6, Go, Rust, Swift, Objective-C, D, Fortran runtimes, .NET, JVM) give the source
   language; the language picks the back end, so a C++ program comes back as C++ and a Delphi one as Pascal.
4. **New back ends,** in the order CodeBreaker meets them:
   1. modern C++ with classes (from RTTI and vtables: what native C++ programs need)
   2. Pascal / Delphi
   3. VB.NET and VB6
   4. Objective-C and Swift
   5. Kotlin and Scala
   6. F#
   7. Fortran, Ada, D, Zig

## Rules

- No back end reads source text; no front end knows a target (TRANSLATOR_DESIGN.md "The rules every change follows").
- Behaviour, not text: a back end's output is judged by running it beside the reference.
- Honest gaps: a refusal names its reason; nothing is dropped silently.
- Each back end is idiomatic in its language and period (no one language's shape forced on another).

## Scoreboard

| Back end | From L2 for any source | Conformance (agree / refused / wrong) |
|---|---|---|
| C | | |
| C++03 | | |
| C++17 | | |
| C# | | |
| Java | | |
| Go | | |
| Rust | | |

(Filled in as the suite lands.)
