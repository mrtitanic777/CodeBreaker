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

## 4.1 Native C++ with classes: where it stands and the route

### The path today (2026-11-29)

A native program reaches source in three steps, and the middle one throws the typed tree away:

1. **The engine** (`decompile/engine`, the forked decompiler core) decompiles each function. Asked for L2 (`CB_L2=1`, `RunOptions::l2`)
   it writes a typed L2 `MethodDecl` per function (`Name`, `Select(Unary*(Name this), f_8)`, `Call`, `Cast`, record types for the
   structures it recovered, `fnptr` for indirect calls). `Decompiler::raw` hands those on in `FunctionNotes::l2`.
2. **The lane** (`decompiler_lanes.cpp`) writes the C text of every function (the engine's printer, or the C back end from the L2) and
   keeps only the text: `l2::Made` holds each function as a `MethodDecl` whose body is `text`.
3. **Classes are a text rewrite.** For an x64 program `symbols/cpp_classes::x64` reads the run-time type information, and
   `decompile/cpp_text_x64` declares the classes as C++ text and rewrites the matching functions' *text* with regular expressions
   (the table-store scan for constructors, the signature parse, `param_1->f_8` to `this->f_8`). Nothing of the class model exists in L2.
   A 32-bit x86 program has no class reader at all, so it comes back as C.

Consequences: the class model cannot reach any other back end, every rewrite is a regex over the engine's printing, and the output is
decompiler C (`uint8 vf0(uint8 arg2)`, `func_0x0001400010c0()`) wrapped in class syntax.

### The route

`engine L2 per function` -> `decompile/cpp_l2` (class model as `ClassDecl`/`MethodDecl`/`FieldDecl` in a `Unit` with `lang "cpp"`;
`This`, `CtorCall`, `New`; vtable-pointer stores removed; strings and globals from the image) -> the C++17 back end's rule set for
`"cpp"` (`translate/backends/cpp17_tree/native.cpp`). The conventions a `"cpp"` unit follows are written in `native.hpp`. RTTI is read
for x64 and, new, for x86 (`cpp_classes::x86`); both produce one class model.

Optimised builds inline base constructors and destructors into the derived ones; those cannot be written as C++ constructors, and come
back as `ctor_<rva>` init methods. Behaviour is proved on `/Od` builds first.

Test programs with known source: `src/decompile/testdata/native_cpp/` (`zoo.cpp`, `errors.cpp`; `build.cmd` makes x64 and x86, `/O2` and `/Od`).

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
