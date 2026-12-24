[Documentation](../README.md) / Design

# The translator

The translator turns source code in one language into source code in another, and proves each result by running both programs.
This page says how it is built. [Languages](languages.md) lists what goes in and out and how well each pair does.

## At a glance

| Part | What it is |
|---|---|
| Hub | L2, one typed tree for every source language and for the decompiler's output |
| Front ends | Source to L2: C and C++, Java, C#, Python, .NET assemblies, native programs |
| Back ends | L2 to source: one emitter per target, plus one rule set per source language |
| Judge | Each pair is built with the target's own toolchain, run beside the original and compared; only `Agrees` is kept |
| Biggest limit | Pairs are partial: a back end writes what it can prove and refuses the rest, with a reason |

**Jump to:** [The hub](#the-hub) · [Front ends](#front-ends) · [Back ends](#back-ends) · [Rules](#rules-every-change-follows) ·
[The judge](#the-judge-for-every-pair) · [Pairs](#java-to-c03-and-c17) · [Adding a language](#adding-a-language) ·
[Capability API](#the-capability-api) · [Limits](#limits)

## What it does

Translating N languages pairwise needs N x (N-1) translators. With a hub it needs N front ends (a language into the hub's tree) and
N back ends (the tree into a language). Any front end then pairs with any back end. The request that started this (2026-10-19) was a
universal translator with no language and no pair preferred.

The picture shows every source going through one tree, then through the passes to a back end.

![The universal translator](../images/architecture/08-universal-translator.svg)

The same flow in short:

```mermaid
flowchart LR
    S1["C, C++"] --> F["front end"]
    S2["Java"] --> F
    S3["C#"] --> F
    S4["Python"] --> F
    S5["a native program"] --> D["the decompiler"]
    F --> L2(("L2 tree"))
    D --> L2
    L2 --> P["passes"]
    P --> B["back end and rule set"]
    B --> T1["C, C++, C#, Java, Go, Rust"]
    B --> T2["Pascal, VB, Kotlin, Scala, F#, Swift, D, ..."]
```

Every pair is possible in principle. Not every pair is equally natural, and the translator says so: what a back end cannot write
faithfully it refuses, with the reason, and never guesses.

Some programs lean on the machine itself (inline assembly, an operating system call, hardware registers). They translate as far as
the code is portable and the rest is reported.

## The hub

The hub is **L2**, one typed tree for every source language and for the decompiler's output. [L2](l2.md) describes it. For the
translator it matters that:

- **Who uses it:** front ends build it, passes rewrite it, back ends read it (`subsystems/Language.L2/include/l2/ir.hpp`). It keeps the source's intent: a
  lambda stays a lambda, a for-each stays a for-each. Lowering is left to the back end, which knows what its target can say.
- **Document form:** JSON, defined by `config/translate/l2.schema.json`. A test keeps the schema and `ir.cpp` in step.
- **Origins:** every node can carry where it came from (file, line and column, or module and address), so a refusal and a judge's
  report point at the original.
- **Source language:** a unit has `Unit.lang`. It chooses which rule set a back end uses (see [Back ends](#back-ends)).
- **The decompiler** is one more front end. It emits L2 after structuring, and C comes from the hub's C back end like any other target.

## Front ends

Each front end lets the language's own tool decide what the program means (overloads, inference, implicit conversions), then lowers
that typed tree into L2. Every conversion C does silently is explicit in L2.

| Language | What reads it | Needs on this computer |
|---|---|---|
| C, C++ | clang's AST (`-Xclang -ast-dump=json`, target `x86_64-pc-windows-msvc`); `.c` and `.h` are registered | clang |
| Java | javac's tree, dumped by `config/translate/frontends/java/TreeDump.java` | A JDK |
| C# | Roslyn, through `config/translate/frontends/csharp/CsTreeDump.cs` | The .NET SDK |
| Python | CodeBreaker's own parser (`pyfront`, CPython's `ast` shape) and a type inference that proves integer ranges | Nothing to translate; the judge runs CPython |
| .NET assemblies | ILSpy's ILAst lowered losslessly (`dotnet/cil`) | Nothing |
| A native program | The decompiler's engine, asked for L2 (`CB_L2=1`) | Nothing |

The C# dump program is built by the .NET SDK's own compiler (no project, no restore).

Source that a toolchain will not accept (half-decompiled code, missing libraries) is not translated.

**The Python front end** reads a typed subset: no operator overloading on instances, `finally`, `global`, first-class lambdas,
`*args`, mixed-type lists or sets in C++17. A function whose integers it cannot prove to stay within 64 bits (an unbounded loop such
as Collatz) is refused, not guessed.

## Back ends

Each target language has one emitter, plus one **rule set** per source language. The C++17 back end was the model.

- **The emitter** holds the target's forms: declarations, statements, expressions, its idioms.
- **The rule set** says what the source's arithmetic, integers, strings, collection order and construction mean in the target, and
  which runtime holds the rest.

Back ends and rule sets are registered in `subsystems/Language/src/registry.cpp` and `subsystems/Language/src/backends/registration.cpp`. A route exists
only when a front end for the source and a back end for the target are both registered, so no hand-kept table of pairs exists. A file-level path also needs a runner in `translate_file.cpp`.

| Target | Emitter | Takes (rule sets) |
|---|---|---|
| C (C11) | `backends/c_java`; `rules/csharp_java` for C# and Python | Java, C#, Python |
| C++03 | `java/cpp03` (the Xbox 360 lane's writer, in the Java lane: it writes with the Java front end's types) | Java |
| C++17 | `backends/cpp17_tree` (Java, Python); `backends/csharp_cpp17` | Java, Python, C# |
| C# | ILSpy's syntax builder over L2 (`dotnet/decompiler/csharp`) | C#, Java, C |
| Java | `backends/java` (C and C++); `backends/java_l2` | C, C#, Python |
| Go, Rust | `go_emit`, `rust_emit` | Java, C, C# |
| Pascal, VB.NET, Objective-C, Swift, D | One `*_l2` emitter each | Java, C#, C |
| Fortran, Ada, Zig | `proc_l2`: one emitter with a dialect each | Java, C#, C |
| Kotlin, Scala | `kotlin_l2`, `scala_l2` | Java, C# |
| F#, VB6 | `fsharp_l2`, `vb6_l2` | C#, C |

[Languages](languages.md) says what each one writes and refuses, and how it is proved.

Rule sets that restate one language as another's shape are small modules:

- `rules/csharp_java`: C# as Java-shaped L2.
- `rules/java_csharp`: Java as .NET.
- `rules/python_java`: Python as Java.
- `rules/c_csharp`: the pointer-free part of C as a static C# class, and with pointers as `unsafe` code.

## Rules every change follows

1. **A regression gate.** What was judged equal stays equal. No program may go from agreeing to different or to not compiling.
2. **Behaviour, not text.** Output may change shape freely. What it does is checked by running it.
3. **One tree.** Front ends produce it, back ends consume it, passes work on it. No back end reads source text and no front end
   knows a target.
4. **The core names no program.** Anything that knows a particular program (Minecraft's `Block`, say) lives in a project profile.
5. **Honest gaps.** What cannot be translated faithfully is refused with its reason, or listed in the notes. Nothing is dropped
   silently. A function a back end declines can be written as its signature and a body that throws, and listed (Java's `CBJ-GAP`).
6. **Work on trees, never on lines.** Text rewriting is where the early bugs were born. It survives only where a token rename must
   also reach hand-written platform code, in the Java lane.

## Two output tiers

- **Faithful (always):** the output does what the input does, checked by running both. Where the target cannot say something
  directly, the output carries a small emulation in its runtime.
- **Idiomatic (where the languages line up):** the output reads like code a person would write in the target. A pass chooses the
  idiomatic form where it is provably equivalent and falls back to the faithful one elsewhere.

| Source has | Target lacks it | Faithful form | Idiomatic form when provable |
|---|---|---|---|
| Raw memory: pointer arithmetic, unions, punning (C, C++) | Java, C#, Go | An emulated linear memory (a byte array and addresses) | Objects, when every pointer is disciplined |
| Garbage collection (Java, C#, Python) | C, C++ | A collector or reference counting in the runtime | Ownership |
| Destructors (C++) | Java, C# | try/finally at each scope exit | try-with-resources, `using` |
| Templates, generics | C | One copy per instantiation, or erasure | Generics where the target has them |
| Dynamic typing (Python) | C++, Java, C# | A value type and a small runtime | Concrete types where inference proves them |
| Closures, generators, coroutines | C | Closure records, coroutines | Lambdas, iterators |
| Exceptions | C | `setjmp` and `longjmp` | Error codes where the throw is local |
| Unsigned and fixed-width integers | Java | Masked arithmetic and helper calls | Native types where the range is known |

## Passes, runtimes and memory

### Passes

Passes are done once for every language, on the tree. Today these exist in `subsystems/Language`:

- `desugar`: for-each, switch expressions, switches on strings and `instanceof` patterns lowered into core statements, for back ends
  that cannot say them, such as C++03 and C.
- `rewrite`: tools for passes that rewrite the tree in place by shape.
- `ir_index`, and the Python front end's type inference.

Null, construction, ownership and static-order decisions are made in the back ends.

### Runtimes

A translation needs the source language's library in the target language. Runtime files live in `config/translate/runtime/`
(`c/jrt.h`, `c/jrt.c`, `cpp17/jrt.hpp`, `cpp17/csrt.hpp`, `cpp17/py.hpp`, `go/`, `rust/`, `go_c/`, `rust_c/`) and in
`config/translate/dotnet/runtime/` (Java's library for C#).

The principle: where the target already has the same thing, map to it only when the semantics match exactly. Otherwise write a thin
layer, and let the judge check it.

### Memory

| Source | Target | How |
|---|---|---|
| Java, C#, Python | C (the PC) | The runtime's own conservative mark-and-sweep collector (`jrt.c`), used where it can find the program's static data: Windows and Linux |
| Java, C# | C++17 | `std::shared_ptr` (reference counting); see the note below the table |
| Java | C++03 (consoles) | Ownership inference, with reference counting where it cannot decide |
| C, C++ | Managed targets | Disciplined pointers become references; everything else lives in the emulated memory |

For C++17, Java gets a cycle collector when a program's classes can form a cycle. C# gets none: a cycle is never freed.

## Project profiles

Everything that knows one program sits behind a **project profile** (`subsystems/Java/src/projects`): console passes, overlays, hand fixes, name
lists and stand-ins for libraries a program shipped modified.

- A project is found by its `manifest.json`, read as data, and only then loaded.
- Minecraft's profile, edition detection and console fixes live in `projects/minecraft`. The default is generic.
- A program with no profile converts with the core alone.

[The Java guide](../guides/java.md) covers using them.

## The judge for every pair

A translation is never reported as good unless both programs were run and did the same. Each pair has a judge that lowers, writes,
builds with the target's own toolchain, runs both and compares standard output and exit code (and standard error where noted).

| Judge | Pair | Notes |
|---|---|---|
| `judge-cs-cpp [--cxx gcc\|clang\|msvc\|PATH] [--keep] [--l2] [--work DIR] [FILE.cs\|DIR ...]` | C# to C++17 | Default corpus `tools/tests/translate/corpus/csharp` |
| `judge-py-cpp [FILE.py ...]` | Python to C++17 | Compares the JSON answer of each zero-argument `run_*` function with CPython's; default corpus `tools/tests/translate/corpus/python` |
| `judge-c-java roundtrip` | Java to C++03 to Java | The Java lane's fixture classes through C++ and back; judged on the JVM |
| `translate conform` | Every back end | See [Languages](languages.md#part-2-the-conformance-suite) |
| `convert FILE --to LANG` | One source file | The same steps on one file (`translate_file`); a translation that does not agree is not kept |

The Java corpus (Minecraft Alpha and Beta, and the modern-Java programs under `tools/tests/translate/fixtures/java_modern`) is judged class
by class beside the JVM by the Java judge (`subsystems/Language.Java/include/translate/javajudge.hpp`).

Round trips are judged too: A to B to A must still match A. A result is one of `agrees` (equivalent), `refused`, `wrong` (divergent),
`no-compile`, `not-wired` or `skipped` (see the suite).

## Java to C++03 and C++17

The Java lane reads Java through javac's typed tree. Every method body, constructor and initialiser reaches the back ends through
L2. Two C++ dialects exist:

- **C++03** (`java/cpp03`) is the Xbox 360 lane's writer. It declines a construct explicitly (a `CBJ-GAP`, the body throws).
  [The Java guide](../guides/java.md) covers the lane.
- **C++17** is one back end for every front end (`backends/cpp17_tree`, rule sets `java.cpp` and `python.cpp`, Java's object model in
  `jmodel.cpp`). It writes a whole program against `config/translate/runtime/cpp17/jrt.hpp`.

How the C++17 output is shaped:

- **References** are `std::shared_ptr`. Classes whose fields can form a cycle are listed at the top of the output, the place a
  collector is needed.
- **Construction:** records and final classes that never hand `this` out get real constructors. The rest get two-phase construction
  as the JVM does it, so a virtual call in a constructor reaches the override.
- **Lambdas and method references** are C++ lambdas held through the interface. For-each is a range-for. A switch expression is an
  immediately invoked lambda.
- **Statics and generics:** static fields are `static inline` with Java's lazy class initialisation. Generics are erased with checked
  casts back.
- **Library:** `Optional` is `std::optional`; streams are lazy. Java's own `HashMap` table is used so iteration order is Java's.
- **Arithmetic is kept:** wrapping ints, masked shifts, truncating division that throws on zero, saturating double-to-int, UTF-16
  strings, and left-to-right operand order (written through temporaries).

Recorded 2026-10-31 and not repeated: Minecraft Alpha through the transpiler on both C++ back ends, 161 classes alike and none
different (297 run nothing comparable), and five modern Java programs alike as whole C++17 programs (37 methods, 635 cases). The
conformance suite now measures both on 30 Java programs (see the [scoreboard](languages.md#scoreboard)).

## Java as C

`backends/c_java` writes a whole Java program as C11 on `config/translate/runtime/c` (`jrt.h`, `jrt.c`), one header and one source per
Java class with Java's names and package folders, each compiled on its own. Each Java construct becomes:

- **A class:** a struct whose first member is its superclass's struct, so a pointer to it is a pointer to each base.
- **Virtual methods:** a function table whose prefix is each base's; interface methods through per-class tables (itabs).
- **Lambdas and method references:** closure records holding the captured values.
- **Construction:** `X_init_N` runs after allocation (fields zero first), `X_new_N` allocates; a static initialiser runs on first use.
- **Exceptions:** `setjmp` and `longjmp` through a handler chain; locals of a function with a `try` are `volatile`.
- **Integers and maps:** Java's integer semantics (`-fwrapv`, masked shifts, throwing division) and its `HashMap` order.

Memory is managed by the runtime's conservative mark-and-sweep collector.

> [!NOTE]
> A Java exception reaches its `catch` by `longjmp`. With 64-bit MinGW, GCC's `setjmp` recorded the frame's address and `longjmp` then
> unwound the stack to it, which crashed (72 of 720 runs, all with GCC `-O1`). `jrt.h` records no frame there now, because C needs
> no unwinding. `translate.c_java.exceptions` runs a Java program's C 30 times to keep this fixed.

## C and C++ as Java

`backends/java` (with `java_objects`, `java_libc`, and the runtime under `config/translate/backends/java_runtime/crt`) writes a C or
C++ program as Java 17. The clang front end lowers the program's own files and the headers beside them to one unit. A pointer
analysis picks the tier for each program.

- **Idiomatic** when every pointer is disciplined (it names a whole struct, or an array it indexes; no pointer arithmetic, no casts
  between pointer types, no unions, no address of a scalar).
- **What idiomatic writes:** structs and C++ classes become Java classes, an array a Java array, a scalar whose address is taken a
  one-element array, `malloc` becomes `new`, and function pointers become functional interfaces.
- **Faithful** otherwise. Everything reachable through a pointer lives in `crt.Mem`, a little-endian byte array.
- **What faithful writes:** an address is an `int` into `crt.Mem`, and a struct is laid out as the source's compiler laid it out, so
  unions, punning, pointer arithmetic and `sizeof` mean what they meant.

Both tiers share C's arithmetic on Java types (unsigned operations written out) and C's library (`crt.LibC`: `printf` with C's own
formatting, string and memory functions, MSVC's `rand`). `goto` is structured where it nests.

A function that cannot be written gets a body that throws. A program whose run reaches such a gap is refused with its reason. Java
to C++ to Java through the Java lane's C++03 writer is judged as a round trip.

**Recorded 2026-10-31**, as the retired Python judge ran it, and not measured again:

- 184 of 187 judged C programs equivalent (161 idiomatic, 23 faithful), 3 refused and none divergent.
- 7 of 9 C++ programs equivalent, the other 2 refused as intended (the C++ standard library and RAII).
- The corpus manifest is retired; the C++ programs are in `subsystems/Language/tests/frontends/clang/testdata/cpp`.

**Not yet written:** bit-fields, files (`fopen`), `setjmp`, RAII with destructors, the C++ standard library, multiple inheritance,
lambdas, exceptions in the faithful tier, and a C++ program that needs the faithful tier.

## C# to C++17

`backends/csharp_cpp17` writes a C# program (from the Roslyn front end, `Unit.lang = "csharp"`) as one C++17 unit against
`config/translate/runtime/cpp17/csrt.hpp`. The shared C++17 back end declines C# units; this one carries C#'s rules itself.

### Object model

- **Classes:** a class is a struct held through `cs::Ref<T>` (`std::shared_ptr`) deriving virtually from `cs::Object`, so interfaces
  are structs too. `is`, `as` and casts are `dynamic_pointer_cast`; an invalid cast throws `InvalidCastException`.
- **Values:** a struct is a C++ value; an enum an `enum class` with a generated name table; a delegate a `std::function`; `T?` of a
  value type a `std::optional<T>`.
- **Records:** a record is a class with value `Equals`, `==`, `GetHashCode` and `ToString`.
- **Members:** a property is a backing field plus `get_X` and `set_X`; an indexer `get_Item` and `set_Item`. A generic class or method
  is a template with member bodies out of line after every class.
- **Statics:** static state is defined after the classes, and a static constructor runs when its class is first used.
- **Closures:** locals a lambda captures are held through a `shared_ptr`, so the lambda and the function share one variable, as C#
  closures do.

### Semantics the runtime carries

- **Strings** are UTF-16 (`cs::String`, null kept apart from empty), written as UTF-8.
- **Integers:** `int` arithmetic wraps (built with `-fwrapv`) and shifts mask their count. `/` and `%` throw
  `DivideByZeroException`; `checked` arithmetic throws `OverflowException`.
- **Doubles** convert to an integer as .NET does and print as .NET prints them.
- **Order:** operands that both do something are evaluated left to right, which C++ leaves open.
- **Exceptions:** `try`/`catch`/`finally`, `using` and `lock` are C++ exceptions and scope guards. An uncaught exception ends the
  program with .NET's exit code.
- **Library:** the runtime holds what the corpus uses: `Console`, `Math`, `Char`, `String`, `StringBuilder`, `List<T>`,
  `Dictionary<K,V>`, arrays (one and two dimensions), the exception classes and lazy LINQ.

### Language features

Each one is a front-end lowering into L2 and a back-end form, never a pair of languages.

| Feature | In L2 | C++17 form |
|---|---|---|
| `yield return`, `yield break` | Method mod `iterator`, `YieldReturn`, `YieldBreak` | A stackful coroutine, `cs::generate<T>` |
| `async` and `await`, `Task` | Mod `async`, `Await` | The same coroutine under a scheduler with a virtual clock |
| Switch over patterns | An `If` chain over one read of the value | `if / else if` |
| Query expressions, anonymous types | The calls Roslyn already makes; anonymous types as generated classes | Lazy LINQ in `csrt.hpp` |
| Nullable arithmetic | Lifted operators written out | `std::optional<T>` |

*Decision (2026-11-15): a coroutine, not a state machine.* C++17 has no `co_await` and no generator type, and a state machine written
with gotos cannot jump into a `try` block, which is where C# puts `yield return`.

- **How it runs:** `cs::Coroutine` runs a body on a thread of its own and hands control back and forth with its caller, one side at a
  time. Nothing runs in parallel, so the program is as deterministic as the C#.
- **Why it is good:** it is portable (`std::thread`) and the C++ reads like the C#. A target with generators writes the same L2 as its
  native form.
- **Early exit:** dropping a sequence early unwinds the body through its `finally` blocks, as `Dispose()` does.
- **Timers:** the scheduler's timers run on a virtual clock, so `Task.Delay(30)` costs no real time. `.Result`, `.Wait()` and
  `GetResult()` run the scheduler.
- **Not modelled:** threads, `ConfigureAwait`, `SynchronizationContext`, `Task.WhenAny`, cancellation tokens.

### Declined and known departures

**Declined, with the reason (never guessed):**

- A library type or member the runtime lacks, events, tuples, local functions, `decimal`, deconstruction, positional patterns.
- A switch expression with no `_` arm, `goto case` between sections, interpolation with alignment or a format.
- Lifted `++` and `--`, three-valued `bool?` operators, `dynamic`, `unsafe` code, arrays of three or more dimensions and static fields
  of a generic class.

The front end's own refusals are in `subsystems/Language.CSharp/src/frontends/csharp/lower.cpp`. A declined program is not written; the judge says
what and where.

**Known departures** (C# behaviour the translation does not reproduce, none met by the corpus):

- A virtual call in a constructor reaches the base's method, and field initialisers run after the base constructor.
- A cycle of references is never freed, and dereferencing a null reference is undefined.
- `string` comparison and `ToUpper` are ordinal, and argument evaluation order is C++'s.

### Results

- **2026-11-15:** all 23 programs of `tools/tests/translate/corpus/csharp` (10), `csharp_cpp` (2) and `csharp_features` (11) lowered, wrote,
  compiled and agreed with .NET 9 under g++ 15, clang 22 and MSVC 14.51. The 11 feature programs also round-tripped through the C#
  back end.
- **A bug fixed:** a parenthesised `(a || b) && c` was once written `a || b && c`.
- **Dated:** those runs are not repeated here. The unit tests `translate.judge_cs_cpp.*` keep them.
- **Corpus programs** are named for what they exercise (Accounts, Bank, Generics, Inventory, Linq, Numbers, Records, Shapes, Sieve,
  Text, Iterators, Asyncs, Patterns, Queries, Nullables ...).

C# reaches C++ through the C++17 back end above (the older C# to C++03 path through a Java declaration skeleton is retired). A program with `Unit.lang = "csharp"` also goes out as C# again through the C# back end (`yield
return`, `await`), which the pairs tests run.

## Python to C++17

The C++17 back end's Python rules (`cpp17_tree/python.cpp`, runtime `py.hpp`) write:

- `int64_t` where the front end proved the range;
- floor division and modulo with Python's signs;
- UTF-8 `str` and `bytes`, dict insertion order, and value records.

A function with `yield` has the type `iter[item]` and becomes `py::generate<T>` on the same coroutine as C#'s (`coro.hpp`). Python
`async def`, `yield from`, a bare `yield` and `async` comprehensions are refused (`dynamic`). `judge-py-cpp` proves a module through
its `run_*` functions.

## The language kit

There are thousands of languages, so "all of them" is reached by making each addition mechanical. A language is added by supplying a
kit to a fixed contract:

1. **Front end:** source to L2, through the language's own toolchain where it can dump a typed tree.
2. **Back end:** L2 to source, with its idiom rules and one rule set per source language it can write.
3. **Library:** the language's standard library, written mostly in L2 where possible, with a thin native layer per target.
4. **Judge adapter:** how to run the language's own code beside a translation and read the result.
5. **Corpus:** real programs in the language, joining the regression gate.

A finished kit pairs with every language already present. The order is set by dependency: each step is the one the most later work
stands on.

C# was the first test that the tree is not Java-shaped. It added `Unit.lang`, properties and indexers, bounded type parameters, named
enum values, `char` against `ushort`, nullable references, rectangular arrays and `??`.

Later waves are dynamic languages, Go, Rust, Kotlin, Swift and others (some now exist as back ends), older procedural languages,
languages that need runtime models of their own (laziness, macros, actors, logic search), and assembly through the decompiler.

### Adding a language

1. Write the front end and register it (`register_<lang>_front_end`, its extensions and the tool it uses), or the back end (an
   emitter plus a `RuleSet` for each source language, with the judge and the tools it needs). Add the registration to the one list
   in `subsystems/Language/src/registry.cpp`.
2. Put the back end in the conformance suite: add its `Adapter` (target, source language, tools, a function that writes, builds and
   runs) to `subsystems/Verify/src/translate/conform_adapters.cpp`. It shows up in the matrix at once as `not-wired` and gets results with its adapter.
3. Add corpus programs for what it must prove (one feature each; see [Languages](languages.md#part-2-the-conformance-suite)).
4. To make a pair work for one file (`convert FILE --to LANG`), give its rule set `file_level = true` and a runner in
   `subsystems/Verify/src/translate/translate_file.cpp`. The window, `convert --languages` and the SDK's `cb/translate.h` pick it up with no change.
5. To name a native program's original language, add lines to `config/knowledge/language/signatures.txt` (a `backend` line says
   which target language it comes back as).

## The capability API

A window or a command line must never hold a table of language pairs. It asks the translator: `subsystems/Language/include/translate/capability.hpp` answers,
for an input, which target languages are supported and, for each that is not, a short reason.

```cpp
capability::targets_for_file("Bank.cs")        // a source file, by its language
capability::targets_for_decompiled("c")        // a program whose decompiled output is C ("" : it comes back as assembly)
capability::targets()                          // no input yet
    // -> [{id "original", name "Original", supported, reason, proof}, {"cpp17", "C++17", ...}, ...]
```

The answers are computed from the registry: the languages (a front end gives extensions, a back end sets `back_end`), the paths (the
file-level routes with their judge and proof) and the tools each path needs (found once per process).

A target is supported when a path joins the source to it and its tools are present. Otherwise the entry says why, in this order:

1. No back end ("Python output is not supported yet").
2. No path ("C# to Java is not supported yet").
3. A missing tool ("needs the .NET SDK, which is not set up on this computer").

`Original` is a program's own decompiled source; for source code it is refused ("This is source code already").

### Running a path on one file

`translate_file.hpp` runs a path on one file with the judge's own steps and reports through an `Observer`.

- **Only success:** `Agrees`. A translation that does not agree is never handed over: the conversion fails and leaves nothing.
- **Declined:** a construct a front end or back end declines is "cannot translate yet", with the construct named.
- **Listing:** `codebreaker convert FILE --languages` lists the languages for a file with the reason for each it cannot write.
- **Wired (checked 2026-12-08 with `convert FILE --languages`):** eighteen pairs end to end. C to C#, Java, Go and Rust; C# to C, C++17, C#, Java, Go and Rust; Java to C, C++17,
  C#, Go and Rust; Python to C, C++17 and Java.

## Limits

- **Pairs are partial.** Most back ends write the part of a language they can prove, and refuse the rest. The
  [scoreboard](languages.md#scoreboard) says how much.
- **The C++03 path** (the Xbox 360 lane's writer) belongs to the Java lane and writes with the Java front end's types. Its results are
  in the [scoreboard](languages.md#scoreboard).
- **A dynamic language** (Python) is translated only through the proved typed subset. `eval`, `exec` and runtime code loading would
  need an interpreter in the output and are not translated.
- **The old Python-valued `cb_l2` is gone.** The library named `cb_l2` today is the typed tree with the C and C++17 back ends.
- **What is not measured again.** The Java, C and C# to C++ results in this page are dated; only the conformance suite is rerun, and
  the scoreboard says when it was last run.
- **Needs toolchains** that are not in the repository: [not in the repository](../development/not-in-repo.md).
- **Open:** Python `async` and `asyncio`; the Java back end (`csharp_java`) and the C emitter for the coroutine nodes; real
  open-source C# in the corpus; and a console to add after the Xbox 360.

The full record, as of 3.0.0: [TRANSLATOR_DESIGN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/TRANSLATOR_DESIGN.md).
