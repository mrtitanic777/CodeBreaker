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

## 3 Detecting the original language of a native program (2026-11-29)

`formats/language` (`language::detect(file)`) says what a binary was written in, from the marks the compiler and its runtime leave: a confidence per
language, the marks each rests on, and where the file names its functions, the functions by language (`parts`). The marks are text, in
`config/knowledge/language/signatures.txt` (built into `cb_formats`); a language is added with lines, not code. It runs on every file `describe` meets: one container read (PE, NE,
ELF, Mach-O, class file, XEX, XBE, COFF, archives) and one multi-pattern scan, about 7 ms a megabyte; a file beyond 48 MB is scanned at its head and its tail.

What tells which:

- MSVC C against C++: the PE Rich header counts the objects each front end made (`0x104` C, `0x105` C++, in the linker's own build), so a C++ program with C files shows both
  and a C++ one shows only itself; beyond it the C++ runtime DLL, `__CxxFrameHandler`, RTTI type names (counted: the static C runtime carries three), `@@` mangling.
  clang-cl and MinGW leave no Rich header: libstdc++/libc++, `__cxa_*`, Itanium names, the `GCC:` note. C++ marks subsume the C runtime's (a mark flagged `!` is the language's own and is kept beside).
- Borland and Delphi (the `CODE`/`DATA` sections, the TObject RTTI as Pascal strings, the Delphi RTL registry key), Free Pascal (`FPC_`, `.fpc`), Visual Basic 5/6 (`msvbvm*`), Watcom, Go (the build-info
  header and the function-table header in its 16 forms), Rust (`/rustc/` paths, panic texts, legacy and v0 names), Swift and Objective-C sections, D, Fortran runtimes, Ada, Nim, Zig,
  bundled Python, the .NET languages by what their assemblies carry (`FSharp.Core`, `Microsoft.VisualBasic`, `<CrtImplementationDetails>`), the JVM's by the class file (version; Kotlin, Scala, Groovy, Clojure by their annotations),
  Xbox and Xbox 360 titles (C++ by the XDK).

Where it is shown: `describe` (`language`), `triage` (the candidates with evidence, the functions by language), `convert` (`Language: Written in C++ (MSVC): ...`). The sentence follows the back end: a language with a back end
the translator has for native programs says it comes back as that; any other says plainly that the back end is not wired yet and the program comes back as C (today the only one for native programs). A program detected as
Delphi will report the Pascal back end the day a native-to-Pascal path exists (`backend | pascal | * | pascal` is already in the table).

Measured on binaries built here (MSVC 2017 and 2026, clang-cl, MinGW, rustc, javac, the .NET compilers) and on installed software: every C, C++, Go, Rust, Delphi, C++Builder and .NET program read as what it is; C++ with C files showed
both (`msvc_mixed.exe`: C++ 99%, also C 70%; RustDesk's `librustdesk.dll`: C++, Rust and C, 47 C++ and 922 C objects). Honest gaps: a stripped, unmarked file is "not established" (clang-built PuTTY, small Win95 DLLs);
no VB6, Watcom, Borland C++, Swift, Objective-C, D, Fortran, Kotlin or Scala binary was at hand, so those rules are proved on made-up files only; a jar is not opened; newer Rich product ids are not mapped.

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

### Where it stands (2026-11-29)

`decompile/cpp_l2` makes the class model from the run-time type information and the engine's L2 of each function: classes with their
bases (a base no complete object made a table for is declared from the derived class's table for it), virtual functions in table order
(`vf<slot>`, the introducing class's name added where a second base uses the slot), data members at their offsets (padding where the
layout needs it; an access that does not fit stays a read of the object's bytes), constructors with their bases' constructors as the
initialiser list, destructors (the deleting wrapper is the compiler's: its flag test and delete go, a destructor with a base's inlined
is cut at the store of the base's table), overrides of a second base's functions (reached through a thunk, or written for the base's
`this`), `new` and `delete`, the runtime's `dynamic_cast`, virtual calls (`cb_vcall<R>(object, slot, ...)` where the class of the
object is not known), strings and globals read from the image, `printf` and the other runtime functions by name, the stack cookie
dropped. `Unit.lang "cpp"` carries it; `translate/backends/cpp17_tree/native` writes it. `CB_CPP_TEXT=1` keeps the old text route;
`CB_CPP_L2_TRACE=1` says what each function became.

Measured by `engine.native_cpp.*` (each program decompiled by `convert`, compiled with Visual C++, run beside the original), zoo.cpp:

| build | classes | members | compiles | same output |
|---|---|---|---|---|
| x64 /Od | 5 | 19 | yes | yes |
| x64 /O2 | 5 | 19 | yes | yes |
| x86 /Od | 5 | 19 | yes | yes |
| x86 /O2 | 5 | 19 | yes | yes |

Exceptions: catches.cpp (virtual classes thrown and caught by reference and by value) comes back as `try { } catch (T& e) { }` and `throw` in all four builds, compiled and run the same (`engine.native_cpp.exceptions_...`): the unwinding tables (x86 FH3, x64 FH4) say which statements are in a try block, the handlers' funclets become the catch blocks.

std::string and std::vector: identified by signature, not decompiled. `config/symbols/runtime_signatures.json` holds the rows of a probe program compiled by the same Visual C++ toolset ("Visual C++ 14.51 x64/x86 /Od: C++ library templates"); a thin wrapper that looks like others' is told by what it calls (a row's name reads `name -> callee @offset`). `config/symbols/std_calls.txt` says how each identified function is written (decorated name, a tab, the C++ with `$n` the arguments). strings.cpp (greet, total, main) at /Od, x64 and x86: compiles and prints what the original prints (`engine.native_cpp.std_string_and_vector_...`).

| build | zoo | catches | strings |
|---|---|---|---|
| x64 /Od | yes | yes | yes |
| x64 /O2 | yes | yes | not yet |
| x86 /Od | yes | yes | yes |
| x86 /O2 | yes | yes | not yet |

What is left: /O2 inlines the string and vector members (small-string and growth sequences read as plain code; they need an idiom matcher in L2), so strings and errors.cpp are not done there; classes with no virtual function have no run-time type information (errors.cpp's Ledger and Guard come back as free functions); templates; the sizes of the classes (taken from the layout the code reads). Known: the x86 main of a program with a stack cookie returns the cookie check's value as its exit code.

### Every function, and one decision (2026-11-29, second session)

A program written in C++ comes back as a `.cpp` whatever its size, with every function of it. Three pieces:

- **One decision** (`decompile/cpp_program::written_in_cpp`, over `symbols::cpp_classes::x64::written_in_cpp`: run-time type information, imports of the C++ runtime -- MSVCP*.dll, `__CxxFrameHandler*`,
  `_CxxThrowException` -- or a decorated name; for x86 also the x86 classes). The lane (`Decompiler::as_c`, x64 and x86) and convert's Language line (`cv_has_native_classes`) both call it; the 100-function guard
  (`lanes_unit_holds_program`, `Stats::dropped_free`), the 400-function approximation and `CB_CPP_STD` are gone. A C program has none of these and stays C (`engine.native_cpp.a_c_program_stays_c`).
- **Every function written, with a body that works.** `cpp_l2` keeps every free function that is not the runtime's or the start-up code's, with its C text in `MethodDecl::text`; `Stats::written` / `Stats::omitted` say what
  became of each. The writer (`native.cpp`) puts the conversions C++ needs where the engine's types leave a number and a pointer, or two kinds of pointer, to meet (`cb_cast<T>(x)`: a pointer from a number, a number from
  a pointer, one pointer from another; a dereference of a number; a comparison or a bit operation on a pointer through `cb_num`; a call through an address held in a variable as a call of any arguments; a bare `return;`
  of a function that gives a value runs off its end, as the engine's register does; the decompiler's `bool` is a byte), declares what the code names that nothing in the program declares (an import, `MXCSR`: in `namespace cbx`,
  `extern "C"`; a 32-bit import `__stdcall` with its arity so it links), and defines the engine's helpers (`LOCK`, `CARRY4`, `SUB84`, `ZEXT48`, `CONCAT44`). What C++ still refuses goes down, one tier at a time, by the compiler's
  word (`decompile/cpp_check`: Visual C++ `/Zs` for the target, else clang++; the C++ and the companion read at the same time, each in parts of about 2,500 lines side by side, since a compiler stops after a hundred errors per
  unit; an error inside a template is charged to the function its `see reference` note names):
  1. typed C++ (members and free functions);
  2. **the companion C unit** `<name>_c.c`, the same typed tree written as C (`c_mode_` of the writer; no header: its own typedefs; shares the globals, `extern "C"`); the C++ declares every free function `extern "C"` once a
     companion exists, so what is C++ calls the C and the C calls the C++ (a member cannot be called from C: such a function is the next tier);
  3. the decompiler's own C text, in the companion behind `#ifdef CB_RAW_C` ("kept raw": the body is real and in the program, but not built -- the class to bring to zero). The program is linked whole: a function kept raw, a
     processor instruction the engine names as a function (`cpuid`), and library code the program carries that the unit does not hold (std's internals) resolve through `/ALTERNATENAME` to `cb_raw_missing`, which says so and
     aborts if it is ever reached; a symbol the linker finds is left to it.
  No `std::abort` stands for a body. `AsC::written` counts both units, `AsC::kept_as_c` (tiers 2 and 3) and `AsC::kept_raw` (tier 3) say how many. The verdict is kept (`<scratch>/cpp_check/tiers-<hash of the first text>.txt`), so
  an unchanged program is not compiled again; `CB_CPP_CHECK=0`: no compiler is run (nothing moves down).
- **Pinned.** `engine.native_cpp.every_function_of_the_program_is_in_the_c_plus_plus` (zoo, catches, strings, errors in x64 and x86, and msvc2017_mixed.exe, a 1,400-function program of the formats corpus): the output is C++,
  and no function the engine decompiled is "unaccounted" (`AsC::written`, `AsC::omitted`, `AsC::kept_as_c`, `AsC::kept_raw`).

Measured (the snapshot build; "kept as C" = the companion's functions, of which "raw" are tier 3): zoo, catches and strings (x64 and x86; zoo and catches at /O2 too; strings at /Od) compile with the companion linked
beside the C++ and behave the same as the originals (`engine.native_cpp.*`). Functions written / kept as C / raw: zoo x64 /Od 58 / 0 / 0, zoo x86 /O2 63 / 4 / 3, strings x64 /Od 55 / 0 / 0, strings x86 /Od 61 / 5 / 4,
msvc2017_mixed (x86, 1,406 functions) 917 written / 10 kept as C / 1 raw (was 1,400 / 55 / 18: the C runtime's 489 functions are identified by signature and called by name, they are no longer written), Sea of Thieves'
launcher (6,312 functions) 67 in the companion and 22 raw (was 347 and 131; 89 kept as C of 478; the C++ and the companion both compile with Visual C++ `/Zs`; 5 rounds, 2 min 24 s with the engine's decompile cached).
What took them down: a member read through the structure the program writes (a name's first version is the one printed, so the expression's own record is no guide), an implicit conversion between a number and a pointer
written out, `true` and `false` in C, a math or string function of the library no longer taken for an instruction; then (third session) the C runtime of an x86 program identified, not decompiled
(`identify --learn` of Visual C++ 14.16's libvcruntime, libcmt, msvcrt and the Universal CRT's libucrt for x86: 3,489 rows; an identified function of those libraries is named as the library names it and called by name; the compiler's
own helpers, `_allmul` and the like, stay written), a call of a C library function by name (strchr, memchr, memcmp, atexit ...) giving each argument the kind it is (an address, a string, a function) and the ones the engine saw no
register for as 0, the headers of the library types a program throws and catches, the processor's vector registers (below), globals as their declaration says, a null pointer against a number is that number's 0, a pointer taken
from a number or from a pointer of another kind is the difference of the addresses, `INFINITY`, and the pieces of a structure or a floating-point number (`x._0_4_`) read and stored by their bytes.

The processor's vector registers and instructions (`translate/backends/cpp17_tree/native_vector.*`): a 16- or 32-byte array of unknown bytes is `cb_bytes<N>` (a value: copied, passed, returned; whole-value
shifts, bit operations, `+ - *` as one number; its pieces; a constant of the image such as `axRam...` is a global of that type with all its bytes, `cb_bytes_of<16>(lo, hi)`), 9- to 64-byte unknown values
are `cb_bytes<N>` too (an 80-bit x87 number converts to and from a double by its format), the engine's `SUBnm`, `ZEXTnm`, `SEXTnm` and `CONCATnm` of more than 8 bytes are written over them, and each instruction the engine names as a
function (336 forms: the SSE to SSE4.2, SSSE3 and AVX/AVX2 integer and floating-point operations, `pshuflw`, `psllw`, `packssdw`, `pcmpistri` ...; `cpuid*` returns the address of four words in the order the description reads them,
`rdtsc`) is an inline function over the `<immintrin.h>` intrinsic, an immediate a template argument (`pshuflw<0x1b>(a, b)`). `engine.native_vector.*` compiles all of them in one probe program, calls each on random registers
and compares the bytes with the emulator's implementation of the same instruction (`emulate/cpu/pcode_ops_x86`, which is held to Unicorn's): 2,860 calls, none differs; the estimates (`rcpps`, `rsqrtps`) are not compared
(the processors differ in their low bits). The emulator reads a shift count of 16 bytes whose upper quadword is not zero as a count of 2^64 (the processor reads the lower quadword only); the test gives it counts of the lower
quadword. A 16/32-byte array is the register everywhere in C++; one of another size is an array (the program takes the address of such buffers, a `std::string`'s storage, and a struct would not decay) unless the function
assigns an array of unknown bytes or makes one from a number (`xunknown1 [8]` for a value, `ZEXT1664`): in that function every such array of 2 to 64 bytes is `cb_bytes<N>`. What a variable is, is what it is declared (a global, an element of
a variable), a pointer moved by a number is its kind of pointer, the address of a place is a pointer to what the place is, a number into a place that is a pointer is converted, pointers of unlike kinds in an order are numbers.
`CB_CPP_CHECK_KEEP=<dir>` writes `raw_reasons.txt` (why a function is kept as the decompiler's text) and `moved_reasons.txt` (what Visual C++ said of the first error of each function that left C++).
What is left raw (2026-11-29, fourth session): the launcher 0 (was 22) and kept as C 13 (was 89; `convert` now prints "N written as C++, M of them kept as C, K raw"); msvc2017_mixed 3 kept as C and 0 raw: the Universal CRT's x87 `pow` (`sub_01057D`) is identified by a row learned from the program (`identify --learn-function "WHAT;FILE;RVA;SIZE;NAME"`), its name proved by `engine.ucrt_pow` (runs it on Unicorn against the C library's pow). The engine now keeps a register that is read before a call as well as passed to it as an argument when a sibling call of the function passes it (`FuncCallSpecs::siblingTakesTrial`: the tolower case); the float arguments in XMM0 (`sin`, `round`: the register is assembled from pieces `AncestorRealistic` takes for unrealistic) are still lost. The launcher's 13 are C-only calls (`tolower()`, `sin()`, `round()` where the engine lost the argument register: C accepts them, C++ does not; the arguments are the engine's to find), a few numbers where the engine's types say pointer, and one call whose argument the engine typed another way (`moved_reasons.txt` of a `CB_CPP_CHECK_KEEP` run lists them with the compiler's word, now also for the functions the writer moved itself). Fixed this session: (&g)[i] and a member's elements typed as declared, parameters as declared, a register against memory or a bigger register (`cb_load`, `cb_store`), a goto into a try (flag + label before the try), nullptr / pointer / float / function conversions in `cb_cast`, a for with an empty part, the dropped stack-cookie call's value, vpminuq/vpmaskmovd/vperm2f128/vperm2i128. The emulator's vector shift count is the lower quadword only (fixed, with a test). errors.cpp (classes without virtuals) compiles and does not behave the same yet (open item 3). Open, in order: the XMM0 arguments above and the rest of the launcher's 13 kept as C (item 1), the /O2 idiom pass for std::string / std::vector (item 2), classes without virtuals grouped by `this` (item 3). Proof scripts: `work/l2-native-cpp/full.sh` (sync, build the default cb_tests and the area targets, suites, launcher, e2e).

### Hand-over: native C++ (2026-11-29)

Open, in this order:
1. Bring "kept raw" to zero (launcher 22, msvc2017_mixed 1; was 131 and 18), and the functions kept as C down (launcher 89, was 478; msvc2017_mixed 10, was 55). The Sea of Thieves session's `c_text_x64` machinery (`as_cpp_function`,
   the C++ header of `compilable_x64`) was looked at and not wired in: its header reads globals and imports at the original image's absolute addresses (it builds beside the original), so a standalone program built from it would read
   the wrong memory, silently. Done: the x86 C runtime by signature, the vector registers and instructions as intrinsics (above), the small classes that were 71 of the launcher's raw ones. What is left, from `raw_reasons.txt` and
   `moved_reasons.txt` of a `CB_CPP_CHECK_KEEP` run (a tool to see each function's C++ errors alone: compile `round0.cpp`'s header and the function in its own file with `cl /Zs`): arrays of unknown bytes of 8, 64 ... as values (a per-variable
   decision: a buffer whose address is taken stays an array), an array cast or assignment (`(uint8_t [8])x`), a `try` in C (stays C++: find why the C++ refuses them), a `goto` into a `try` scope, a number stored into a pointer
   member through several levels, `static_cast` of a pointer element to a number, a global that is read as an array (`(&g)[i]`), members called from C (an `extern "C"` shim per member), the 16/32-byte instructions of functions that
   stayed C for another reason (once that is gone the instruction is C++). Unidentified x87 helpers of a UCRT of another version (`sub_01057D` of msvc2017_mixed): the signatures of that SDK's libucrt are the way.
2. /O2: the string/vector members are inlined (the /O2 probe `probe/build_probe_o2.cmd` identifies 4-6 functions only; do not commit its rows, knowledge.* pins the counts). strings_x64_O2 compiles
   but does not behave the same: stack and return-address tricks of raw /O2 code. Needs an idiom pass in L2 that rewrites the small-string and growth sequences to std:: calls.
3. Classes without virtuals (no RTTI): group by the `this` register; then errors.cpp end to end on four builds (it compiles on x64 /Od and does not behave the same).

How to run: snapshot work/l2-native-cpp/snap (python work/sdk-inventory/snap_sync.py <snap> NONE_PATH; build with `work/l2-native-cpp/build.cmd <targets>` into `b`; copy `b/codebreaker.exe` to `snap/build/`; tests with `CB_CHECKOUT_ROOT=<snap>`);
`work/l2-native-cpp/e2e.ps1 -Cb <exe> -Names strings_x64_Od,...` decompiles, compiles with MSVC and compares output.
Flags: `CB_CPP_TEXT=1` old text route; `CB_CPP_CHECK=0` no compiler is run (nothing moves down a tier); `CB_CPP_CHECK_TRACE=1` each round's error count; `CB_CPP_CHECK_KEEP=<dir>` the first text, the compiler's log and the C unit the typed tree would make of every function that left C++ (`study_c.c`) with the writer's reasons; `CB_CPP_L2_TRACE=1|3|5|6|7|8` (6: library calls and "no way to write").
Data: `config/symbols/runtime_signatures.json` (probe rows by toolset; a thin wrapper's name reads `name -> callee @offset`), `config/symbols/std_calls.txt` (decorated name, tab, C++; `name|N` the form for a constant argument N).
Known: the x86 stack-cookie exit code is fixed only for main (`return 0`); `operator new` with a size the engine lost is written `operator new(0)`.

## 4.2 Pascal / Delphi (2026-11-29)

`translate/backends/pascal_l2` writes class-shaped L2 as Delphi-mode Object Pascal: one unit (`Prog.pas`: forward declarations, enumerations, records, interfaces, classes, then the bodies, the static
initialisers in `initialization`) and a program (`Main.lpr`). Rule sets, by `Unit.lang`: `java` (System.out, String, Math.abs, exceptions), `csharp` (Console, string, properties, unsigned integers, structs as records),
`c` (through `rules/c_csharp` first). It is registered (`pascal` in the registry and `capability` languages), has a conformance adapter (`translate conform --backends pascal`), and its cases are `skipped` until Free Pascal is installed.

Written: classes with virtual/override/abstract, interfaces (`{$INTERFACES CORBA}`: plain objects, no reference counting), constructors (overloaded, chained, field initialisers after the inherited call), static members, simple
enumerations (scoped), records (C# and C structs, copied on assignment), properties, dynamic and fixed arrays, strings, try/except/finally (nested), `case` for integers, characters and enumerations, loops, integer arithmetic that wraps as the source's does.
Refused, each with its reason: generics, lambdas and delegates, library types and members the table lacks, floating point in text, signed `>>`, a `for` whose body continues, labelled jumps, goto, a switch on strings or that falls through,
multi-dimensional arrays, varargs, operators and indexers a program defines, enums with data, a Java record, pattern variables, interface default and static methods, text that is not ASCII.

Status of the corpus (golden text only; nothing was compiled, since Free Pascal is not installed here): see the `translate.pascal_l2` tests. To prove it by running: Free Pascal 3.2.2 for Windows
(freepascal.org/download.html, or its SourceForge project "freepascal"; the `i386-win32` installer is about 70 MB and carries the x86_64 compiler; Lazarus is not needed), with `fpc.exe` on the PATH or in `CB_FPC`.

## 4.3 VB.NET and VB6 (2026-11-29)

**VB.NET** (`translate/backends/vbnet_l2`). VB.NET runs on the .NET a C# program does, so the emitter writes a C# program's library as it is (`System.Console.WriteLine`, `List(Of T)`, `String.Join`) and writes out what the languages do
differently: `\` for integer division, `Mod`, `AndAlso`/`OrElse`, `Is`/`IsNot`, `If(c, a, b)`, `Select Case`, `For Each`, `Implements I.m` on each interface member, `Shadows`, `Overrides`/`Overridable`/`MustOverride`,
`ParamArray`, `ByRef`, properties, structures, enumerations, delegates, lambdas, generics with constraints, `Try/Catch When/Finally`, `GoTo`; the conversions C# makes between the narrow integers (VB's arithmetic on a Byte stays a Byte: the operands are widened to the
result's type), a float cast truncates (`CInt` rounds), constants are folded here (VB rejects the overflow of one), arithmetic is unchecked (`-removeintchecks+`). Rule sets by `Unit.lang`: `csharp` as it is; `java` (System.out, String, Math,
exceptions as .NET's; a boolean in text is true/false; a double in text is declined: Java and .NET write it differently); `c` through `rules/c_csharp`. It is registered (`vbnet`), has conformance adapters, and is **proved by running**: the adapters
compile with the SDK's own Roslyn (`vbc.dll`, with a response file, no project and no restore, as the C# programs are with `csc.dll`) and run on the installed runtime.
Declined, each with its reason: operators and indexers a program defines, `init` accessors, records, events, iterators, async, checked arithmetic, pattern variables, switches that fall through, labelled jumps, a `for` that continues, Java's library
outside the table, interface default and static methods, method references. A VB.NET assembly the detector finds names the `vbnet` back end (`backend | vbnet | * | vbnet`); the .NET decompiler's output still goes through the C# back end only.

**VB6** (`translate/backends/vb6_l2`). VB6 has no inheritance, constructors with arguments, generics, lambdas, try/catch, operator overloading, unsigned or 64-bit integers, shifts or `continue`; what survives is the procedural core and plain value types:
the static members of one class as a module (`Module1.bas`), structs as `Type` (a Type cannot be passed `ByVal`: it is passed `ByRef` and copied on entry), `Long`/`Integer`/`Byte`/`Boolean`/`Single`/`Double`/`String`, arrays, If/Select/Do loops,
`Exit`, `GoTo`, a console writer over the Win32 API (`CbRt.bas`), a project file (`Program.vbp`, with the integer overflow checks removed so arithmetic wraps). `&&` and `||` are written only where the right side has no effect (VB6 has no short circuit), `?:` only where both
branches have none (`IIf` evaluates both). Registered as `vb6`; conformance adapters run it where `VB6.EXE` is installed (`CB_VB6`, or `C:/Program Files (x86)/Microsoft Visual Studio/VB98`) and say `skipped` otherwise.
**Not proved by running**: there is no VB6 compiler here. What proves it: Visual Basic 6.0 (Visual Studio 6.0 Professional or Enterprise, Service Pack 6; commercial, no longer sold: a licensed copy is needed) with `VB6.EXE /make`; the golden text and the reasons are held by `translate.vb6_l2`.
None of the conformance corpus's programs is procedural enough for it (the C ones stop at pointers in `rules/c_csharp`, the C# ones use classes); the golden is a hand-frozen procedural sample (`testdata/vb6/Sample.l2.json`).
The project file's overflow switch (`OverflowCheck=-1`) is written from memory of the .vbp format and is the first thing to check against a real VB6.

## 4.4 Objective-C and Swift (2026-11-29)

**Objective-C** (`translate/backends/objc_l2`). Objective-C is C with classes, so the emitter keeps C's own statements and operators (`for` that continues, `switch` that falls through, `goto`, `++` in an expression, `&&`, `?:`) and writes
what Objective-C adds: `@interface`/`@implementation` with public instance variables, `-` and `+` methods whose selectors are the name and `arg1:`, `arg2:` ..., `[recv sel:a arg1:b]`, `[[Foo alloc] initWithArg0:a arg1:b]` for `new`,
`[super ...]`, C structs for structs (value semantics), file-level statics for static fields, `main` calling the entry. Text is printf (a string is a `const char *`: literals and values formatted into the print); there is no String class to map.
Signed overflow wraps as the source's does under `-fwrapv`. Rule sets: csharp, java, c (through `rules/c_csharp`).
**Proved by running**: clang from the project's `toolchains/msys2` (MinGW clang with GNUstep's libobjc2) builds the output (`-fobjc-runtime=gnustep-2.0 -fuse-ld=lld -lobjc`) against a stand-in for `<Foundation/Foundation.h>` that gives
the root class `NSObject` (libobjc2 has none of its own; gnustep-base's did not start here), and the adapters run it. Where libobjc2 is absent the adapters type-check with `clang -fsyntax-only` and report `skipped`. The corpus programs
the emitter writes agree with the reference (`integer_overflow.c` and both `procedural` programs); the rest are refused with their reasons below.

**Swift** (`translate/backends/swift_l2`). Swift is stricter than its sources, so the emitter writes out what they leave implicit: wrapping operators (`&+ &- &*`), `Int64(x)` where the source widens by itself, `T(truncatingIfNeeded:)`
for a narrowing cast, a default value for every stored property, `override`, `inout`/`&` for ByRef, unlabelled parameters, `Foo!` for references so `nil` has a place, `default: break` on a switch, `print` with interpolation. Rule sets: csharp, java, c.
**Proved by running**: Swift for Windows 6.4.3 (the official swift.org installer, unpacked without admin into `toolchains/swift`: the WiX bundle's CABs carved out and extracted with 7-Zip and `msiexec /a`) builds the output with
`swiftc -sdk ... -Onone` under Visual Studio's linker environment, and the adapters run it. `integer_overflow.c` and both `procedural` programs agree (a parameter the body assigns is shadowed by a `var`; a literal under `~` needed its type written: `~UInt32(0)`; Swift would read `~0` as an `Int`).
Both write one-dimensional arrays of the primitive types as a reference (they are references in the sources: aliasing, passing and returning): Swift `final class CBArray<T> { var a: [T] }` (`arr.a[Int(i)]`, `Int32(arr.a.count)`, `for x in arr.a`), Objective-C a length and the elements in one allocation (`typedef struct { int length; T data[]; } CBArr_T` with `cb_new_T(n)` and `cb_lit_T(n, (T[]){...})`; a static array is set by a constructor function before `main`). Swift also holds a character as a `UInt16` (a literal is its code; text writes `Character(UnicodeScalar(UInt8(truncatingIfNeeded: c)))`), writes `a.equals(b)` as `==` and `s += n` as `s += String(n)`. Swift also writes a string concatenation as an interpolation wherever it stands (not only in a print), a struct's own initialisers (`init() {}` beside `init(_ x: ..)`, since an initialiser of its own removes the memberwise and the default one), `mutating` on a struct's method that changes its fields, a `var` copy of a struct parameter whose field the body changes (C# passes a copy), and arrays of structs (`CBArray<Pt>`, a value in each element). Proved by running: `recursion` and `arrays_basic` (Java) agree in both, `strings_basic`, `inheritance` (Java), `structs_basic` and `structs_by_value` (C#) in Swift.
Both decline, each with its reason: exceptions, arrays of objects and of arrays, floating point in text, interfaces/protocols, generics, lambdas, delegates, properties, enumerations, labelled jumps, library members outside the table; Swift also
a method that hides its base's (C#'s `new`), a `for` that continues, a switch that falls through, an assignment or increment whose value is used; Objective-C strings other than literals.
A Swift or Objective-C program the detector finds names the `swift`/`objc` back end (still "not wired yet" for binaries).

## 4.5 Kotlin and Scala (2026-11-29)

**Kotlin** (`translate/backends/kotlin_l2`). Java programs, and C# ones through `rules/csharp_java`, written as Kotlin for the JVM; Kotlin shares Java's library, so its calls are written as they are
(`System.out.println`, `Math.abs`). What Kotlin says differently is written out: a class is `open` (Java's methods are virtual), constructors are secondary constructors, a method that overrides one of
the program's (or `toString`, `equals`, `hashCode`) is `override`, statics live in a `companion object` (`@JvmStatic`), `new T(a)` is `T(a)`, `==` on references is `===`, the bit operators are `shl`, `shr`, `ushr`,
`and`, `or`, `xor`, `inv()`; no number is converted by Kotlin itself (an operand, argument, assigned or returned value is converted to the type Java gave it, a char is a number only through `.code`); a counted
`for` that does not assign its variable is `for (i in a until b)`, any other is a `while`; a parameter the body assigns is copied into a `var` of its name; a call that passes an array to a vararg is spread (`*a`).
**Refusals**: a null where Kotlin's types forbid it, anonymous and local classes, inner classes that reach their outer instance, try-with-resources, synchronized, a switch that falls through, an assignment used as a value (an increment is written: Kotlin's own `x++` and `++x`), a `continue` in a `for` that has an update, a labelled block that is not a loop, generics of the program, lambdas with statements, `String.split`, `String.indexOf` of a character code,
records and the C# the rule set does not carry (structs, delegates, `using`, unsigned integers, `String.Join`/`Compare`). **Proved by running**: kotlinc 2.4.21 (the project's `toolchains/kotlin`, found from the working
folder upwards; `CB_KOTLINC` or the PATH override it) builds the files with `-include-runtime` and the JVM runs `MainKt`. `translate conform --backend kotlin`: 11 agree (`inheritance`, `virtual_dispatch`,
`exceptions`, `integer_widths`, `integer_overflow`, `floating_point`, `varargs`, `globals`, `recursion`, `procedural` from Java, `nested_static` from C#), 23 are refused, none wrong, none fail to compile (the C# programs of the conformance corpus are all refused by the rule set or the
back end). `translate.kotlin_l2.*`: golden text (control, numbers, text, errors, shapes, calc, mix, names, zoo, bank), the conformance rows, and the C# programs of `tests/translate/corpus` built
with kotlinc and run beside the C# run (`the_csharp_programs_are_built_with_kotlinc_and_agree`: numbers, text, errors and shapes agree; control is refused: an array of objects made by size). **Run**: `codebreaker translate conform --backend kotlin
[--details]`; `CB_KEEP_SRC=<folder>` keeps the Kotlin written. **Detector**: a class file with `Lkotlin/Metadata;` or `kotlin/jvm/internal/Intrinsics` names the `kotlin` back end (`signatures.txt`).

**Scala** (`translate/backends/scala_l2`). Java programs, and C# ones through `rules/csharp_java`, written as Scala 3 for the JVM, one `Name.scala` for each top-level class. A class has one primary constructor (a class with several is
refused) whose parameters are named apart from the fields (`_x`) and whose body statements follow the field declarations; an interface is a `trait`; statics and nested classes live in the companion `object`
(`Outer.Inner`); `x++` is `x += 1`; a char is a number only through `.toInt`; `==` on references is `eq`; do-while is `while ({ body; cond }) ()`, a loop with a `break` or a `continue` is wrapped in
`scala.util.boundary` (both together are refused); a switch is `match`; a parameter the body assigns is copied into a `var`; an array passed to a vararg is spread (`a*`); a bare block after a call is
closed with `;` so Scala does not read it as an anonymous class body. **Refusals**: anonymous and inner classes, try-with-resources, synchronized, a falling-through switch, an assignment used as a value (an increment of a variable or field is a block that steps it and gives the old or new value),
several constructors, generics, lambdas with statements, labelled break/continue, a class named like a Scala type (`Unit`, `Int` ...), and the library members the rule set has no word for (`String.Compare`).
**Proved by running**: Scala 3.10.1 (the project's `toolchains/scala`; `CB_SCALAC` or the PATH override it; `-color:never`) compiles the files and the JVM runs the main object beside the Scala library jar.
`translate conform --backend scala`: 13 agree (`inheritance`, `exceptions`, `integer_widths`, `integer_overflow`, `floating_point`, `strings`, `arrays_dynamic`, `arrays_multidim`, `varargs`, `globals`, `recursion`,
`procedural` from Java, `nested_static` from C#), 21 are refused, none wrong, none fail to compile; `translate.scala_l2.*`: golden text and the C# programs of `tests/translate/corpus` built with scalac and run beside the C# run (`the_csharp_programs_are_built_with_scalac_and_agree`: numbers, text, errors
and shapes agree; control is refused: a for with both a break and a continue). **Run**:
`codebreaker translate conform --backend scala [--details]`; `CB_KEEP_SRC=<folder>` keeps the Scala written. **Detector**: a class file with `scala/reflect/ScalaSignature` (or `scala/Predef$`,
`ScalaInlineInfo`) names the `scala` back end (`signatures.txt`).

**Features, one corpus program each (2026-11-29).** The conformance corpus has programs that need one feature (`lambdas_basic`, `method_refs_basic`, `records_basic`, `generics_basic`,
`anonymous_class_basic`, `interface_default_basic`, `enums_basic`, `structs_basic`, in Java and C# where both apply), frozen with `translate conform --freeze`. Kotlin, Scala and F# write them as
follows (all proved with the real compilers; the corpus total is Kotlin 24 agree / 26 refused, Scala 26 / 24, F# 10 / 23, none wrong, none rejected by the compiler):
- **Enums** (Java: Kotlin, Scala; C#: F#): Kotlin `enum class` with a secondary constructor, a switch's labels qualified; Scala 3 `enum Name(_p: T) { case A extends Name(1) }` (a field that shares its name with a
  method is `f_name`); F# `type Color = | Red = 0`, `typeof<Color>`, `=` on enums, `Enum.GetValues` cast to the loop variable's type.
- **Anonymous classes** (Java): the members written one level in, Kotlin `object : Base(args) { override fun ... }`, Scala `new Base(args) { override def ... }`.
- **Generics**: `<T : Any>` (Kotlin), `[T]` (Scala), `<'T>` (F#), on classes, interfaces and methods. Not carried: a bound (the bounds of a Java type parameter are not in the L2, so a call on a value of a
  type parameter is refused; a C# constraint is refused).
- **Lambdas and method references**: Kotlin `Function<Int, Int> { x -> ... }` (the SAM constructor; a program interface is a `fun interface` when it has one abstract member and no super interface, any other is
  refused as a lambda target), Scala `((x) => ...)`, F# `System.Func<int, int>(fun (x: int) -> ...)` and a method group as `System.Func<int, int>(Program.Square)`. A block lambda ends in its value (a return
  elsewhere is refused; F# takes one statement); a local an F# lambda uses is a plain `let`, and one the program also assigns is refused (it needs a reference cell).
- **Records**: Kotlin and Scala write the methods javac makes (Point[x=1, y=2]); F# writes C#'s `Point { X = 1, Y = 2 }`, Equals and GetHashCode.
- **Structs** (F#): `[<Struct>]`, the constructor as a construction expression of the fields, a struct parameter the body changes copied into a `let mutable`.
- **Default and static interface methods** (Java): Kotlin and Scala write them as they are. F# cannot define a default interface method (C# `interface_default_basic` is refused).
**What is left** (each refusal has its reason in `translate conform --details`): a bound on a type parameter (Kotlin `T : Comparable<T>`, Scala `T <: Comparable[T]`: the L2 has to carry the bound); a lambda for an
interface with a super interface (Kotlin); a captured local the program assigns (F# `ref`); a block lambda of several statements (F#); `++n[0]` on an element (Scala); a switch that falls through, a labelled loop,
`String.split` and `String.indexOf(char code)` (Kotlin), a loop with both a break and a continue (Scala); C# programs through the rule set csharp that use `System.Func`, records, enums or `typeof` (the rule set has
no Java word for them: Kotlin and Scala take C# only where it restates as Java).
Build and proof: a snapshot build of `cb_tests` and `codebreaker`; `codebreaker translate conform --backend kotlin|scala|fsharp --details` (`--work <own folder>`; `CB_KEEP_SRC=<folder>` keeps the Kotlin and Scala written,
`CB_FSHARP_KEEP` the F#); run `cb_tests` from the checkout root (the Java lane wants `config/java` beside it); a golden is regenerated with `CB_KOTLIN_OUT` / `CB_SCALA_OUT=<testdata folder>`.

## 4.6 F# (2026-11-29)

**State.** `translate/backends/fsharp_l2` writes C# programs (and C ones through `rules/c_csharp`) as F# source, one `Program.fs`. F# runs on the .NET the C# does, so the library is the same
(`System.Console.WriteLine`, `List<T>.Add`, `s.ToUpper()`) and is written as it is. What F# does differently the emitter writes out: a `namespace rec`; classes with explicit constructors and
`val mutable` fields; statics in a companion type; `[<AllowNullLiteral>]` so null means what it does in C#; interface members through an `interface I with` that calls the public member; imperative
statements (`let mutable`, `<-`, `while`, `for ... in`, `match`, `try ... with`) with the jumps F# has no statement for (`return` that is not last, `break`, `continue`) carried by flags; every number
converted to the type C# gave it (F# never converts by itself); a parameter the body assigns copied into a `let mutable` of the same name first.

**Refusals** (each with its reason): structs, records, delegates and lambdas, events, operators, indexers, iterators and async, generics, `using`, goto and labels, a switch section that falls through,
checked arithmetic, pattern variables, library interfaces a class implements, an increment used as a value, ref/out/params; for C also unions, function pointers, goto, varargs, library functions with
no counterpart (`strlen`, `toupper`) and printf conversions with a width, a precision or a floating-point conversion.

**Proved by running.** The program is built with the SDK's own F# compiler (`dotnet <sdk>/FSharp/fsc.dll`, `FSharp.Core.dll`, the targeting pack's references: no project, no restore) and run on the installed
runtime (`backends/fsharp_build`). `translate conform --backend fsharp`: 4 agree (`virtual_dispatch` and `strings` from C#, `integer_overflow` and `procedural` from C), 22 are refused, none wrong, none
fail to compile. `translate.fsharp_l2.*` (control, numbers, text, errors, shapes built and run beside the C# program; the refusal; the suite's rows).

**Detector.** An F# assembly (`FSharp.Core`, the F# signature data) names the `fsharp` back end (`config/knowledge/language/signatures.txt`, `formats.language.the_back_end_is_said_plainly`); it is still
"not wired yet" for binaries.

**Run.** `codebreaker translate conform --backend fsharp [--details]`; `CB_FSHARP_KEEP=<folder>` keeps the F# written for each program. Toolchain: the .NET SDK already installed (nothing downloaded).

## 4.7 D, Fortran, Ada and Zig (2026-11-29)

**D** (`translate/backends/d_l2`). D is the closest of the four to Java and C#: classes with single inheritance, interfaces, `override`, `this(...)` with `super(...)`, structs, `try`/`catch`/`finally`, `switch` with `case a, b:`, `~` for
concatenation, `writeln`/`write`, `cast(T)`, arrays as `T[]` (`new T[](n)`, `[a, b]`, `.length`). A C# method is `final` unless it says `virtual`, `abstract` or `override` (D's methods are virtual by default). Text is built with `to!string`; a boolean in text is
`True`/`False` (C#) or `true`/`false` (Java). Rule sets: csharp, java, c.
**Fortran, Ada and Zig** (`translate/backends/proc_l2`, one emitter with a dialect each) write the static, class-free part: a module of functions and variables, the integer types (Zig also the unsigned ones), booleans, `if`/`while`/`for`/`do`,
`switch`, calls, recursion, text through print. Fortran 2008: `recursive function ... result(r_)`, `value` arguments, `do while`/`exit`/`cycle`, `select case`, `iand`/`ior`/`ieor`, `mod`; a conditional return is an `if` (`merge` evaluates both branches); `&&`/`||`
with an operand that can trap or call is declined (no short-circuit). Ada 2012: nested subprograms with forward declarations, `Integer`/`Long_Long_Integer` with the conversions Ada wants spelled out, `rem`, `and then`/`or else`, `case ... when others`,
an `Img` helper for `Put_Line`; `in` parameters the body assigns are copied. Zig: `+% -% *%` for wrapping, `@divTrunc`/`@rem`, `while (c) : (update)` (so `continue` runs the update), `switch ... else`, `@as`/`@truncate`/`@bitCast`, locals `var x = ...; _ = &x;`, and text
through `std.debug.print` with a format string built from the parts (Zig 0.17 writes it to the error stream; the adapter reads it from there).
All decline, each with its reason: interfaces, structs, arrays of objects, characters, floating point, enumerations, generics, lambdas, shifts, `goto`, unsigned integers (Fortran, Ada), a narrowing conversion (Fortran, Ada), a `continue` the dialect cannot say
(Ada has none; Fortran and Ada skip a `for`'s update), library members outside a small table.
Fortran, Ada and Zig write classes the same way, one design in the three dialects: every hierarchy is one record type that holds the fields of all its classes (named `f_<Class>_<field>`) and a tag, an object is a pointer to it, a constructor is an `<Class>_init<n>` procedure (the base's or `this(...)` first, then the field initialisers, then the body) and `<Class>_new<n>` allocates, sets the tag and calls it. A call of an instance method goes straight to the one implementation that can be reached, and otherwise through a generated `Dsp_<Class>_<method>` that switches on the tag (an override is found by walking up from each tag's class); `super.m()` calls the base's implementation; `instanceof` is a generated `is_<Class>` over the tags of the class and its subclasses; a downcast is the identity (one record type). Zig: `*Obj_Root`, `std.heap.page_allocator.create`; Ada: `type Ref_Root is access Obj_Root`, `new Obj_Root'(Cb_Tag => ..., others => <>)`; Fortran: `type(Obj_Root), pointer`, `allocate`, `=>` for every assignment of an object, `%` for fields. Zig also writes `float`/`double` from Java (`f32`/`f64`; an int operand is converted as the source does; a cast to int goes through `cb_d2i`/`cb_d2l`, which saturate and turn NaN into 0 as Java does, where Zig's would trap) and their text through `cb_jfloat`, a helper that takes the shortest digits Zig's `{e}` gives and lays them out as Java's `Double.toString` does; arrays of objects (`[]*Obj_Root`, made with values). Zig also writes C# structs (a plain record with no tag, held by value so assignment copies; its constructor is `<S>_init<n>(self: *S, ...)` and `<S>_new<n>` returns the value; a method takes `*S` and a call passes `&recv`; a struct parameter is copied into a `var` because C# passes a copy; an array of structs is filled with `S{}`) and `ref`/`out` parameters (a pointer parameter, `&arg` at the call, `p.*` in the body). Proved by running: `structs_basic` and `structs_by_value` (C#) agree.
Ada writes C# structs too: a struct is a record (components with defaults, no tag; Ada copies it on assignment), its constructor `<S>_init<n> (Self : in out S; ...)` with `<S>_new<n>` returning the value, a method takes `Self : in out S` (the receiver must be a variable, a name or a field or element of one: another receiver is declined), a `ref`/`out` parameter is `in out`, a parameter that is passed on as a receiver or a `ref` argument is copied first (Ada parameters are constants), an array of structs is made with `others => <>`. Proved by running: `structs_basic` and `structs_by_value` (C#) agree in Ada.
Ada writes `Float`/`Long_Float` the same way (`Cb_Jfloat`: `Float_IO.Put` with growing digits until the text reads back, then Java's layout; `Cb_D2I`/`Cb_D2L` for casts; an int argument for a `double` parameter is converted, as Ada does not), and arrays of objects (`Arr_Ref_Root` of the access type). Fortran writes `real(4)`/`real(8)` (an int given where a real is wanted is `real(x, 8)`), their text through a `cb_jfloat` helper (`ES` formats with growing digits until `read` gives the value back, then Java's layout), `cb_d2i`/`cb_d2l` for casts, and arrays of objects (a derived type `Ref_Obj_<Root>` that holds the pointer, so the array is `type(Ref_Obj_X), pointer :: a(:)`, an element `a(i)%p`, a for-each `n => a(k)%p`). Proved by running: `virtual_dispatch` (Java) agrees in Fortran. Swift writes the same text through a `cb_jfloat` over `description`, with `cb_d2i`/`cb_d2l`, and arrays of class objects (`CBArray<Foo?>`: an element reads as `a.a[i]!`, a for-each as `for case let x?`); Objective-C through `cb_jfloat` (a `_Generic` over `cb_jdouble`/`cb_jfloat32`: `%.*e` until it reads back), `cb_d2i`/`cb_d2l`, arrays of objects, and strings made at run time: a concatenation outside a print is `cb_sprintf("fmt", args)` (an allocation), `s += x` the same, and a static whose initialiser is not a constant is set by a function that runs before `main`. C#'s `ToString()` layout is not written there (refused). Proved by running: `virtual_dispatch` (Java) agrees in Zig, Ada, Swift and Objective-C; `inheritance` and `globals` in Objective-C.
Declined: a base class that is not a class of the program (exceptions), interfaces, `null`, overloads that share an arity. Proved by running: `inheritance` (Java) agrees in Fortran, Ada and Zig (`virtual_dispatch` needs `double` text and an array of objects).
Fortran, Ada and Zig also write one-dimensional arrays of the integer and boolean types (`new T[n]`, `{a, b}`, indexing, `.length`, for-each, passing and returning them, aliasing; Fortran with `pointer` arrays and `allocate`, Ada with an access-to-array type per element type, Zig with slices from the page allocator) and strings in variables, parameters, returns and fields (concatenation with numbers and booleans, `+=`, `length`, `equals`, `==`: Fortran `character(len=:), allocatable`, Ada `Unbounded_String`, Zig `[]const u8` with `std.fmt.allocPrint`). Their proof programs are the corpus programs `arrays_basic` (ArrayLoops.java) and `strings_basic` (StringsBasic.java), which Fortran, Ada, Zig and D all agree on.
**Proved by running** (the toolchains are the project's own, no admin, nothing outside `toolchains/`): LDC 1.4x (toolchains/ldc, linked with Visual Studio's linker), gfortran 15 and GNAT 15 (MSYS2 packages unpacked into toolchains/msys2 with pacman `--root`), Zig 0.17 (toolchains/zig). Agreeing with
the reference: D on `inheritance`, `virtual_dispatch` (Java, and C# with `new` hiding), `structs_by_value`, `goto`, `globals`, `integer_overflow` (Java and C) and the new `procedural` programs (static functions and variables, recursion, loops with `break`, a `switch`, int and long); Fortran, Ada and Zig on both `procedural` programs.
D also writes `foreach`, `goto case;` for a case that falls through, struct constructors (`Foo(args)`), `int.max` and the other limits, shift counts masked to the width (Java and C# take them modulo it), and `cb_div`/`cb_rem` where a divisor may be -1 (the processor traps on the smallest value over -1; the sources define it). D also writes characters (`wchar`), string methods (`charAt`, `substring`, `trim`, `equals` ...), floating-point text through helpers that reproduce Java's `Double.toString` and C#'s `ToString()` (shortest digits that read back, the source's layout), a static initialiser that is not a constant in a `static this()`, and a zero start for floating-point fields (D starts them at NaN). Fortran and Zig write shifts (`shifta`/`shiftr`, `std.math.shl`/`shr`), a constant conversion written as its value, and Zig a sign-changing narrowing (`@truncate` of a `@bitCast`), two bare literals typed (`comptime_int` does not wrap) and `cb_div`/`cb_rem` for a divisor that can be -1 (Zig's safety check panics on the smallest value over -1); Zig agrees on `integer_overflow` (C and Java) and both `procedural` programs. Fortran refuses arithmetic on two constants (`Integer.MIN_VALUE - 1`): gfortran folds it in a wider type under `-fno-range-check`, so `integer_overflow.java` printed the unwrapped value (it was wrong; it is refused now, with that reason).
Characters (Java's and C#'s `char`) are held as their code: a `u16` in Zig, an `Integer` in Fortran and Ada; a literal is its number, a conversion to an integer is the number, and the text forms write the character (`{u}` of a `u21`, `achar`, `Character'Val`); a conversion back to a character is Zig's `@truncate` only (Fortran and Ada decline the narrowing). Fortran makes an array written inside an expression (`f(new int[] {1, 2})`) in a temporary just before the statement, and writes `return a || b` and `return a && b` (b with effects) as an `if` because it evaluates both operands. Proved by running: `recursion` (Java) agrees in Fortran, Ada and Zig.
D also writes a character literal that the front end gives as text (`'a'`), `goto default;` for a case that falls into a default that is not the next `case` (`goto case;` would skip it), and an interface's default method: D's interface bodies cannot be overridden, so the interface declares the method and each class that implements it without supplying its own gets a copy of the body (a base class that already implements the interface carries it; `override` is written where a subclass replaces such a copy); a static method with a body stays in the interface. Proved by running: `recursion` (Java), `integer_widths`, `switch_fallthrough` (Java) and `interface_default_basic` (Java and C#) agree.
The corpus's other programs use arrays, strings, structs, floating point or pointers; the matrix says which (refused, with the reason).
Frozen with `CB_PROC_FREEZE=procedural cb_tests_translate --filter translate.proc_l2.freeze`; goldens: `testdata/proc/procedural.<dialect>.txt`, `testdata/d/Sample.d.txt`.

Java enums (`enums_basic`) are written by D, Fortran, Ada, Zig, Swift and Objective-C as a class of the program that starts with its constants made: the class has a `cb_name` and a `cb_ordinal` beside its own fields and constructor, each constant is a global (Zig, Ada, Fortran) or a static (D, Swift: `static let` made on first use; Objective-C: a function that runs before `main`) made with the constructor's arguments, then given its name and its position, `values()` is a global array of the constants (so a for-each is the array's), `ordinal()`, `name()` and a constant in text are the two fields (an enum with its own `toString` is declined), `==` between two objects is the pointer comparison (`associated`, `=`, `==`, `is`, `===`), and a `switch` over an enum is a `switch` over `cb_ordinal` with each label's position. Declined: a constant with a body of its own, `valueOf`, `compareTo` (`enums.java`), C#'s enums (`Enum.GetValues(typeof(..))`, named integers). Proved by running: `enums_basic` (Java) agrees in all six.

### Hand-over: the Pascal, VB, Objective-C, Swift, D, Fortran, Ada and Zig back ends (2026-11-29, end of the session that wrote 3 and 4.2-4.7)

State (all committed, last commit of the third round: Zig structs): the language detector (part 3); back ends `pascal_l2`, `vbnet_l2`, `vb6_l2`, `objc_l2`, `swift_l2`, `d_l2` and `proc_l2` (Fortran, Ada, Zig as dialects of one emitter), each with its adapter in `conform_adapters_<lang>.cpp`, golden text, refusal tests and a scoreboard row. Proved by running with the project's own toolchains (`toolchains/`, found by `backends/toolfind.hpp`: `CB_TOOLCHAINS` or any folder above the current directory): fpc (toolchains/fpc), clang + libobjc2 + gfortran + GNAT (toolchains/msys2/mingw64), swiftc (toolchains/swift, under Visual Studio's vcvars), LDC (toolchains/ldc, same), Zig (toolchains/zig). The adapters report `skipped` where a tool is missing. On the 63 programs wired (2026-11-29, after the third round): D 19, Zig 12, Swift 11, Objective-C 9, Ada 10, Fortran 8 agree (after the fourth round: Fortran floats and arrays of objects, Ada structs, enums); none wrong, none that does not compile. Run a back end alone with `codebreaker translate conform --backend <x> --construct <name> --refresh --details` from the repository root (a relative `--work` or a working directory above `toolchains/` makes the Visual Studio batch files lose their way: give an absolute `--work`).

How to work on them: build in a snapshot (the main checkout must compile at every moment); `CB_PROC_CONFORM=1`, `CB_D_CONFORM=1`, `CB_OBJC_CONFORM=1`, `CB_SWIFT_CONFORM=1` print each program's verdict from the `*_conform_the_whole_corpus` tests; `CB_PROC_DUMP=<folder>` / `CB_D_DUMP=<folder>` write what each program becomes (how the goldens are made); `CB_PROC_FREEZE=<construct>` freezes a new corpus program (L2 and reference) from its source (the same as `translate conform --freeze`, for a build that has no codebreaker.exe). A new `.cpp` regroups the unity build: re-run cmake's configure to see it, and say `// cb-unity: alone` if it cannot share a unit.

Open, in order of programs unlocked: (1) classes for Fortran, Ada and Zig are written (4.7: one record per hierarchy with a tag; `inheritance` agrees), floating-point text and arrays of objects for Zig, Ada, Swift and Objective-C (`virtual_dispatch`), structs by value and `ref` parameters for Zig. Still open there, in order: structs by value and `ref` in Fortran (a derived type is a value; `intent(inout)`); interfaces for the three class dialects (one record per family of hierarchies that share an interface, the default body found like a method; the Java `interface_default_basic` also has a static method on the interface, so statics in more than one class must be allowed); `null`; an increment used as a value (`log[top++] = v`: `globals.java`). (2) Done for the primitive types and, in Swift, structs (4.4); still open: arrays of class objects and multi-dimensional arrays in Swift and Objective-C (`CBArray<Foo?>` for a class: an optional inside the box), Objective-C structs with methods (a C function per method), classes' default `init`, a string type in Objective-C (strings are `const char *`, so a concatenation outside a print is refused: `inheritance` and `globals`), `Integer.MAX_VALUE` and the other limits, a switch that falls through, an unsigned shift. (3) Characters are written as their code in the procedural back ends (4.7) and in Swift; still open there: string `charAt`/`substring`/`indexOf` (Fortran `s(i+1:i+1)`, Ada `Element`/`Slice`, Zig `s[i]`), a narrowing conversion back to a character in Fortran and Ada, and floating-point text (D has the helpers `cb_jfloat`/`cb_cfloat`, tested; the others need the same shortest-digits routine). (4) Multi-dimensional arrays, `Arrays.copyOf`, records (all six refuse `records_basic`), C# enums (`Enum.GetValues(typeof(..))`, an enum that is a named integer) and, for Java enums, constants with bodies of their own, `valueOf` and `compareTo` (`enums`); interface default methods are written for D only (a copy of the body in each implementing class, 4.7), the other back ends refuse interfaces. Each of the six also refuses `exceptions` (a base class that is the library's), `generics`, `closures` and `lambdas`. (5) Fortran `integer_overflow.java` is refused now (gfortran folds a constant `MIN_VALUE - 1` in a wider type; a constant-expression that wraps would need a runtime value, e.g. a variable with the `save` attribute, to be proved). (6) The rule set c (`rules/c_csharp`) refuses "an array initialiser in a program with pointers" for six C programs: it belongs to that rule set, not to the back ends. (7) The conformance tests `translate.conform.a_program_goes_through_a_back_end_and_the_result_is_cached` and `the_back_ends_come_from_the_registry` fail in the snapshot; not looked into (another session edits conform_test.cpp).

Gotchas learned: a shared file edited by several sessions is committed from a temp index (`GIT_INDEX_FILE=... git read-tree HEAD`, `git update-index --cacheinfo` with a blob made from HEAD's text plus the edit, `git commit`, then `git reset -q -- <paths>`), never by `git commit -- <path>` when others have uncommitted edits in it. A tool-call's `\n` inside a Python heredoc can turn into a real newline: write patch scripts with the Write tool or build the backslash with `chr(92)`. D starts floating-point fields at NaN and `wchar` at 0xFFFF; Zig's comptime arithmetic does not wrap; gfortran needs `-fwrapv`, GNAT `-gnatp -fwrapv`; Swift parameters are constants; Java and C# define MIN / -1 and shift counts modulo the width, hardware and D/Zig do not.

### Second round of the procedural back ends (2026-11-29, later the same day)

Scoreboard of the six (agree of 63; none wrong, none non-compiling): D 19 to 28, Swift 11 to 22, Objective-C 9 to 17, Zig 12 to 17, Ada 10 to 15, Fortran 8 to 13. What was written, each proved by running (`translate conform`) and held by goldens or markers in the `*_l2_test.cpp` files:

- **Records** (Java): a record's accessors, `toString`, `hashCode` and `equals` are ordinary members in the L2, so a record is a class (`java.lang.Record` is no base). In Fortran, Ada and Zig `Object` inside a class is that class's own record type (one record holds a whole family), so `equals(Object)` takes it; `Integer.hashCode`, `Objects.hashCode`/`equals`, and a string hash helper; a class's `toString` is what text uses. `records_basic.java` agrees in all six, `records.java` (a compact constructor that throws) in D and Objective-C. Still open: C# records (`records_basic.csharp`: the L2 has an empty primary constructor and properties with no fields; the lowering to fields, a constructor that assigns, and `ToString`/`Equals`/`GetHashCode` in the C# layout `Point { X = 1, Y = 2 }` would be one shared pass before the back ends).
- **Interfaces**: Swift `protocol` and Objective-C `@protocol` hold the signatures; default methods are written in each class that does not supply its own (as D's), the static methods are in a class beside the protocol (Swift `<Name>_cb_static`, Objective-C a class of the protocol's name). Fortran, Ada and Zig: a *family* is the classes joined by what they extend and implement, it is one record type with a tag; interfaces are members with no tag of their own, a default method is a function over the record found like a method (`find_impl` looks in the class chain, then in the interfaces), `descendants` is the concrete classes that are subtypes, static methods may be in several classes (a name two share gets its class in front). `interface_default_basic` (Java and C#) agrees in Swift, Objective-C, Fortran, Ada and Zig.
- **C# enums** are the Java ones with the constants' numbers as ordinal; `(int)` of one, `Enum.GetValues(typeof(T))`. `enums_basic.csharp` agrees in all six.
- **Exceptions of the library** (D, Objective-C): `Throwable`, `Exception`, `RuntimeException`, `IllegalArgument`, `IllegalState`, `Arithmetic`, `UnsupportedOperation` and the System ones are classes written into the program, so a catch tells them apart; a user exception extends them. Not written: the exceptions the language raises (array index, division by zero: `exceptions.java`), Swift's `throws`/`try`, Ada's exception model, Fortran and Zig (no faithful form yet).
- **Smaller**: an increment used as a value inside an assignment statement is done before it (Fortran, Ada, Zig, Swift: `globals.java`); Swift/Objective-C limits, masked shift counts, `>>>`, `/` and `%` where the divisor may be -1; Swift `fallthrough`, string `switch`, `trim`; Ada constant shifts; D labelled loops and blocks; Objective-C `String.length`/`equals`; D and Swift functional interfaces and delegates as delegates/closures (`Function`, `Supplier`, `Runnable`, `Consumer`, `Predicate`, `BiFunction`, `Func`, `Action`), lambdas, and method references (`lambdas_basic`, `method_refs_basic` in Java and C#, `closures.java` in D). A C# method that hides its base's (`new`) is declined in Objective-C (a message goes to the object's own class).

Left, in order of programs unlocked: generics (`Box<T>`, `Pair<A,B>`, a generic method: D templates, Swift generics, `generics_basic` in Java and C# x two back ends); C# records (above) x six; Objective-C blocks for lambdas (needs the BlocksRuntime library in toolchains/msys2); the language-raised exceptions and Swift/Ada/Zig/Fortran exceptions; `String.charAt`/`substring`/`indexOf` in Fortran, Ada and Zig (and `StringBuilder`, `split` for `strings.java`); `Double.isNaN`, `String.format` (`floating_point`); varargs and overloads that share an arity; multi-dimensional arrays; labelled loops in Swift and Objective-C; a switch whose default is not last (Swift); Java enum extras (`valueOf`, `compareTo`, constants with bodies); an increment used as a value outside an assignment statement (a `while` condition); fallthrough in Fortran, Ada and Zig.

## Rules

- No back end reads source text; no front end knows a target (TRANSLATOR_DESIGN.md "The rules every change follows").
- Behaviour, not text: a back end's output is judged by running it beside the reference.
- Honest gaps: a refusal names its reason; nothing is dropped silently.
- Each back end is idiomatic in its language and period (no one language's shape forced on another).

## Scoreboard

Measured 2026-11-29 by `codebreaker translate conform` on the 55 programs of the corpus (20 Java, 13 C#, 12 C, 10 Python), each through each back end the
registry lists. "Wired" is the programs whose source language the back end takes as L2 today; a program a back end is not wired for is not a failure.

| Back end | From L2 for any source | Wired from | Programs wired | Agree / refused / wrong | No-compile |
|---|---|---|---|---|---|
| C | no: Java and C# | Java, C# | 33 | 21 / 12 / 0 | 0 |
| C++03 | no: Java (the Xbox 360 lane's converter, its bodies from the frozen L2) | Java | 20 | 6 / 0 / 3 | 11 |
| C++17 | no: Java, C# and Python | Java, C#, Python | 43 | 41 / 2 / 0 | 0 |
| C# | no: Java and C# | Java, C# | 33 | 31 / 2 / 0 | 0 |
| Java | no: C and C# | C, C# | 25 | 12 / 13 / 0 | 0 |
| Go | yes: Java, C and C# (rule sets java, c, csharp) | Java, C, C# | 45 | 18 / 27 / 0 | 0 |
| Rust | yes: Java, C and C# (rule sets java, c, csharp) | Java, C, C# | 45 | 23 / 22 / 0 | 0 |
| Pascal | no: Java, C# and C | Java, C#, C | 45 | skipped (no Free Pascal here) | |
| D | yes: Java, C# and C (rule sets java, csharp, c) | Java, C#, C | 63 | 28 / 35 / 0 | 0 |
| Fortran | yes: the static part of Java, C# and C | Java, C#, C | 63 | 13 / 50 / 0 | 0 |
| Ada | yes: the static part of Java, C# and C | Java, C#, C | 63 | 15 / 48 / 0 | 0 |
| Zig | yes: the static part of Java, C# and C | Java, C#, C | 63 | 17 / 46 / 0 | 0 |
| Objective-C | yes: Java, C# and C (clang with libobjc2) | Java, C#, C | 63 | 17 / 46 / 0 | 0 |
| Swift | yes: Java, C# and C (swiftc) | Java, C#, C | 63 | 22 / 41 / 0 | 0 |
| F# | no: C# and C (the .NET SDK's fsc) | C#, C | 33 | 10 / 23 / 0 | 0 |
| Kotlin | no: Java and C# (rule set csharp) | Java, C# | 50 | 24 / 26 / 0 | 0 |
| Scala | no: Java and C# (rule set csharp) | Java, C# | 50 | 26 / 24 / 0 | 0 |

Fixed since the first run (each is a conform case that turned to agrees, and `translate.conform.the_fixed_miscompiles_agree` keeps them there):

- C# from C# `variants`: a `[Flags]` enum printed `3` for `Read, Write`. The front end now carries `[Flags]` on an enum (CsTreeDump.cs, the mod `flags`) and the C# back end writes the attribute.
- C++17 from C# `integer_overflow`: `checked { j++; }` did not throw. The back end writes a checked `++`/`--` through `cs::checked_add` / `checked_sub`; the C# back end writes it as a `checked { }` statement.
- C++17 from C# `nested_static`: the static constructor ran before `Main`. It runs when its class is first used now (a guard in the class's constructors, static methods and, from outside, static members: `cs::first_use`), and Main's class first.
- C# front end gaps closed (src/translate/frontends/csharp/lower.cpp): a user-defined `++`/`--` (as an assignment of the operator's result; a postfix one only as a statement) and a compound assignment through a user-defined operator, `catch ... when` (the back ends write the filter), `default(T)` and `new T()` of a type parameter, and a `goto case X;` that ends a section where X is the next section. The `new T()`/`default(T)` programs are now refused by the back ends, with their reasons, instead of by the front end.

Fixed in the second round (each program agrees now):

- C++17 from Python `strings`: `"b" > "a"` compared two C++ string literals as pointers; a literal in a comparison is a `py::str` first. `integer_overflow`: `py::floordiv`, `mod` and `abs` of two `int` literals were ambiguous (templates over the integral types in py.hpp). `collections`: `a[:]` was `slice_from(py::none)`, it is `slice_from(0)`.
- C++17 from C#: a struct that overloads `==` has the `operator==` C++ asks for (boxing); `closures`: a multicast delegate (`handler += other`, `cs::delegate_combine`) and a lambda parameter that an inner lambda captures (boxed on entry, as a method's is); `variants`: a `[Flags]` enum has its operators, `HasFlag`, and prints `Read, Write`; `strings`: `String.Compare`, `double.IsNaN` and friends, and a `NaN` or infinity literal is written as `numeric_limits`, not as text. (A name that two variables of one method share is one name to the capture walk: a limit of csharp_cpp17, worked round in the corpus program.)
- C from Java `strings` and `arrays_dynamic`: the C runtime has `String.join(sep, array)` and `Arrays.copyOf` for every array type.
- C# from Java `integer_overflow` and `integer_widths`: fixed by the session that owns the rule sets (`Integer.MIN_VALUE / -1` through `JLib.Div`, and a char takes `+=`).
- C++03 is in the matrix: its adapter runs the Java lane's converter (the Xbox 360 path) with the program's frozen L2 as its front end (the class model comes from the source beside the L2, the bodies from the L2), builds the result for the host with g++ or clang++ `-std=c++03`, and runs it. The console runtime's `System.out` writes nothing, so the adapter switches it on in its own copy of `JavaRT.h` (config/translate/runtime/cpp03/host_stdout.inc); the runtime itself, the Java lane and the Minecraft gates are unchanged (java.* 665/665).

Open, and where the fix belongs:

- Wrong: C++03 `virtual_dispatch` (an `UnsupportedOperationException` where an abstract call is made), `integer_overflow` (does not finish) and `globals` (static initialisers: `10` printed as `0`, a string as `null`). They are the Java lane's own findings; not touched.
- No-compile (C++03, 11 programs): nested and inner classes and interfaces declared in the file (`'Animal' was not declared`, `incomplete type`), `java.util.function` types, enums in a switch, records, generics, `String.join`, `Arrays.copyOf`, `Array.clone()`. Rust `labelled_loops` (a label named like a keyword): with the Go and Rust session.
- Refused with a reason: Go and Rust decline lambdas, generics, records, anonymous and inner classes, enum constants with bodies, `Array.clone()`; C and Java decline the C# programs the rule set csharp does not carry (structs, delegates, unsigned integers, `catch ... when` ...); the Java back end declines a `goto` that does not nest; C# and C++17 decline `new T()` / `default(T)`, and C++17 an array creation of a shape it lacks.
- Python: the front end reads a typed subset (no operator overloading on instances, `finally`, `global`, first-class lambdas, `*args`, mixed-type lists, sets in C++17), so the ten Python programs are written in it; what it refuses is not in the corpus (`--freeze` lists a refused `run_*` function).
- Not wired: C programs reach only the Java back end.

## Conformance suite

`src/translate/conform*.{hpp,cpp}` and the corpus in `src/translate/testdata/conform`.

**Run it.**

    codebreaker translate conform                        # every program through every back end: a matrix and totals
    codebreaker translate conform --backend go --construct generics --details
    codebreaker translate conform --report conform.md    # the matrix, totals and every reason, as markdown
    codebreaker translate conform --list                 # the programs
    codebreaker translate conform --verbose --refresh    # each result as it comes in; ignore the cache

A program and a back end get one verdict: `agrees` (it printed the reference), `refused` (the back end declined and said why), `wrong` (it ran and
printed something else), `no-compile`, `not-wired` (no rule set or no adapter for that source language), `skipped` (a toolchain is missing; go,
rustc, dotnet, a C or C++ compiler and the JDK are each looked for once). The exit code is 1 when anything is wrong or did not compile. Eight programs
run at once at most. Results are cached under `<state>/translate/conform`, keyed on the L2, the reference, the program's own build, the runtime
folders and the back end; the second run of the suite takes a fraction of a second.

**How it works.** Each corpus program is frozen L2 (`<lang>/<Name>.l2.json`, a list of Unit documents whose `lang` is the source language) next to its
source and the output the original printed (`<Name>.expected.txt`). The runner reads the L2, asks the registry which back ends write a language, finds
the adapter for the pair in `conform_adapters.cpp` (write, build with the target's own toolchain, run), and compares the output with the reference
and the exit code with 0. A program the front end could not read whole (an unsupported node) is refused for every back end with that said.

**Add a construct.** Write the program in a language whose front end exists (Java, C#, C or Python: one file; a `main` that prints, or for Python the zero-argument `run_*` functions that return one JSON value each), put it in
`testdata/conform/<lang>/`, add a line to `index.json` (`construct`, `title`, `lang`, `name`, `main`; the id `construct.lang` is unique), and run
`codebreaker translate conform --freeze --construct NAME` to make its L2 and reference from the source (the original must run clean). Check the
frozen L2 and output in, and run the suite.

**Add a back end.** Register it in the registry as usual; it appears in the matrix as `not-wired` at once. Add its `Adapter` (target id, the source
language, the tools it needs, a function writing, building and running a `Job`) to the table in `conform_adapters.cpp`, and its results appear.

## Part 1: the C, Java and C# back ends take managed code from any source (2026-11-29)

**What was one-source.** The C back end (`backends/c_java`) wrote Java programs only, the Java back end (`backends/java`) wrote C and C++ only, and the C# back end took
Java through `rules/java_csharp`. The pattern the plan names is the C++17 back end's: an emitter, and a rule set per source language. Two pieces were missing for the
managed languages (a Java emitter for class-shaped L2, and a way to restate C# as what the Java-shaped back ends read), so they were added:

| Piece | File | What it is |
|---|---|---|
| Java emitter | `backends/java_l2` | writes Java from class-shaped L2: classes, interfaces, enums, records, generics, lambdas, method references, anonymous, local and inner classes (`Outer.this`), try-with-resources, labelled jumps, switch (statement and expression), instanceof patterns. It reads no text and knows no source language. Refuses with the reason: unsigned and C types, pointers, goto and regions, `yield`, a catch filter, a fault block |
| rule set csharp | `rules/csharp_java` | restates C# units as Java-shaped L2: properties to getters and setters (over a field when automatic), access words, `Main` to `main(String[])`, string/StringBuilder/`List<T>`/Math/Char members to Java's, bool in a string as `True`/`False`, `==` on strings as `Objects.equals`, every exception unchecked, a generic class's members matched to their declarations |
| the paths | `translate_file_managed` | C# to Java and C# to C: lower, restate, write, build, run beside the C# program (csc and .NET), compare output and exit code |

The same restated L2 feeds both targets, so C# to C is the C back end (`c_java`) reading what the rule set wrote: no second emitter.

**What is refused (each with its reason in the judge's detail).** Unsigned integers (`uint`, `byte`, `ushort`: Java has none), structs and enums (value types), `Dictionary`/`HashSet`
(iteration order is not Java's), a double or float in a string (.NET and Java write them differently), `checked` arithmetic, delegates and lambdas, anonymous classes, indexers
and operators a program defines, `using`, `as`, a rethrow, `Equals`/`GetHashCode`/`CompareTo` overrides, the `Message` of a library exception (the runtime's own text), a
library member the table lacks, and a method that hides a base method without `override` (Java would override it: the conformance
suite's virtual_dispatch program found it).

**Known departures** (behaviour not reproduced, none met by the corpus): a null string in a concatenation is empty in C# and `null` in Java; static initialisation runs on first use in Java.

**Proof.** `translate.java_l2.*` 6/6: the L2 of Java programs (bank, calc, mix, names, zoo) written as Java, compiled with javac and run, print what the JVM printed.
`translate.managed.*` 14/14: Control, Numbers, Text, Errors, Collections (written for this) and the C# corpus's Shapes, as C# and as Java, and as C# and as C, print the same
(csc and .NET against javac and the JVM, against clang), and Refused.cs is refused with a reason for each member. The paths are in `capability::paths()` (`translate --list`
reports C# to Java and C# to C when .NET, a JDK and a C compiler are installed).

**Conformance rows.** The suite has adapters for both paths (`conform_adapters_managed.cpp`): of the 13 C# programs, 1 agrees as Java and as C and 12 are refused with a reason each
(`translate.managed.the_conformance_suite_has_rows_for_csharp_as_java_and_as_c`: none wrong, none that fails to compile). The refusals are the list above plus what the C# front end declines first.

**C to C#, the pointer-free subset** (`rules/c_csharp`, 2026-11-29). The clang front end's units become one static class (functions and globals as static members, `main` as `Main`
returning the exit code, structs as C# structs, enum constants as constants), written by the C# back end's plain lowering. C's integer types are C#'s, so wrapping and unsigned
arithmetic carry over; a comparison is a bool where a condition wants one and `x ? 1 : 0` where the program uses it as a number; printf with a literal format (%d %i %u %ld %lld %x %X %c
%s of a literal, %%), putchar and puts become `Console.Write` of text built at translation time. `translate.managed.c_to_csharp.*`: control.c and numbers.c print the same as C (clang) and
as C# (csc, .NET); refused.c is refused for its pointer and its `%f`. Refused with the reason: pointers (they need `unsafe`, which the plain lowering does not write yet), strings
other than printf's, floating-point and width/precision conversions, unions, goto, function pointers, static locals, a main with arguments, library functions the table lacks.

**C to Java, as a file path.** The Java back end for C (`backends/java`: idiomatic tier for disciplined pointers, the emulated memory `crt.Mem` for everything else) was
registered as a route only and judged by `judge-c-java`; it is now a file path too (`c_to_java` in `translate_file_managed`, the judge's own steps: clang builds and runs the C, javac
and the JVM the Java, output, stderr and exit code compared), so `translate --list` reports C to Java. `translate.managed.c_to_java.*`: control.c, numbers.c and refused.c agree;
refused.c is the program C# declines (a pointer, `%f`): Java carries it through the emulated memory.

**The decompiler's L2, today.** `translate.decompiled.*` takes lz32's 91 functions (flat 32-bit, one unit) through the rule set c: 5 are carried as C# (the scalar ones; the decompiler's
`xunknown1/2/4/8` are read as `u8/u16/u32/u64`), 46 call a function outside the module (an import, or code the decompiler did not reach), 14 call through a function pointer, 21 use a
pointer, the rest goto or a global the module does not define. The Java back end writes programs, and a module has no main ("no main function"). 16-bit segmented code is refused for its
far pointers with the same reasons. What would carry more: function-level output for libraries (a static class of the carried functions), pointers through `unsafe`/the emulated memory,
and the imports as a table (GlobalAlloc, lstrcpyA ... to their .NET and Java counterparts).

**Python to Java and to C** (`rules/python_java`). A module's zero-argument `run_*` functions are what is proved, as `judge-py-cpp` does: CPython's answers (one line of JSON each) against the
translation's. The module becomes a class of static methods (the front end's proved `i64` is Java's long, `py.str` java.lang.String, `py.list` java.util.List), `//` and `%` are
`Math.floorDiv` and `floorMod` (Python's signs; `jrt_Math_floorMod_JJ` and `floorDiv_JJ` joined the C runtime), `len`, `str` of an int, `abs`, `min`, `max`, `upper`, `lower`, `append`,
indexing and for over a list or a range; `PyRun`, written as L2 too, prints each answer as JSON and an exception as `{"error": ZeroDivisionError or IndexError}`. The front end's own range proof
stays in force: a function it cannot prove to stay in 64 bits (an unbounded loop such as Collatz) is refused by it, not translated. `translate.managed.python_to_java` and `python_to_c`: Basics.py
(9 answers: floor division and modulo of negatives, gcd, text, lists of ints and text, a boolean, min/max/abs, a ZeroDivisionError) agrees with CPython as Java and as C; Refused.py is refused
(a float, a dict). Refused with the reason: floats, dict, set, tuple, generators, classes, closures, `str` of a bool, str methods the table lacks, negative list indices.

**Java as C#, two fixes the suite asked for.** `Integer.MIN_VALUE / -1` and `% -1` threw OverflowException in C# where Java wraps: `/` and `%` of int and long are written through
`JLib.Div` and `JLib.Rem` (JavaCollections.cs) unless the divisor is a constant other than -1, and so are `/=` and `%=` of a plain name or field. `ch += 2` on a char has no C# form (an int
constant does not convert to char implicitly): it is written `ch = (char)(ch + 2)`. Proof: the suite's java rows for csharp (integer_overflow, integer_widths) agree
(`translate.managed.java_as_csharp_integer_overflow_and_widths_agree_in_the_suite`), dotnet.l2_csharp 52/52 (the calc golden and the harness recording changed by the helpers), translate.* 550/550.

**C to C# with pointers: unsafe code** (2026-11-29). The C# back end's plain lowering writes pointers now: `T*` types, `*p` and `&x`, `stackalloc`, pointer arithmetic and
indexing, and the class that holds them is `unsafe`; the judge compiles with `-unsafe+`. In a program that uses a pointer anywhere the rule set c writes C's arrays as pointers (a
local array `stackalloc`, a global one `NativeMemory.AllocZeroed`), so an array passes where a pointer is wanted, `malloc`, `calloc`, `free`, `memset` and `memcpy` are
`NativeMemory`, a string literal is copied once to unmanaged memory (`Marshal.StringToHGlobalAnsi`) and `printf("%s", p)` reads one back (`PtrToStringAnsi`), `&a[i]` is `a + i`,
and a null constant is `null`. `translate.managed.c_to_csharp.pointers_through_unsafe_code`: pointers.c (a swap through `&x`, sums by pointer walk over an array and over `&a[2]`, malloc and free,
a struct through `->`, a null test, a string and its length) agrees with C as C#, and as Java through the emulated memory. Still refused: the address of a global (a static field must be
fixed), an array initialiser in a program with pointers, realloc and the string functions (strlen ...), function pointers, unions, goto. The change also lets the C# back end write
the unsafe methods of C# programs it declined before (the harness's cs_gen program now writes `Uns(int* p)`; its recording was renewed).

**What is left of part 1.** Python to C and Java (the Python front end's `py.*` library and its
inferred `i64` are not Java-shaped; the judge for Python compares `run_*` answers, so a Java harness is also needed); the decompiler's L2 to Java and C# (its pointers
are segmented and its types `xunknown2`: the Java back end's emulated memory has no segments, so it is refused today); the C# programs of the conformance suite as rows
for these two paths (adapters in `conform_adapters.cpp`).

## Part 1: the Go and Rust back ends (2026-11-29)

**One emitter, a rule set per source.** `backends/go_java` and `backends/rust_java` wrote Java programs only. Each is now split the way the C++17 back end is:

| Piece | Go | Rust |
|---|---|---|
| the emitter: the forms of the target and its toolchain | `go_emit` (names, literals, precedence; go.mod, the runtime package, `go fmt`, `go build`) | `rust_emit` (keywords, labels, literals; the runtime file, rustfmt, rustc, `-D warnings` on request) |
| the entry: the rule set is the unit's language (`Unit.lang`, else the clang front end's target, else Java) | `go::package/program/build` (`go.hpp`) | `rust::package/program/build` (`rust.hpp`) |
| rule set java | `go_java` (as it was, over `go_emit`) | `rust_java` (as it was, over `rust_emit`) |
| rule set c | `go_c` + runtime `config/translate/runtime/go_c/crt.go` | `rust_c` + runtime `config/translate/runtime/rust_c/crt.rs` |
| rule set csharp | the rule set `rules/csharp_java` restates the program as Java-shaped L2 (the Java rule set writes it) | the same |
| python | declined with its reason: a module is judged through a `run_*` harness these back ends have not got | the same |

**Rule set c for Go** reads every pointer variable, field, parameter and result and gives each group of them that values pass between one form: `*T` where it points at one object,
a slice `[]T` where it is indexed, stepped (`p++`, `p + n` is `p[n:]`) or points into an array; `malloc(sizeof T)` is `new`, `malloc(n * sizeof T)` a `make`. C's integers are Go's
fixed-width ones (wrapping as -fwrapv), a struct a Go struct, an array a Go array; `printf` and the string, math and memory functions are `crt`. Refused with the reason: unions (Go has none; a
byte-array model is not written), bit-fields, a pointer cast to another type, pointers to pointers, a pointer stepped back or subtracted or compared by position, the address of one variable
held where a pointer is indexed, `long double`, variadic functions, a goto that jumps over a declaration, library functions the runtime lacks.

**Rule set c for Rust** is the faithful tier: every function is `unsafe fn` over raw pointers, so unions (`#[repr(C)] union`), pointer casts, pointer subtraction and byte views are written, not
refused. Integers wrap through `wrapping_*`; assignments, `?:` and `i++` in expressions are blocks and ifs; a `for` with a `continue` leaves a labelled block so its update still runs; a switch
is a labelled block whose cases run from the matched one on; a goto to a later label leaves a labelled block and one to an earlier label continues a labelled loop (the blocks nest). The
text compiles under `-D warnings` but for the lints a translation of C trips by nature (dead code, unused values, C's names, unreachable code, useless comparisons), allowed at the top. Refused:
bit-fields, `long double`, null function pointers, variadic functions, a label jumped to from before and after, library functions the runtime lacks.

**Fixed on the way.** A Java label named like a Rust keyword (`loop:`, `block:`, `static_:`) did not compile: every label is `'l_<name>` (found by the conformance suite's `labelled_loops`).
A class's static initialiser that prints is refused by Go (it ran at the start of the program, the source on first use of the class: `nested_static` of C# was wrong, now refused with that reason).

**Routes** (`translate --list`): C to Go, C to Rust, C# to Go, C# to Rust (clang or the .NET SDK, and go or rustc).

**Proof.** `translate.go_c.*` 11/11 and `translate.rust_c.*` 11/11: eight C programs (hello, integer widths, arrays and strings, structs and malloc, control flow with switch fall-through,
do-while, goto and comma, floating point and math, statics, enums, function pointers, the conformance suite's goto program) built as C by clang and as Go / Rust, same output and exit code; a
union and a pointer cast are refused by Go and written by Rust. `translate.managed.csharp_to_go.*` (numbers, text, errors, shapes) and `csharp_to_rust.*` (those and control) agree with the
C# program run by .NET. `translate.go_java.*` 10/10 and `translate.rust_java.*` 16/16 as before the split (no Java program changed its verdict). `translate.*` 613/613.

**Conformance rows** (the suite, 55 programs; Go and Rust are wired for Java, C and C#): Go 18 agree / 27 refused / 0 wrong; Rust 23 / 22 / 0; none fails to compile. By source: Java
(Go 11, Rust 14 of 20: both refuse lambdas, generics, closures, anonymous classes, `Array.clone()`; Go also records, enums with bodies, labelled blocks), C (Go 7, Rust 9 of 12; Go refuses
unions, pointers compared by position, varargs, `toupper`, `round`; Rust varargs, `toupper`, `round`), C# (0 of 13 for both: the rule set csharp declines what it does not carry, and nothing
else is written; the corpus's own Control, Numbers, Text, Errors and Shapes programs agree through the managed path).

**Left.** Python (the harness); the Go and Rust Java rule sets' own gaps (lambdas, generics for Rust, records for Go, labelled blocks for Go); C# programs through the rule set csharp's
`Collections` (fixed: the rule set csharp types a list's `get` as the Object the library declares and the node as the element, so Go casts it; `translate.managed.csharp_to_go.collections` agrees); the Go back end's pointers to pointers and byte views (a byte-array memory model
would carry unions and casts, as Rust does with raw pointers).
