[Documentation](../README.md) / Design

# Languages

Which languages CodeBreaker reads and writes, how good each output back end is, and how a native program's own language is found.
[The translator](translator.md) says how the machinery is built.

The aim (decided 2026-11-29) is that CodeBreaker reconstructs a file in the language it was written in, never "to C" by default. That
needs every typed language to be writable from L2, the one typed tree every front end and the decompiler produce. Much of that is
done for **typed input**. It is mostly not yet done for **native programs**.

## At a glance

| Topic | State |
|---|---|
| Writing from typed input | 19 back ends; 18 have been run and compared with the original on some programs (VB6 never: no compiler here). Each writes only the part of its language it can prove, and for several that is a fifth or less of the corpus: see the [scoreboard](#scoreboard) |
| Native programs | Only C++ with classes comes back as its own language; every other language comes back as C, with its name detected |
| How it is measured | 73 conformance programs; each back end runs the 30 to 63 its source languages cover. `wrong` and `no-compile` must stay zero |
| Fewest programs agreeing | Pascal: 8 of 63, the rest refused (measured 2026-12-07, [scoreboard](#scoreboard)) |
| Language detection | Marks in a text file, about 7 ms a megabyte (measured 2026-11-29) |

**Jump to:** [Meanings of "supported"](#two-meanings-of-supported) · [In and out](#languages-in-languages-out) ·
[Part 1](#part-1-back-ends-for-managed-code-from-any-source) · [Part 2](#part-2-the-conformance-suite) ·
[Part 3](#part-3-detecting-the-language-of-a-native-program) · [Each language](#41-native-c-with-classes) ·
[Scoreboard](#scoreboard) · [What each lacks](#what-each-lacks)

## Two meanings of "supported"

The word covers two different things, and only the first is broadly true today.

| Question | Answer today |
|---|---|
| Can CodeBreaker **write** language X from typed input (a source file in C, C#, Java or Python, or a decompiled program as L2)? | Yes for 18 languages that have been run, each only for the part it can prove (VB6 is written but never run). The [scoreboard](#scoreboard) says how much |
| Does a **native program** (an `.exe` or `.dll` that was written in X) come back as X? | Only C++ (a program with classes, from Visual C++'s run-time type information) comes back as its own language, besides C |

For every other native language, the language is detected and named, and the program still comes back as C.

The first needs a back end and a rule set. The second needs that plus a decompiler path that recovers the language's own structure
from machine code (classes, strings, exceptions), which exists only for C++ so far.

For a Delphi program, a language detector says "Delphi", and a Pascal back end exists, but no path joins them. The detector's table
already has the line `backend | pascal | * | pascal`, which takes effect the day a native-to-Pascal path exists.

## Languages in, languages out

**In** (front ends registered in the translator):

| Language | Read with | Typical use |
|---|---|---|
| C, C++ | clang | `.c` and `.h` files are wired for `convert` (to C#, Java, Go and Rust) |
| Java | javac's tree | The Java lane; Java to C, C++03, C++17, C#, Go, Rust and the rest |
| C# | Roslyn | C# to C++17, C, Java, Go, Rust and the rest |
| Python | CodeBreaker's own parser | A typed subset, to C++17, C and Java |
| A native program | The decompiler | Comes back as C or C++, see [Part 3](#part-3-detecting-the-language-of-a-native-program) and 4.1 |

C++ goes through the same front end as C in the Java judge.

**Out**: C, C++03, C++17, C#, Java, Go, Rust, Object Pascal, VB.NET, Visual Basic 6, Objective-C, Swift, D, Fortran, Ada, Zig, F#,
Kotlin and Scala: 19 back ends in the registry. There is no Python back end.

Every back end writes the part of its language it can prove and refuses the rest with a reason. `codebreaker convert FILE --languages`
lists, for one file, the languages it can write and why each other one cannot.

## Part 1: back ends for managed code, from any source

The pattern is the C++17 back end's: one emitter, and a rule set for each source language, chosen by `Unit.lang`. For the
class-shaped managed languages two pieces were added: a **Java emitter for class-shaped L2** and a way to restate C# as the
Java-shaped L2 the Java-shaped back ends read. Together they let the C, Java, Go, Rust, Kotlin and Scala back ends take C# too.

| Piece | File | What it is |
|---|---|---|
| Java emitter | `backends/java_l2` | Java from class-shaped L2 |
| Rule set csharp | `rules/csharp_java` | C# units as Java-shaped L2 |
| Rule set c | `rules/c_csharp` | The clang front end's units as one static C# class |
| Rule set python | `rules/python_java` | A module's `run_*` functions as static Java methods |
| Rule set java | `rules/java_csharp` | Java's library and types in C# terms |

- **Java emitter writes:** classes, interfaces, enums, records, generics, lambdas, method references, anonymous, local and inner
  classes, try-with-resources, labelled jumps, both kinds of switch, `instanceof` patterns.
- **Java emitter refuses:** unsigned and C types, pointers, `goto`, `yield`, catch filters and fault blocks.
- **Rule set csharp:** properties to getters and setters, access words, `Main` to `main`, the `string`, `StringBuilder`, `List<T>`,
  `Math` and `Char` members to Java's, `==` on strings as `Objects.equals`, exceptions unchecked.
- **Rule set python:** `//` and `%` go through `floorDiv` and `floorMod`.

### C#

The one C# back end (ILSpy's syntax builder over L2) writes C# from C#, Java, C and the .NET decompiler.

- **From C, without pointers:** C's integer types are C#'s, so wrapping and unsigned arithmetic carry over. `printf` with a literal
  format, `putchar` and `puts` become `Console.Write`.
- **From C, with pointers:** it writes `unsafe` code: `T*`, `stackalloc`, pointer arithmetic, `NativeMemory` for `malloc` and `free`,
  and `Marshal` for strings.
- **From Java:** it keeps Java's wrapping `MIN_VALUE / -1` (through `JLib.Div` and `JLib.Rem`).

### C and Java

- **C back end** (`backends/c_java`): takes Java directly, and C# and Python through the rule sets.
- **Java back end** (`backends/java`): takes C and C++ and, through `java_l2`, C# and Python. C and C++ use the idiomatic tier through
  disciplined pointers, and an emulated memory otherwise ([the translator](translator.md#c-and-c-as-java)).

### Go and Rust

One emitter each (`go_emit`, `rust_emit`) and a rule set per source: Java (`go_java`, `rust_java`), C (`go_c`, `rust_c`) and C#
(restated as Java-shaped L2).

- **Go, from C:** each group of pointers gets one form (`*T`, or a slice `[]T` where it is indexed or stepped).
- **Go refuses, from C:** unions, bit-fields, pointer casts, pointers to pointers, `long double`, varargs.
- **Rust, from C:** the faithful tier. Every function is `unsafe fn` over raw pointers, so unions, casts and pointer subtraction are
  written.
- **Rust output compiles** under `-D warnings`, apart from lints a C translation trips by nature (allowed at the top).
- **Rust also writes:** memory freed by its own collector, varargs, records, switch fall-through and boxed `==`.
- **Both refuse, from Java:** lambdas, generics, anonymous and inner classes, enum constants with bodies and `Array.clone()`. Go
  also refuses records and labelled blocks.

### Refused for managed sources

Each refusal has its reason in the judge's detail.

- **Refused:** unsigned integers (Java has none), structs and enums as value types, `Dictionary` and `HashSet` (iteration order is
  not Java's), a double in text (.NET and Java print it differently), `checked` arithmetic, delegates, indexers and operators a program
  defines, `using`, `Equals` and `CompareTo` overrides.
- **Also refused:** a method that hides a base method without `override` (Java would override it), and any library member the table
  lacks.
- **Known departures:** a null string in a concatenation is empty in C# and `null` in Java; static initialisation runs on first use
  in Java.

### C++17

From Java, C# and Python, see [the translator](translator.md#java-to-c03-and-c17). Python's rule set stays inside the front end's
proved range.

## Part 2: the conformance suite

Every back end is measured by the same programs. `subsystems/Verify/src/translate/conform*.cpp` runs them; the corpus is `subsystems/Language/tests/testdata/conform`.

```powershell
codebreaker translate conform                         # every program through every back end: a matrix and totals
codebreaker translate conform --backend go --construct generics --details
codebreaker translate conform --report conform.md     # the matrix, totals and every reason, as Markdown
codebreaker translate conform --list                  # the programs
codebreaker translate conform --verbose --refresh     # each result as it comes in; ignore the cache
```

Other options are `--lang`, `--jobs N` (at most 8), `--keep`, `--work DIR`, `--corpus DIR` and `--freeze`.

### Verdicts

One per program and back end.

| Verdict | Meaning |
|---|---|
| `agrees` | It printed what the reference printed and exited 0 |
| `refused` | The back end (or the front end, for a node it does not read) declined and said why |
| `wrong` | It ran and printed something else: a miscompile |
| `no-compile` | It wrote the program and the target's compiler rejected it |
| `not-wired` | No rule set or adapter for that source language (not a failure of the program) |
| `skipped` | A toolchain is missing |

The exit code is 1 when any result is `wrong` or `no-compile`. Results are cached in the state folder, keyed on the L2, the
reference, the program's own build, the runtime folders and the back end, so a second run takes a fraction of a second.

### How it works

Each corpus program is frozen L2 (`<lang>/<Name>.l2.json`, a list of units whose `lang` is the source language) next to its source
and the output the original printed (`<Name>.expected.txt`). The runner:

1. Reads the L2 and asks the registry which back ends write a language.
2. Finds the adapter for the pair in `conform_adapters.cpp` (write, build with the target's own toolchain, run).
3. Compares the output with the reference and the exit code with 0.

A program the front end could not read whole is refused for every back end, with that said.

The corpus holds 73 programs: 30 Java, 20 C#, 13 C and 10 Python, one construct each. The constructs include inheritance, virtual
dispatch, interfaces, generics, exceptions, closures, pointers, unions, enums, records, integer widths and overflow, strings, arrays,
switch fall-through, labelled loops, `goto`, varargs, operator overloading, properties, globals, lambdas and more.

### What the tests pin

`translate.conform.*` checks the corpus's shape, that every frozen program is L2 of its language, that each fixed miscompile stays
agreeing, and that Pascal, Kotlin, Scala and the others report rows (`wrong` and `no-compile` must stay zero). The tests do not pin a
total of agreeing programs; the scoreboard below is a measurement.

### Add a construct

1. Write the program in a language with a front end: one file, with a `main` that prints. For Python, write zero-argument `run_*`
   functions that each return one JSON value.
2. Put it in `testdata/conform/<lang>/`.
3. Add a line to `index.json` (`construct`, `title`, `lang`, `name`, `main`; the id `construct.lang` is unique).
4. Run `codebreaker translate conform --freeze --construct NAME`.
5. Check in the frozen L2 and output, and run the suite.

To add a back end, see [adding a language](translator.md#adding-a-language).

## Part 3: detecting the language of a native program

`formats/language` (`language::detect(file)`) says what a binary was written in, from the marks the compiler and its runtime leave.
It gives a confidence per language and the marks each rests on. Where the file names its functions, it also gives the functions by
language (`parts`).

- **Marks are text.** They are in `config/knowledge/language/signatures.txt`, built into the program. A language is added with lines,
  not code.
- **It runs on every file `describe` meets:** one container read (PE, NE, ELF, Mach-O, class file, XEX, XBE, COFF, archives) and one
  multi-pattern scan.
- **Speed:** about 7 ms a megabyte (measured 2026-11-29). A file beyond 48 MB is scanned at its head and its tail.

### What tells which

- **MSVC C against C++.** The PE Rich header counts the objects each front end made, so a C++ program with C files shows both.
- **More marks for C++:** the C++ runtime DLL, `__CxxFrameHandler`, run-time type information names, `@@` mangling.
- **clang-cl and MinGW** leave no Rich header. They leave libstdc++ or libc++, `__cxa_*`, Itanium names and the `GCC:` note.
- **Borland and Delphi:** sections, the TObject type information, the Delphi RTL registry key. Free Pascal, Visual Basic 5 and 6
  (`msvbvm*`) and Watcom have their own marks.
- **Go and Rust:** Go's build-info and function-table headers; Rust's `/rustc/` paths, panic text and name schemes.
- **Others:** Swift and Objective-C sections, D, Fortran runtimes, Ada, Nim, Zig, bundled Python.
- **Managed languages:** the .NET languages by what their assemblies carry (`FSharp.Core`, `Microsoft.VisualBasic`), and the JVM
  languages by the class file (Kotlin, Scala, Groovy, Clojure by their annotations). Xbox and Xbox 360 titles are recognised too.

### Where it shows

`describe` (`language`), `triage` (the candidates with evidence, the functions by language), and `convert`'s `Language:` line. That
line follows the back end. A language whose back end exists for native programs says the program comes back as that. Any other says
plainly that the back end "is not wired yet" and the program comes back as C.

### How well it works

- **Measured 2026-11-29** on binaries built here (MSVC 2017 and 2026, clang-cl, MinGW, rustc, javac, the .NET compilers) and on
  installed software: every C, C++, Go, Rust, Delphi, C++Builder and .NET program read as what it is. C++ with C files showed both.
- **Gap:** a stripped, unmarked file is "not established" (clang-built PuTTY, small Windows 95 DLLs).
- **Gap:** no VB6, Watcom, Borland C++, Swift, Objective-C, D, Fortran, Kotlin or Scala binary was at hand, so those rules are proved
  on made-up files only.
- **Gaps:** a jar is not opened, and newer Rich product ids are not mapped.

> [!NOTE]
> A verdict is a judgement from marks, not a proof: a C++ program written in C's style reads as C.

The "Checked with" lines below name toolchains kept under `toolchains/`, which is not in the repository (see
[not in the repository](../development/not-in-repo.md)); the versions were not re-checked for this page.

## 4.1 Native C++ with classes

A C++ program found by `convert` comes back as C++ source with its classes. It goes through the decompiler's L2 and the C++17 back
end's `"cpp"` rule set. [C++ output](../guides/cpp-output.md) says how to use it, how it is checked and what is open.

- **Writes:** classes from Visual C++'s run-time type information (x64 and x86), `try` and `catch` from the exception tables, and
  `std::string` and `std::vector` named by signature.

## 4.2 Pascal and Delphi

`backends/pascal_l2` writes class-shaped L2 as Delphi-mode Object Pascal.

- **Output:** one unit (`Prog.pas`: forward declarations, enumerations, records, interfaces, classes, then the bodies, static
  initialisers in `initialization`) and a program (`Main.lpr`).
- **Rule sets:** Java (`System.out`, `String`, `Math.abs`, exceptions), C# (`Console`, properties, unsigned integers, structs as
  records) and C (through `rules/c_csharp` first).
- **Writes:** classes with virtual, override and abstract; interfaces (`{$INTERFACES CORBA}`: plain objects, no reference counting);
  constructors, static members, simple enumerations, records, properties.
- **Also writes:** dynamic and fixed arrays, strings, nested `try/except/finally`, `case`, loops, and integer arithmetic that wraps as
  the source's does.
- **Refuses:** generics, lambdas and delegates, floating point in text, signed `>>`, a `for` whose body continues, labelled jumps,
  `goto`, a switch on strings or one that falls through, multi-dimensional arrays.
- **Also refuses:** varargs, operators and indexers a program defines, enums with data, records, pattern variables, interface default
  and static methods, and text that is not ASCII. Each has its reason.
- **Checked with:** Free Pascal 3.2.2 (`fpc`, `CB_FPC` or `toolchains/fpc`), built and run.

## 4.3 VB.NET and VB6

### VB.NET

`backends/vbnet_l2`. VB.NET runs on the .NET a C# program does, so the emitter keeps a C# program's library as it is and writes out
what the languages do differently.

- **Writes:** `\` for integer division, `Mod`, `AndAlso` and `OrElse`, `Is`, `If(c, a, b)`, `Select Case`, `For Each`, `Implements`,
  `Shadows`, `Overrides`, `ParamArray`, `ByRef`, properties, structures, enumerations, delegates, lambdas, generics with constraints,
  `Try/Catch When/Finally`, `GoTo`.
- **Arithmetic:** VB's arithmetic on a `Byte` stays a `Byte`, a float cast truncates (`CInt` rounds), constants are folded here (VB
  rejects the overflow of one) and arithmetic is unchecked.
- **Rule sets:** C#, Java and C.
- **Refuses:** operators and indexers a program defines, `init` accessors, records, events, iterators, async, checked arithmetic,
  pattern variables, falling-through switches.
- **Also refuses:** labelled jumps, Java's library outside the table, interface default and static methods, method references, and a
  double in text.
- **Checked with:** the SDK's own `vbc.dll` builds the output, with a response file and no project. It is **proved by running**.

### VB6

`backends/vb6_l2`. VB6 has no inheritance, constructors with arguments, generics, lambdas, `try`, operator overloading, unsigned or
64-bit integers, shifts or `continue`. What survives is the procedural core and plain value types.

- **Writes:** the static members of one class as a module (`Module1.bas`), structs as `Type`, the basic types, arrays, `If`, `Select`
  and `Do`, `Exit`, `GoTo`.
- **Also writes:** a console writer over the Win32 API (`CbRt.bas`) and a project file (`Program.vbp`).
- **Operators:** `&&` and `||` are written only where the right side has no effect, and `?:` only where both branches have none.
- **Checked with:** nothing yet. It is **not proved by running**: there is no VB6 compiler on this machine, and the suite reports
  `skipped` until `VB6.EXE` is found (`CB_VB6`, or Visual Studio 6's `VB98` folder; the compiler is commercial and no longer sold).
- **Held by tests:** the golden text and the refusal reasons, by the `translate.vb6_l2` tests.

> [!WARNING]
> The project file's overflow switch (`OverflowCheck=-1`) was written from memory of the `.vbp` format. It is the first thing to
> check against a real VB6.

## 4.4 Objective-C and Swift

Both write interfaces (`protocol`), default methods in each class that does not supply its own, Java enums and records.

### Objective-C

`backends/objc_l2`. Objective-C is C with classes, so the emitter keeps C's own statements and operators and writes what
Objective-C adds.

- **Writes:** `@interface` and `@implementation`, `-` and `+` methods with selectors, `[recv sel:a arg1:b]`, `[[Foo alloc] initWith...]`, C structs for structs, `[super ...]`, and `main` calling the entry.
- **Text and arrays:** text is `printf`; a string is a `const char *`. Arrays of the primitive types are a length and elements in one
  allocation.
- **Refuses:** exceptions, multi-dimensional arrays and arrays of arrays, generics, labelled loops and library members outside the
  table. Lambdas and method references too (it would need the BlocksRuntime library), and a C# method that hides its base's (`new`).
- **Also refuses:** some string work, because a string is a `const char *`.
- **Checked with:** the project's clang and GNUstep's libobjc2, against a stand-in for `<Foundation/Foundation.h>` that gives the
  root class `NSObject`. Where libobjc2 is absent the adapters only type-check and report `skipped`.

### Swift

`backends/swift_l2`. Swift is stricter than its sources, so the emitter writes out what they leave implicit.

- **Writes:** wrapping operators (`&+`), explicit conversions, a default for every stored property, `override`, `inout`, `Foo!` so
  `nil` has a place, `mutating` where a struct's method changes it, and a `var` copy of a struct parameter the body changes.
- **Arrays** are a reference box (`CBArray<T>`). Lambdas and method references are written as closures.
- **Refuses:** exceptions, multi-dimensional arrays and arrays of arrays, generics, labelled loops and library members outside the
  table. It also declines a `for` that continues and a switch that falls through.
- **Checked with:** Swift for Windows 6.4.3 (`toolchains/swift`) under Visual Studio's linker.

## 4.5 Kotlin and Scala

Both take Java, and C# through `rules/csharp_java` where it restates as Java. They write for the JVM and share Java's library.

- **Both write:** enums, anonymous classes (Java), records, lambdas and method references (as the SAM constructor in Kotlin and a
  function in Scala), default and static interface methods, and generics without bounds.
- **Both refuse:** C# programs that use `System.Func`, records, enums or `typeof`: the rule set has no Java word for them.

### Kotlin

`backends/kotlin_l2`.

- **Writes:** a class is `open`, constructors are secondary constructors, statics live in a `companion object`, `new T(a)` is `T(a)`,
  `==` on references is `===`, the bit operators are `shl`, `shr`, `and` and the rest.
- **Loops and numbers:** a counted `for` is `for (i in a until b)` and any other a `while`. No number is converted by Kotlin itself.
- **Refuses:** a null where Kotlin's types forbid it, anonymous and local classes, inner classes that reach their outer instance,
  try-with-resources, `synchronized`, a switch that falls through.
- **Also refuses:** an assignment used as a value, a bound on a type parameter, a lambda for an interface with a super interface,
  `String.split`.
- **Checked with:** kotlinc 2.4.21, built and run.

### Scala

`backends/scala_l2`. Scala 3, one `Name.scala` for each top-level class.

- **Writes:** one primary constructor per class, interfaces as `trait`, statics and nested classes in the companion `object`, a switch
  as `match`. A loop with a `break` or `continue` is wrapped in `scala.util.boundary`.
- **Refuses:** anonymous and inner classes, try-with-resources, `synchronized`, a switch that falls through, several constructors.
- **Also refuses:** generics with bounds, lambdas with statements, labelled break and continue, a class named like a Scala type.
- **Checked with:** Scala 3.10.1, built and run.

## 4.6 F#

`backends/fsharp_l2` writes C# (and C through `rules/c_csharp`) as one `Program.fs`. F# runs on the .NET the C# does, so the library
is written as it is. The emitter writes out what F# does differently.

- **Writes:** a `namespace rec`, classes with explicit constructors and `val mutable` fields, statics in a companion type,
  `[<AllowNullLiteral>]` so null means what it does in C#, interface members through `interface I with`.
- **Statements:** imperative statements (`let mutable`, `<-`, `while`, `match`, `try ... with`). Jumps F# has no statement for
  (`return` that is not last, `break`, `continue`) are carried by flags. Every number is converted explicitly.
- **Also writes:** structs, records, enums, lambdas (a block lambda of one statement) and generics without bounds.
- **Refuses:** events, operators, indexers, iterators and async, `using`, `goto`, a switch section that falls through, checked
  arithmetic.
- **Also refuses:** pattern variables, an increment used as a value, `ref` and `out`, a captured local the program assigns, and a
  bound on a type parameter. F# cannot define a default interface method.
- **Refuses, for C:** unions, function pointers, varargs and printf conversions with a width, precision or floating-point conversion.
- **Checked with:** the SDK's own F# compiler (`fsc.dll`; no project, no restore), built and run.
- **Native programs:** a .NET assembly the detector finds names `fsharp`; native paths are not wired.

## 4.7 D, Fortran, Ada and Zig

### D

`backends/d_l2` is the closest of the four to Java and C#.

- **Writes:** classes with single inheritance, interfaces, `override`, `try`, `switch` with `case a, b:`, `~` for concatenation,
  `writeln`, `cast(T)`, arrays as `T[]`.
- **Also writes:** structs, enums, records, characters, string methods, and floating-point text that reproduces Java's
  `Double.toString` and C#'s `ToString()`. An interface's default method is a copy of the body in each implementing class.
- **Methods:** a C# method is `final` unless it is virtual, abstract or override.
- **Refuses:** generics and the exceptions the language itself raises (array index, division by zero).
- **Checked with:** LDC (`toolchains/ldc`), built and run.

### Fortran, Ada and Zig

`backends/proc_l2`: one emitter with a dialect each. They write the static part first.

- **Writes:** a module of functions and variables, integers, booleans, `if`, `while`, `for`, `switch`, calls and recursion, text
  through print.
- **Also write:** one-dimensional arrays of the integer and boolean types, strings, floating point (with helpers that lay out text as
  Java does), enums, records, interfaces and default methods. Zig and Ada also write C# structs.
- **Refuse, each with its reason:** exceptions, generics, lambdas and closures, `null`, overloads that share an arity.
- **Also refuse:** multi-dimensional arrays, unsigned integers (Fortran, Ada), a narrowing conversion (Fortran, Ada) and library
  members outside a small table.
- **Checked with:** gfortran 15 and GNAT 15 (MSYS2 under `toolchains/msys2`), and Zig 0.17 (`toolchains/zig`), built and run.

**How classes are written.** All three dialects follow one design:

1. Every hierarchy is one record type holding the fields of all its classes plus a tag.
2. An object is a pointer to it.
3. A constructor is an `<Class>_init<n>` procedure, and `<Class>_new<n>` allocates.
4. An instance method call goes to the one reachable implementation, or through a generated dispatch over the tag.

**Details that cost time to find:**

- D starts floating-point fields at NaN, and Zig's comptime arithmetic does not wrap.
- gfortran needs `-fwrapv` and GNAT `-gnatp -fwrapv`. Swift parameters are constants.
- Java and C# define `MIN / -1` and shift counts modulo the width where hardware, D and Zig do not.
- A constant expression that wraps (`Integer.MIN_VALUE - 1`) is refused in Fortran, because gfortran folds it in a wider type.

## Scoreboard

A full run of `codebreaker translate conform` on the 73-program corpus, measured 2026-12-07 (d8a22136b). "Wired from" is the source languages whose programs the back end takes in the suite. A program a
back end is not wired for is not a failure. Counts are programs.

| Back end | Wired from | Programs | Agree | Refused | Wrong | Do not compile |
|---|---|---:|---:|---:|---:|---:|
| C | Java, C# | 50 | 33 | 17 | 0 | 0 |
| C++03 | Java | 30 | 30 | 0 | 0 | 0 |
| C++17 | Java, C#, Python | 60 | 57 | 3 | 0 | 0 |
| C# | Java, C# | 50 | 48 | 2 | 0 | 0 |
| Java | C, C# | 33 | 15 | 18 | 0 | 0 |
| Go | Java, C, C# | 63 | 26 | 37 | 0 | 0 |
| Rust | Java, C, C# | 63 | 30 | 33 | 0 | 0 |
| Pascal | Java, C#, C | 63 | 8 | 55 | 0 | 0 |
| VB.NET | Java, C#, C | 63 | 14 | 49 | 0 | 0 |
| VB6 | C#, C | 33 | skipped: no VB6 compiler here | — | — | — |
| F# | C#, C | 33 | 10 | 23 | 0 | 0 |
| Kotlin | Java, C# | 50 | 24 | 26 | 0 | 0 |
| Scala | Java, C# | 50 | 26 | 24 | 0 | 0 |
| Objective-C | Java, C#, C | 63 | 17 | 46 | 0 | 0 |
| Swift | Java, C#, C | 63 | 22 | 41 | 0 | 0 |
| D | Java, C#, C | 63 | 28 | 35 | 0 | 0 |
| Fortran | Java, C#, C | 63 | 13 | 50 | 0 | 0 |
| Ada | Java, C#, C | 63 | 15 | 48 | 0 | 0 |
| Zig | Java, C#, C | 63 | 17 | 46 | 0 | 0 |

The programs column is the sum of the four counts.

A `wrong` or a program that does not compile is a defect to fix, not a gap. At the 2026-12-07 run there were none: every back end
agreed or refused with its reason.

- **C++03** is the Xbox 360 lane's writer, run on the Java lane's own converter with the program's frozen L2. On 2026-11-29 it had 6
  wrong and 16 that did not compile; on 2026-12-08 all 30 agree. Its runtime does what Java does (`Arrays`, `String.join`,
  `clone()`, `s += number`, `MIN_VALUE / -1`, shift counts, static initialisers before `main`, an exception's message and cause), and
  it writes every Java form the corpus has in C++03: a lambda or method reference is a local class deriving from the functional
  interface; generics are erased as Java erases them (a `Comparable` or `Number` bound is a `JObject`, which compares and unboxes);
  a record has its fields, canonical or compact constructor, accessors, `equals`, `hashCode` and `toString`; an inner class holds its
  enclosing object in `cbj_outer`; an anonymous class or a capture-free local class is a class of its own; an interface's default
  and static methods, and an enum's fields, constructors and constant bodies, are written as Java has them. The C++17 back end
  agrees on the same 30 Java programs.
- **Swift** printed nothing on 2026-12-07 until its programs linked the standard library in: the restored toolchain lacks the
  runtime's DLLs.
- **C++17** (`System.Object`) and **VB.NET** (two loops declaring the same name) had the last programs that did not compile.

### Fixed because the suite found it

These stay fixed (`translate.conform.the_fixed_miscompiles_agree`):

- A `[Flags]` enum printing `3` for `Read, Write` (C# to C#).
- `checked { j++; }` not throwing (C# to C++17).
- A static constructor that ran before `Main` (it runs on first use now).
- String, floor-division and slice bugs in Python to C++17.

## What each lacks

- **Output side.** Most back ends refuse generics, lambdas, exceptions the language raises, or multi-dimensional arrays. The reasons
  per pair come from `translate conform --details`.
- **Output side, by language.** Pascal, Fortran, Ada, Zig, Swift and Objective-C write the classes-and-arrays part. Go and Rust
  refuse a third to a half of their programs, mostly lambdas and generics.
- **Input side.** Python is a typed subset. C# refuses tuples, local functions, events, `decimal` and a few patterns.
- **C input.** C is read as C programs with a `main`; a library module has no `main` ("no main function") and the Java back end
  refuses it.
- **Native programs.** Only C++ with classes comes back as its own language. Any other native language comes back as C, with the
  detector's name of it.
- **Segmented code.** The decompiler's L2 of 16-bit and segmented code is refused by the Java and C# back ends for its far pointers.
- **Decompiled libraries.** A decompiled library carries few of its functions into C#. In lz32's 91 functions (measured 2026-11-29), 5
  are carried as C#, the scalar ones. The rest call out of the module, call through a function pointer, use a pointer or jump.
- **Python to Java and C** covers `run_*` functions on integers, text and lists. Floats, `dict`, `set`, tuples, generators, classes
  and closures are refused.
- **Toolchains.** Pascal, Swift, D, Zig, Kotlin, Scala, Fortran, Ada and Objective-C need the toolchains kept under `toolchains/`,
  which is not in the repository; see [not in the repository](../development/not-in-repo.md). VB6 needs a licensed Visual Basic 6.

The full record, as of 3.0.0: [EMIT_ALL_LANGUAGES.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/EMIT_ALL_LANGUAGES.md).
