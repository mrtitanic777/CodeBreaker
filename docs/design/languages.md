[Documentation](../README.md) / Design

# Languages

Which languages CodeBreaker reads and writes, how well, and how a native program's own language is found.
[The translator](translator.md) says how the machinery is built.

The aim is that CodeBreaker reconstructs a file in the language it was written in, never "to C" by default. That needs every typed
language to be writable from L2, the one tree every front end and the decompiler produce. Much of that is done for **typed input**
and mostly not yet for **native programs**.

## At a glance

| Topic | State |
|---|---|
| Writing from typed input | 19 back ends; 18 have been run and compared with the original (VB6 never: no compiler here). Each writes only what it can prove, for several a fifth or less of the corpus: see the [scoreboard](#scoreboard) |
| One file with `convert --to` | 18 pairs from C, Java, C# and Python |
| Native programs | Only C++ with classes comes back as its own language; every other language comes back as C, with its name detected |
| How it is measured | 73 conformance programs; `wrong` and `no-compile` must stay zero |
| Fewest programs agreeing | Pascal: 8 of 63, the rest refused (2026-12-07) |

**Jump to:** [Meanings of "supported"](#two-meanings-of-supported) · [In and out](#languages-in-languages-out) ·
[Part 1](#part-1-back-ends-for-managed-code-from-any-source) · [Part 2](#part-2-the-conformance-suite) ·
[Part 3](#part-3-detecting-the-language-of-a-native-program) · [Each language](#41-native-c-with-classes) ·
[Scoreboard](#scoreboard) · [What each lacks](#what-each-lacks)

## Two meanings of "supported"

| Question | Answer today |
|---|---|
| Can CodeBreaker **write** language X from typed input (C, C#, Java or Python source, or L2)? | Yes for 18 languages that have been run, each only for the part it can prove |
| Does a **native program** (`.exe` or `.dll`) written in X come back as X? | Only C++ (a program with classes) comes back as its own language, besides C |

The second needs a back end, a rule set and a decompiler path that recovers the language's own structure from machine code (classes,
strings, exceptions), which exists only for C++. A Delphi program is detected as Delphi and a Pascal back end exists, but no path
joins them; the detector's line `backend | pascal | * | pascal` takes effect the day one does.

## Languages in, languages out

**In** (front ends):

| Language | Read with |
|---|---|
| C (`.c`, `.h`) | clang. C++ goes through the same front end in the Java judge |
| Java | javac's tree |
| C# | Roslyn |
| Python | CodeBreaker's own parser; a typed subset |
| A native program | The decompiler; comes back as C or C++ ([Part 3](#part-3-detecting-the-language-of-a-native-program), [4.1](#41-native-c-with-classes)) |

**Out** (19 back ends): C, C++03, C++17, C#, Java, Go, Rust, Object Pascal, VB.NET, Visual Basic 6, Objective-C, Swift, D, Fortran,
Ada, Zig, F#, Kotlin and Scala. There is no Python back end. Every back end refuses what it cannot prove, with a reason.

### One file

`codebreaker convert FILE --languages` lists, for one file, the languages it can write and why each other one cannot.
`convert FILE --to LANG` translates and keeps the result only if it agrees when run. Checked 2026-12-24:

| From | To |
|---|---|
| C | C#, Java, Go, Rust |
| Java | C, C++17, C#, Go, Rust |
| C# | C, C++17, C#, Java, Go, Rust |
| Python | C, C++17, Java |

## Part 1: back ends for managed code, from any source

The pattern is the C++17 back end's: one emitter and a rule set per source language, chosen by `Unit.lang`. For the class-shaped
managed languages there is also a Java emitter for class-shaped L2 (`backends/java_l2`) and a restatement of C# as Java-shaped L2
(`rules/csharp_java`), which together let the C, Java, Go, Rust, Kotlin and Scala back ends take C#.

- **Java emitter writes:** classes, interfaces, enums, records, generics, lambdas, method references, anonymous, local and inner
  classes, try-with-resources, labelled jumps, both kinds of switch, `instanceof` patterns.
- **Java emitter refuses:** unsigned and C types, pointers, `goto`, `yield`, catch filters and fault blocks.
- **Rule set csharp** turns properties into getters and setters, `Main` into `main`, the `string`, `StringBuilder`, `List<T>`, `Math`
  and `Char` members into Java's, `==` on strings into `Objects.equals`, and makes exceptions unchecked.
- **Rule set python** covers a module's `run_*` functions; `//` and `%` go through `floorDiv` and `floorMod`.

### C#

The one C# back end (ILSpy's syntax builder over L2) writes C# from C#, Java, C and the .NET decompiler.

- **From C:** C's integer types are C#'s, so wrapping and unsigned arithmetic carry over. `printf` with a literal format, `putchar`
  and `puts` become `Console.Write`. With pointers it writes `unsafe` code (`T*`, `stackalloc`, pointer arithmetic, `NativeMemory`
  for `malloc` and `free`, `Marshal` for strings).
- **From Java:** Java's wrapping `MIN_VALUE / -1` is kept (through `JLib.Div` and `JLib.Rem`).

### C and Java

- **C back end** (`backends/c_java`): takes Java directly, and C# and Python through the rule sets.
- **Java back end** (`backends/java`): takes C and C++, and through `java_l2` C# and Python. C and C++ use the idiomatic tier where
  pointers are disciplined and an emulated memory otherwise ([how](translator.md#c-and-c-as-java)).
- **Not yet written, C and C++ to Java:** bit-fields, files (`fopen`), `setjmp`, RAII with destructors, the C++ standard library,
  multiple inheritance, lambdas, exceptions in the emulated-memory tier, and a C++ program that needs that tier.

### Go and Rust

One emitter each (`go_emit`, `rust_emit`) and rule sets for Java, C and C# (restated as Java-shaped L2).

- **Go, from C:** each group of pointers gets one form (`*T`, or a slice `[]T` where indexed or stepped). Refused: unions,
  bit-fields, pointer casts, pointers to pointers, `long double`, varargs.
- **Rust, from C:** every function is `unsafe fn` over raw pointers, so unions, casts and pointer subtraction are written. The output
  compiles under `-D warnings`, apart from lints a C translation trips by nature (allowed at the top).
- **Rust also writes:** memory freed by its own collector, varargs, records, switch fall-through and boxed `==`.
- **Both refuse, from Java:** lambdas, generics, anonymous and inner classes, enum constants with bodies and `Array.clone()`. Go also
  refuses records and labelled blocks.

### Refused for managed sources

- Unsigned integers (Java has none), structs and enums as value types, `Dictionary` and `HashSet` (iteration order is not Java's), a
  double in text (.NET and Java print it differently), `checked` arithmetic, delegates, a program's own indexers and operators,
  `using`, `Equals` and `CompareTo` overrides.
- A method that hides a base method without `override` (Java would override it), and any library member the table lacks.
- **Known departures:** a null string in a concatenation is empty in C# and `null` in Java; static initialisation runs on first use in
  Java.

### C++17

From Java, C# and Python. The shapes are in [the translator](translator.md#java-to-c03-and-c17). Python stays inside the front end's
proved range.

**C# declines** (never guessed; the front end's own are in `subsystems/Language.CSharp/src/frontends/csharp/lower.cpp`):

- A library type or member the runtime lacks, events, tuples, local functions, `decimal`, deconstruction, positional patterns.
- A switch expression with no `_` arm, `goto case` between sections, interpolation with alignment or a format.
- Lifted `++` and `--`, three-valued `bool?` operators, `dynamic`, `unsafe` code, arrays of three or more dimensions, static fields
  of a generic class.

**C# departures** (none met by the corpus):

- A virtual call in a constructor reaches the base's method, and field initialisers run after the base constructor.
- A cycle of references is never freed, and dereferencing a null reference is undefined.
- `string` comparison and `ToUpper` are ordinal, and argument evaluation order is C++'s.

## Part 2: the conformance suite

Every back end is measured by the same programs. The runner is `subsystems/Verify/src/translate/conform*.cpp`; the corpus is
`subsystems/Language/tests/testdata/conform`.

```powershell
codebreaker translate conform                         # every program through every back end: a matrix and totals
codebreaker translate conform --backend go --construct generics --details
codebreaker translate conform --report conform.md     # the matrix, totals and every reason, as Markdown
codebreaker translate conform --list                  # the programs
codebreaker translate conform --verbose --refresh     # each result as it comes in; ignore the cache
```

Also `--lang`, `--jobs N` (at most 8), `--keep`, `--work DIR` (default `work/conform-run`), `--corpus DIR` and `--freeze`.

### Verdicts

One per program and back end.

| Verdict | Meaning |
|---|---|
| `agrees` | It printed what the reference printed and exited 0 |
| `refused` | The back end (or the front end, for a node it does not read) declined and said why |
| `wrong` | It ran and printed something else: a miscompile |
| `no-compile` | The target's compiler rejected it |
| `not-wired` | No rule set or adapter for that source language |
| `skipped` | A toolchain is missing |

The exit code is 1 when any result is `wrong` or `no-compile`. Results are cached in the state folder, keyed on the L2, the
reference, the program's build, the runtime folders and the back end.

Each corpus program is frozen L2 (`<lang>/<Name>.l2.json`, a list of units) next to its source and the output the original printed
(`<Name>.expected.txt`). The runner reads the L2, asks the registry which back ends write a language, finds the pair's adapter in
`conform_adapters*.cpp` (write, build with the target's toolchain, run) and compares output and exit code.

There are 73 programs (30 Java, 20 C#, 13 C, 10 Python), one construct each: inheritance, virtual dispatch, interfaces, generics,
exceptions, closures, pointers, unions, enums, records, integer widths and overflow, strings, arrays, switch fall-through, labelled
loops, `goto`, varargs, operator overloading, properties, globals, lambdas and more.

The tests `translate.conform.*` check the corpus's shape, that every frozen program is L2 of its language and that fixed
miscompiles stay agreeing (among them a `[Flags]` enum printing `3`, `checked { j++; }` not throwing, a static constructor running
before `Main`, and string, floor-division and slice bugs in Python to C++17). They do not pin a total of agreeing programs: the
scoreboard below is a measurement.

### Add a construct

1. Write the program in a language with a front end: one file with a `main` that prints. For Python, zero-argument `run_*` functions
   that each return one JSON value.
2. Put it in `testdata/conform/<lang>/`.
3. Add a line to `index.json` (`construct`, `title`, `lang`, `name`, `main`; the id `construct.lang` is unique).
4. Run `codebreaker translate conform --freeze --construct NAME`.
5. Check in the frozen L2 and output, and run the suite.

To add a back end, see [adding a language](translator.md#adding-a-language).

## Part 3: detecting the language of a native program

`language::detect(file)` (`formats/language`) says what a binary was written in from the marks the compiler and runtime leave, with a
confidence per language and the marks each rests on, and the functions by language where the file names them.

- **Marks are text,** in `config/knowledge/language/signatures.txt`, built into the program. A language is added with lines, not code.
- It reads the container once (PE, NE, ELF, Mach-O, class file, XEX, XBE, COFF, archives) and does one multi-pattern scan, about
  7 ms a megabyte (measured 2026-11-29). A file beyond 48 MB is scanned at its head and tail.
- **Shown by** `describe`, `triage` and `convert`'s `Language:` line. Where the back end is not wired for native programs that line
  says so and the program comes back as C.

### What tells which

- **MSVC C against C++:** the PE Rich header counts the objects each front end made, so a mixed program shows both. Also the C++
  runtime DLL, `__CxxFrameHandler`, run-time type information names, `@@` mangling.
- **clang-cl and MinGW** leave no Rich header; they leave libstdc++ or libc++, `__cxa_*`, Itanium names and the `GCC:` note.
- **Borland and Delphi:** sections, TObject type information, the Delphi RTL registry key. Free Pascal, Visual Basic 5 and 6
  (`msvbvm*`) and Watcom have their own marks.
- **Go:** build-info and function-table headers. **Rust:** `/rustc/` paths, panic text, name schemes.
- **Others:** Swift and Objective-C sections, D, Fortran runtimes, Ada, Nim, Zig, bundled Python.
- **Managed:** .NET languages by what their assemblies carry (`FSharp.Core`, `Microsoft.VisualBasic`), JVM languages by class-file
  annotations (Kotlin, Scala, Groovy, Clojure). Xbox and Xbox 360 titles are recognised.

### How well it works

- **Measured 2026-11-29** on binaries built with MSVC 2017 and 2026, clang-cl, MinGW, rustc, javac and the .NET compilers, and on
  installed software: every C, C++, Go, Rust, Delphi, C++Builder and .NET program read as what it is.
- A stripped, unmarked file is "not established" (clang-built PuTTY, small Windows 95 DLLs).
- No VB6, Watcom, Borland C++, Swift, Objective-C, D, Fortran, Kotlin or Scala binary was at hand, so those rules are proved on
  made-up files only.
- A jar is not opened, and newer Rich product ids are not mapped.

> [!NOTE]
> A verdict is a judgement from marks, not a proof: a C++ program written in C's style reads as C.

The toolchains named under "Checked with" below are found through a `CB_*` variable, `PATH` or `toolchains/`, which is not in the
repository ([not in the repository](../development/not-in-repo.md)). The version numbers were not checked again.

## 4.1 Native C++ with classes

A C++ program comes back from `convert` as C++ with its classes, through the decompiler's L2 and the C++17 back end's `"cpp"` rules:
classes from Visual C++'s run-time type information (x64 and x86), `try` and `catch` from the exception tables, and `std::string`
and `std::vector` named by signature. Use, checking and open work: [C++ output](../guides/cpp-output.md).

## 4.2 Pascal and Delphi

`backends/pascal_l2` writes class-shaped L2 as Delphi-mode Object Pascal: one unit (`Prog.pas`, static initialisers in
`initialization`) and a program (`Main.lpr`). Rule sets for Java, C# and C (through `rules/c_csharp`).

- **Writes:** classes with virtual, override and abstract; interfaces (`{$INTERFACES CORBA}`: no reference counting); constructors,
  static members, simple enumerations, records, properties, dynamic and fixed arrays, strings, nested `try/except/finally`, `case`,
  loops, and integer arithmetic that wraps as the source's does.
- **Refuses:** generics, lambdas and delegates, floating point in text, signed `>>`, a `for` whose body continues, labelled jumps,
  `goto`, a switch on strings or one that falls through, multi-dimensional arrays, varargs, a program's own operators and indexers,
  enums with data, records, pattern variables, interface default and static methods, and non-ASCII text.
- **Checked with:** Free Pascal 3.2.2, built and run.

## 4.3 VB.NET and VB6

**VB.NET** (`backends/vbnet_l2`; rule sets C#, Java, C) keeps a C# program's library and writes out what the languages do
differently.

- **Writes:** `\`, `Mod`, `AndAlso`, `OrElse`, `Is`, `If(c, a, b)`, `Select Case`, `For Each`, `Implements`, `Shadows`, `Overrides`,
  `ParamArray`, `ByRef`, properties, structures, enumerations, delegates, lambdas, generics with constraints,
  `Try/Catch When/Finally`, `GoTo`.
- **Arithmetic:** a `Byte` stays a `Byte`, a float cast truncates (`CInt` rounds), constants are folded (VB rejects the overflow of
  one) and arithmetic is unchecked.
- **Refuses:** a program's own operators and indexers, `init` accessors, records, events, iterators, async, checked arithmetic,
  pattern variables, falling-through switches, labelled jumps, Java's library outside the table, interface default and static
  methods, method references, and a double in text.
- **Checked with:** the SDK's `vbc.dll`, built and run.

**VB6** (`backends/vb6_l2`). VB6 has no inheritance, constructor arguments, generics, lambdas, `try`, operator overloading, unsigned
or 64-bit integers, shifts or `continue`, so only the procedural core and plain value types survive.

- **Writes:** the static members of one class as `Module1.bas`, structs as `Type`, basic types, arrays, `If`, `Select`, `Do`, `Exit`,
  `GoTo`, a console writer over the Win32 API (`CbRt.bas`) and `Program.vbp`. `&&`, `||` and `?:` only where no side has an effect
  that would differ.
- **Not proved by running:** there is no VB6 compiler here, and the suite reports `skipped` until `VB6.EXE` is found (`CB_VB6`, or
  Visual Studio 6's `VB98` folder). The golden text and refusals are held by the `translate.vb6_l2` tests.

> [!WARNING]
> The project file's overflow switch (`OverflowCheck=-1`) was written from memory of the `.vbp` format. Check it first against a
> real VB6.

## 4.4 Objective-C and Swift

Both write interfaces as `protocol`, default methods in each class that does not supply its own, Java enums and records.

**Objective-C** (`backends/objc_l2`) keeps C's statements and operators.

- **Writes:** `@interface`, `@implementation`, `-` and `+` methods with selectors, `[[Foo alloc] initWith...]`, C structs,
  `[super ...]`, `main` calling the entry. Text is `printf`, a string a `const char *` (so some string work is refused), a primitive
  array a length and elements in one allocation.
- **Refuses:** exceptions, multi-dimensional arrays and arrays of arrays, generics, labelled loops, library members outside the
  table, lambdas and method references (they would need BlocksRuntime) and a C# `new` method hiding its base's.
- **Checked with:** clang against a stand-in `<Foundation/Foundation.h>`. It is built and run only where a GNUstep runtime
  (libobjc2) is found (`CB_OBJC_FLAGS`); otherwise only type-checked and reported `skipped`.

**Swift** (`backends/swift_l2`) writes out what its sources leave implicit.

- **Writes:** wrapping operators (`&+`), explicit conversions, a default for every stored property, `override`, `inout`, `Foo!`,
  `mutating`, a `var` copy of a changed struct parameter, arrays as a reference box (`CBArray<T>`), lambdas as closures.
- **Refuses:** exceptions, multi-dimensional arrays and arrays of arrays, generics, labelled loops, library members outside the
  table, a `for` that continues and a switch that falls through.
- **Checked with:** Swift for Windows 6.4.3 under Visual Studio's linker, and, where that is not installed, CodeBreaker's own Swift
  compiler ([compiler-tools.md](compiler-tools.md)).

## 4.5 Kotlin and Scala

Both take Java, and C# where `rules/csharp_java` restates it, and write for the JVM with Java's library.

- **Both write:** enums, anonymous classes (Java), records, lambdas and method references (SAM constructors in Kotlin, functions in
  Scala), default and static interface methods, generics without bounds.
- **Both refuse:** C# programs using `System.Func`, records, enums or `typeof`.

**Kotlin** (`backends/kotlin_l2`): classes are `open`, constructors secondary, statics in a `companion object`, `==` on references is
`===`, a counted `for` is `for (i in a until b)` and any other a `while`, no number is converted implicitly.

- **Refuses:** a null where Kotlin's types forbid it, anonymous and local classes, inner classes reaching their outer instance,
  try-with-resources, `synchronized`, switch fall-through, an assignment used as a value, a bound on a type parameter, a lambda for
  an interface with a super interface, `String.split`.
- **Checked with:** kotlinc 2.4.21, built and run.

**Scala** (`backends/scala_l2`): Scala 3, one file per top-level class, one primary constructor, interfaces as `trait`, statics in the
companion `object`, a switch as `match`, loops with `break` or `continue` in `scala.util.boundary`.

- **Refuses:** anonymous and inner classes, try-with-resources, `synchronized`, switch fall-through, several constructors, generics
  with bounds, lambdas with statements, labelled break and continue, a class named like a Scala type.
- **Checked with:** Scala 3.10.1, built and run.

## 4.6 F#

`backends/fsharp_l2` writes C# (and C through `rules/c_csharp`) as one `Program.fs`, with .NET's library as it is.

- **Writes:** a `namespace rec`, classes with explicit constructors and `val mutable` fields, statics in a companion type,
  `[<AllowNullLiteral>]`, `interface I with`, `let mutable`, `<-`, `while`, `match`, `try ... with`, structs, records, enums, one
  statement block lambdas and generics without bounds. A `return` that is not last, `break` and `continue` are carried by flags.
  Every number is converted explicitly.
- **Refuses:** events, operators, indexers, iterators, async, `using`, `goto`, switch fall-through, checked arithmetic, pattern
  variables, an increment used as a value, `ref` and `out`, a captured local that is assigned, a bound on a type parameter, and
  default interface methods. From C: unions, function pointers, varargs and `printf` conversions with a width, precision or
  floating-point conversion.
- **Checked with:** the SDK's own `fsc.dll`, built and run.

## 4.7 D, Fortran, Ada and Zig

**D** (`backends/d_l2`) is the closest of the four to Java and C#.

- **Writes:** single inheritance, interfaces, `override`, `try`, `switch`, `~`, `writeln`, `cast(T)`, `T[]`, structs, enums, records,
  characters, string methods, and floating-point text matching Java's `Double.toString` and C#'s `ToString()`. An interface's default
  method is copied into each implementing class; a C# method is `final` unless virtual, abstract or override.
- **Refuses:** generics and the exceptions the language itself raises (array index, division by zero).
- **Checked with:** LDC, built and run.

**Fortran, Ada and Zig** (`backends/proc_l2`, one emitter with a dialect each).

- **Write:** functions and variables, integers, booleans, `if`, `while`, `for`, `switch`, recursion, printed text,
  one-dimensional integer and boolean arrays, strings, floating point (laid out as Java does), enums, records, interfaces and default
  methods. Zig and Ada also write C# structs.
- **Refuse:** exceptions, generics, lambdas and closures, `null`, overloads that share an arity, multi-dimensional arrays, library
  members outside a small table; Fortran and Ada also unsigned integers and narrowing conversions.
- **Checked with:** gfortran 15 and GNAT 15 (MSYS2), and Zig 0.17, built and run.

**How they write classes:** each hierarchy is one record type with every class's fields and a tag; an object is a pointer to it;
constructors are `<Class>_init<n>` and `<Class>_new<n>` procedures; a method call goes to the one reachable implementation or through
a generated dispatch on the tag.

**Traps:**

- D starts floating-point fields at NaN, and Zig's comptime arithmetic does not wrap.
- gfortran needs `-fwrapv` and GNAT `-gnatp -fwrapv`. Swift parameters are constants.
- Java and C# define `MIN / -1` and shift counts modulo the width where hardware, D and Zig do not.
- A constant expression that wraps (`Integer.MIN_VALUE - 1`) is refused in Fortran, because gfortran folds it in a wider type.

## Scoreboard

`codebreaker translate conform` on the 73-program corpus, measured 2026-12-07. "Wired from" is the source languages whose programs
the back end takes in the suite; the others are not failures. Counts are programs.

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
| VB6 | C#, C | 33 | skipped: no VB6 compiler here | - | - | - |
| F# | C#, C | 33 | 10 | 23 | 0 | 0 |
| Kotlin | Java, C# | 50 | 24 | 26 | 0 | 0 |
| Scala | Java, C# | 50 | 26 | 24 | 0 | 0 |
| Objective-C | Java, C#, C | 63 | 17 | 46 | 0 | 0 |
| Swift | Java, C#, C | 63 | 22 | 41 | 0 | 0 |
| D | Java, C#, C | 63 | 28 | 35 | 0 | 0 |
| Fortran | Java, C#, C | 63 | 13 | 50 | 0 | 0 |
| Ada | Java, C#, C | 63 | 15 | 48 | 0 | 0 |
| Zig | Java, C#, C | 63 | 17 | 46 | 0 | 0 |

A `wrong` or a program that does not compile is a defect, not a gap. **C++03** is the Xbox 360 lane's writer run on the Java lane's
converter; its runtime does what Java does (`Arrays`, `String.join`, `clone()`, `MIN_VALUE / -1`, shift counts, static initialisers
before `main`), and it writes every Java form the corpus has.

## What each lacks

- **Output.** Most back ends refuse generics, lambdas, the language's own exceptions or multi-dimensional arrays; `translate conform
  --details` gives the reason per pair. Pascal, Fortran, Ada, Zig, Swift and Objective-C write the classes-and-arrays part. Go and
  Rust refuse a third to a half of their programs, mostly lambdas and generics.
- **Input.** Python is a typed subset: no operator overloading on instances, `finally`, `global`, first-class lambdas or `*args`, and
  a function whose integers cannot be proved to fit 64 bits is refused. `eval`, `exec` and runtime code loading would need an
  interpreter and are not translated. C# refuses tuples, local functions, events, `decimal` and a few patterns.
- **Python to Java and C** covers `run_*` functions on integers, text and lists. Floats, `dict`, `set`, tuples, generators, classes
  and closures are refused.
- **C input** is a program with a `main`; the Java back end refuses a library module ("no main function").
- **Native programs.** Only C++ with classes comes back as its own language.
- **Segmented code.** The decompiler's L2 of 16-bit and segmented code is refused by the Java and C# back ends for its far pointers.
- **Decompiled libraries** carry few functions into C#: 5 of lz32's 91, the scalar ones (measured 2026-11-29). The rest call out of
  the module or through a function pointer, use a pointer or jump.
- **Open,** noted before 3.0.0 and not checked again: Python `async` and `asyncio`; coroutine nodes in the Java-from-C# and C
  emitters; real open-source C# in the corpus.
- **Toolchains.** Pascal, Swift, D, Zig, Kotlin, Scala, Fortran, Ada and Objective-C need toolchains that are not in the repository.
  VB6 needs a licensed Visual Basic 6.
