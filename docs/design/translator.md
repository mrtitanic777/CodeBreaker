[Documentation](../README.md) / Design

# The translator

The translator turns source code in one language into source code in another, and proves each result by running both programs.
This page says how it is built. What it supports and how well is in [Languages](languages.md); the tree it works on is in
[L2](l2.md).

## At a glance

| Part | What it is |
|---|---|
| Hub | L2, one typed tree for every source language and for the decompiler's output |
| Front ends | Source to L2: C, Java, C#, Python. The decompilers also write L2 |
| Back ends | L2 to source: one emitter per target, plus a rule set per source language |
| Judge | Both programs are built with their own toolchains, run and compared; only `Agrees` is kept |
| Biggest limit | Pairs are partial: a back end writes what it can prove and refuses the rest, with a reason |

**Jump to:** [The hub](#the-hub) · [Front ends](#front-ends) · [Back ends](#back-ends) · [Rules](#rules-every-change-follows) ·
[The judge](#the-judge-for-every-pair) · [Java to C++](#java-to-c03-and-c17) · [Java as C](#java-as-c) ·
[C as Java](#c-and-c-as-java) · [C# to C++17](#c-to-c17) · [Adding a language](#adding-a-language) ·
[Capability API](#the-capability-api)

![The universal translator](../images/architecture/08-universal-translator.svg)

With a hub, N languages need N front ends and N back ends instead of N x (N-1) translators. Some programs lean on the machine itself
(inline assembly, operating system calls, hardware registers): they translate as far as the code is portable and the rest is
reported.

## The hub

The hub is [L2](l2.md). For the translator it matters that:

- Front ends build it, passes rewrite it, back ends read it (`subsystems/Language.L2/include/l2/ir.hpp`). It keeps the source's
  intent (a lambda stays a lambda, a for-each a for-each). Lowering is left to the back end, which knows what its target can say.
- Every node can carry its origin (file, line and column, or module and address), so a refusal and a judge's report point at the
  original.
- A unit has `Unit.lang`, which chooses the rule set a back end uses.
- The decompiler is one more front end: it writes L2 after structuring.

## Front ends

Each front end lets the language's own tool decide what the program means (overloads, inference, implicit conversions), then lowers
that typed tree into L2. Every conversion C does silently is explicit in L2.

| Language | What reads it | Needs on this computer |
|---|---|---|
| C (`.c`, `.h`) | clang's AST (`-Xclang -ast-dump=json`, for the machine's own target). The C and Java judge also reads C++ with it | clang |
| Java | javac's tree, dumped by `config/translate/frontends/java/TreeDump.java` | A JDK |
| C# | Roslyn, through `config/translate/frontends/csharp/CsTreeDump.cs`, built by the SDK's own compiler (no project, no restore) | The .NET SDK |
| Python | CodeBreaker's own parser (CPython's `ast` shape) and a type inference that proves integer ranges | Nothing to translate; the judge runs CPython |
| .NET assemblies | ILSpy's ILAst lowered into L2 (`dotnet/cil`, see [.NET](dotnet.md)) | Nothing |
| A native program | The decompiler's engine, asked for L2 (`CB_L2=1`) | Nothing |

The first four are the registered front ends. Source that a toolchain will not accept (half-decompiled code, missing libraries) is
not translated.

## Back ends

Each target has one **emitter** (declarations, statements, expressions, idioms) and a **rule set** per source language (what the
source's arithmetic, strings, collection order and construction mean in the target, and which runtime holds the rest).

Front ends and back ends are registered in `subsystems/Language/src/registry.cpp` and
`subsystems/Language/src/backends/registration.cpp`. A route exists only when both are registered, so there is no hand-kept table of
pairs. Converting one file also needs a runner in `subsystems/Verify/src/translate/translate_file.cpp`.

| Target | Emitter | Takes |
|---|---|---|
| C (C11) | `backends/c_java`; `rules/csharp_java` for C# and Python | Java, C#, Python |
| C++03 | `java/cpp03`, the Java lane's Xbox 360 writer (it writes with the Java front end's types) | Java |
| C++17 | `backends/cpp17_tree` (Java, Python); `backends/csharp_cpp17` | Java, Python, C# |
| C# | ILSpy's syntax builder over L2 (`dotnet/decompiler/csharp`) | C#, Java, C |
| Java | `backends/java` (C and C++); `backends/java_l2` | C, C#, Python |
| Go, Rust | `go_emit`, `rust_emit` | Java, C, C# |
| Pascal, VB.NET, Objective-C, Swift, D | One `*_l2` emitter each | Java, C#, C |
| Fortran, Ada, Zig | `proc_l2`, one emitter with a dialect each | Java, C#, C |
| Kotlin, Scala | `kotlin_l2`, `scala_l2` | Java, C# |
| F#, VB6 | `fsharp_l2`, `vb6_l2` | C#, C |

Rule sets that restate one language in another's shape: `rules/csharp_java` (C# as Java-shaped L2), `rules/java_csharp` (Java as
.NET), `rules/python_java` (Python as Java), `rules/c_csharp` (C as a static C# class, with `unsafe` code where it has pointers).

## Rules every change follows

1. **Nothing that agreed may stop agreeing** or stop compiling.
2. **Behaviour, not text.** Output may change shape freely. What it does is checked by running it.
3. **One tree.** No back end reads source text and no front end knows a target.
4. **The core names no program.** What knows a particular program (Minecraft's `Block`, say) lives in a project profile.
5. **Honest gaps.** What cannot be translated faithfully is refused with its reason, or listed. Nothing is dropped silently. A
   function a back end declines may be written as its signature and a body that throws, and listed (Java's `CBJ-GAP`).
6. **Work on trees, never on lines.** Text rewriting survives only in the Java lane, where a token rename must also reach
   hand-written platform code.

The output is **faithful** always (where the target cannot say something, a small emulation in its runtime does it) and
**idiomatic** where a pass can prove that form equivalent.

## Passes, runtimes and memory

- **Passes** are written once, on the tree (`subsystems/Language.L2/src`): `desugar` (for-each, switch expressions, string switches,
  `instanceof` patterns into core statements, for targets such as C and C++03), `rewrite` (in-place tree rewriting) and `ir_index`.
  Decisions about null, construction, ownership and static order are made in the back ends.
- **Runtimes** hold the source language's library in the target: `config/translate/runtime/` (C, C++17, Go, Rust and the rest) and
  `config/translate/dotnet/runtime/` (Java's library for C#). Where the target has the same thing with exactly the same meaning it is
  used; otherwise a thin layer, checked by the judge.

### Memory

| Source | Target | How |
|---|---|---|
| Java, C#, Python | C | The runtime's conservative mark-and-sweep collector (`jrt.c`), on Windows and Linux; elsewhere nothing is collected |
| Java, C# | C++17 | `std::shared_ptr`. Java gets a cycle collector when its classes can form a cycle. C# gets none: a cycle is never freed |
| Java | C++03 (consoles) | Ownership inference, with reference counting where it cannot decide |
| C, C++ | Managed targets | Disciplined pointers become references; everything else lives in an emulated memory |

The Java lane's PC build has its own collector: [memory in converted programs](../guides/java.md#memory-in-converted-programs).

## Project profiles

Everything that knows one program sits behind a **project profile** (`subsystems/Java/src/projects`): console passes, overlays, hand
fixes, name lists and stand-ins for libraries a program shipped modified. A project is found by its `manifest.json`, read as data,
and only then loaded. Minecraft's is `projects/minecraft`; the default is generic. See the [Java guide](../guides/java.md).

## The judge for every pair

A translation is never reported as good unless both programs were run and did the same: standard output and exit code.

| Judge | Pair | Default corpus or note |
|---|---|---|
| `judge-cs-cpp [--cxx gcc\|clang\|msvc\|PATH] [--l2] [--keep] [--work DIR] [FILE\|DIR ...]` | C# to C++17 | `tools/tests/translate/corpus/csharp` |
| `judge-py-cpp [--cxx ...] [FILE.py ...]` | Python to C++17 | `tools/tests/translate/corpus/python`; compares the JSON answer of each zero-argument `run_*` function with CPython's |
| `judge-c-java roundtrip [FILE.java ...]` | Java to C++03 to Java | The Java lane's fixture classes, judged on the JVM |
| `translate conform` | Every back end | [The conformance suite](languages.md#part-2-the-conformance-suite) |
| `convert FILE --to LANG` | One source file | The same steps on one file; a translation that does not agree is not kept |

`check --java`, `--cs` and `--py` reach the first three. The Java corpus (Minecraft Alpha and Beta, and the programs under
`tools/tests/translate/fixtures/java_modern`) is judged class by class beside the JVM
(`subsystems/Language.Java/include/translate/javajudge.hpp`). Round trips are judged too: A to B to A must still match A.

## Java to C++03 and C++17

The Java lane reads Java through javac's typed tree, and every method body, constructor and initialiser reaches the back ends
through L2.

- **C++03** (`java/cpp03`) is the Xbox 360 lane's writer. A construct it declines becomes a `CBJ-GAP`: the body throws.
- **C++17** (`backends/cpp17_tree`, rule sets `java.cpp` and `python.cpp`, Java's object model in `jmodel.cpp`) serves every front
  end and writes a whole program against `config/translate/runtime/cpp17/jrt.hpp`.

How the C++17 output is shaped:

- **References** are `std::shared_ptr`. Classes whose fields can form a cycle are listed at the top of the output.
- **Construction:** records and final classes that never hand `this` out get real constructors. The rest get two-phase construction
  as the JVM does it, so a virtual call in a constructor reaches the override.
- **Lambdas and method references** are C++ lambdas held through the interface; for-each is a range-for; a switch expression is an
  immediately invoked lambda.
- **Statics and generics:** static fields are `static inline` with Java's lazy class initialisation; generics are erased with checked
  casts back.
- **Library:** `Optional` is `std::optional`, streams are lazy, and Java's own `HashMap` table keeps Java's iteration order.
- **Arithmetic is kept:** wrapping ints, masked shifts, division that throws on zero, saturating double-to-int, UTF-16 strings, and
  left-to-right operand order (through temporaries).

Measured 2026-10-31, not repeated: Minecraft Alpha on both C++ back ends, 161 classes alike and none different (297 run nothing
comparable); five modern Java programs alike as whole C++17 programs (37 methods, 635 cases). Current results on the conformance
programs are in the [scoreboard](languages.md#scoreboard).

## Java as C

`backends/c_java` writes a whole Java program as C11 on `config/translate/runtime/c` (`jrt.h`, `jrt.c`): one header and one source
per Java class, with Java's names and package folders, each compiled on its own.

- **A class** is a struct whose first member is its superclass's struct, so a pointer to it is a pointer to each base.
- **Virtual methods** go through a function table whose prefix is each base's; interface methods through per-class tables (itabs).
- **Lambdas and method references** are closure records holding the captured values.
- **Construction:** `X_init_N` runs after allocation (fields zero first), `X_new_N` allocates; a static initialiser runs on first use.
- **Exceptions** are `setjmp` and `longjmp` through a handler chain; locals of a function with a `try` are `volatile`.
- **Integers and maps** keep Java's semantics (`-fwrapv`, masked shifts, throwing division) and `HashMap` order.

> [!NOTE]
> With 64-bit MinGW, GCC's `setjmp` recorded the frame's address and `longjmp` then unwound the stack to it, which crashed (72 of
> 720 runs, all with GCC `-O1`). `jrt.h` records no frame there, because C needs no unwinding. `translate.c_java.exceptions` runs a
> Java program's C repeatedly to keep this fixed.

## C and C++ as Java

`backends/java` (with `java_objects`, `java_libc` and the runtime under `config/translate/backends/java_runtime/crt`) writes a C or
C++ program as Java 17. The clang front end lowers the program's own files and the headers beside them to one unit, and a pointer
analysis picks the tier for each program.

- **Idiomatic,** when every pointer is disciplined (it names a whole struct or an array it indexes; no pointer arithmetic, no casts
  between pointer types, no unions, no address of a scalar). Structs and classes become Java classes, an array a Java array, a scalar
  whose address is taken a one-element array, `malloc` becomes `new`, function pointers become functional interfaces.
- **Faithful,** otherwise. Everything reachable through a pointer lives in `crt.Mem`, a little-endian byte array. An address is an
  `int` into it and a struct is laid out as the source's compiler laid it out, so unions, punning, pointer arithmetic and `sizeof`
  mean what they meant.

Both tiers share C's arithmetic on Java types (unsigned operations written out) and C's library (`crt.LibC`: `printf` with C's own
formatting, string and memory functions, MSVC's `rand`). `goto` is structured where it nests. A function that cannot be written gets
a body that throws, and a program whose run reaches it is refused. What is not written yet is listed in
[Languages](languages.md#c-and-java).

Measured 2026-10-31 by a judge since retired, not measured again: 184 of 187 judged C programs equivalent (161 idiomatic, 23
faithful), 3 refused and none divergent; 7 of 9 C++ programs equivalent, the other 2 refused as intended (the C++ standard library
and RAII). The C++ programs are in `subsystems/Language/tests/frontends/clang/testdata/cpp`.

## C# to C++17

`backends/csharp_cpp17` writes a C# program (`Unit.lang = "csharp"`) as one C++17 unit against
`config/translate/runtime/cpp17/csrt.hpp`. It carries C#'s rules itself; the shared C++17 back end declines C# units. What it
declines and where it departs from C# is in [Languages](languages.md#c17).

**Object model.**

- A class is a struct held through `cs::Ref<T>` (`std::shared_ptr`) deriving virtually from `cs::Object`, so interfaces are structs
  too. `is`, `as` and casts are `dynamic_pointer_cast`; an invalid cast throws `InvalidCastException`.
- A struct is a C++ value; an enum an `enum class` with a generated name table; a delegate a `std::function`; a nullable value type a
  `std::optional<T>`; a record a class with value `Equals`, `==`, `GetHashCode` and `ToString`.
- A property is a backing field plus `get_X` and `set_X`; an indexer `get_Item` and `set_Item`. A generic class or method is a
  template with member bodies out of line after every class.
- Static state is defined after the classes, and a static constructor runs when its class is first used.
- Locals a lambda captures are held through a `shared_ptr`, so lambda and function share one variable, as in C#.

**Semantics the runtime carries.** Strings are UTF-16 (`cs::String`, null kept apart from empty), written as UTF-8. `int` arithmetic
wraps (`-fwrapv`), shifts mask their count, `/` and `%` throw `DivideByZeroException`, `checked` arithmetic throws. Doubles convert
and print as .NET does. Operands that both do something are evaluated left to right. `try`, `finally`, `using` and `lock` are C++
exceptions and scope guards; an uncaught exception ends the program with .NET's exit code. The library holds `Console`, `Math`,
`Char`, `String`, `StringBuilder`, `List<T>`, `Dictionary<K,V>`, one and two dimensional arrays, the exception classes and lazy LINQ.

**Language features.** Each is a front-end lowering into L2 and a back-end form, never a pair of languages.

| Feature | In L2 | C++17 form |
|---|---|---|
| `yield return`, `yield break` | Method mod `iterator`, `YieldReturn`, `YieldBreak` | A stackful coroutine, `cs::generate<T>` |
| `async`, `await`, `Task` | Mod `async`, `Await` | The same coroutine under a scheduler with a virtual clock |
| Switch over patterns | An `If` chain over one read of the value | `if / else if` |
| Query expressions, anonymous types | The calls Roslyn makes; generated classes | Lazy LINQ in `csrt.hpp` |
| Nullable arithmetic | Lifted operators written out | `std::optional<T>` |

**Why a coroutine and not a state machine:** C++17 has no `co_await` or generator type, and a state machine written with gotos cannot
jump into a `try` block, which is where C# puts `yield return`. `cs::Coroutine` runs a body on a thread of its own and hands control
back and forth with its caller, one side at a time, so nothing runs in parallel. Dropping a sequence early unwinds the body through
its `finally` blocks, as `Dispose()` does. Timers run on the virtual clock (`Task.Delay(30)` costs no real time); `.Result`,
`.Wait()` and `GetResult()` run the scheduler. Threads, `ConfigureAwait`, `SynchronizationContext`, `Task.WhenAny` and cancellation
tokens are not modelled.

**Results.** 2026-11-15: all 23 programs of `tools/tests/translate/corpus/csharp` (10), `csharp_cpp` (2) and `csharp_features` (11)
agreed with .NET 9 under g++ 15, clang 22 and MSVC 14.51, and the 11 feature programs also round-tripped through the C# back end.
Not repeated here; the tests `translate.judge_cs_cpp.*` keep them. Each program is named for what it exercises.

## Python to C++17

The C++17 back end's Python rules (`cpp17_tree/python.cpp`, runtime `py.hpp`) write `int64_t` where the front end proved the range,
floor division and modulo with Python's signs, UTF-8 `str` and `bytes`, dict insertion order and value records. A function with
`yield` becomes `py::generate<T>` on the same coroutine as C#'s (`coro.hpp`). `async def`, `yield from`, a bare `yield` and `async`
comprehensions are refused. `judge-py-cpp` proves a module through its `run_*` functions.

## Adding a language

A language is added as a kit: a front end, a back end with a rule set per source language it can write, its library (in L2 where
possible, with a thin native layer per target), a judge adapter and a corpus.

1. Write the front end and register it (`register_<lang>_front_end`, its extensions and tool), or the back end (an emitter and a
   `RuleSet` per source language). Add the registration to the one list in `subsystems/Language/src/registry.cpp`.
2. Add its `Adapter` (target, source language, tools, a function that writes, builds and runs) to
   `subsystems/Verify/src/translate/conform_adapters.cpp`. It shows in the matrix as `not-wired` until then.
3. Add corpus programs, one feature each ([how](languages.md#add-a-construct)).
4. For `convert FILE --to LANG`, set `file_level = true` on its rule set and add a runner in
   `subsystems/Verify/src/translate/translate_file.cpp`. The window, `convert --languages` and the SDK's `cb/translate.h` pick it up.
5. To name a native program's original language, add lines to `config/knowledge/language/signatures.txt` (a `backend` line says
   which target it comes back as).

## The capability API

A window or command line never holds a table of language pairs. It asks `subsystems/Verify/include/translate/capability.hpp`:

```cpp
capability::targets_for_file("Bank.cs")        // a source file, by its language
capability::targets_for_decompiled("c")        // a program whose decompiled output is C ("" : it comes back as assembly)
capability::targets()                          // no input yet
    // -> [{id "original", name "Original", supported, reason, proof}, {"cpp17", "C++17", ...}, ...]
```

The answers come from the registry (languages, file-level routes with their judge and proof) and the tools each route needs, found
once per process. A target that is not supported says why, in this order: no back end, no path from the source, or a missing tool.
`Original` is a program's own decompiled source and is refused for source code.

`translate_file.hpp` runs a path on one file with the judge's own steps. Only `Agrees` succeeds: otherwise the conversion fails and
leaves nothing.
