[Documentation](../README.md) / Guides

# C++ output

A program written in C++ comes back as C++, not as C. This page says what you get, how to use it, how it is checked and what is not
finished.

It is the native-program side of [languages](../design/languages.md#41-native-c-with-classes); the translator itself is in
[the translator](../design/translator.md).

## At a glance

| Question | Answer |
|---|---|
| What is the rule? | Decided 2026-11-29: a program written in C++ comes out as C++. A program written in C stays C |
| How do I use it? | `codebreaker convert program.exe` |
| What is proved by running? | Only the small test programs (zoo, catches, strings) |
| What is not? | The launcher's C++ has only been compiled, never linked or run |
| Biggest limit | A large program's output can use functions it does not define and stop at a `cb_raw_missing` call |

## What decides C++

One decision, shared by `convert` and the decompiler lane (`decompile/cpp_program::written_in_cpp`). A program is C++ if it has any
of these:

- run-time type information (a class the compiler made a table for);
- imports of the C++ runtime (`MSVCP*.dll`, `__CxxFrameHandler*`, `_CxxThrowException`);
- a decorated (mangled) name, imported or exported.

A C program has none of these. A C++ program of free functions and the library's string and vector is still C++. The test
`engine.native_cpp.a_c_program_stays_c` keeps the other side.

## How to use it

```powershell
codebreaker convert program.exe
```

The output folder holds a `.cpp` (and a `_c.c` companion when one is needed).

- **The `Language:` line** says what was found and what it came back as, for example "Written in C++ (MSVC)".
- **For a C++ program** it adds how many functions were written as C++, how many of them were kept as C and how many raw.
- **To see the evidence,** `codebreaker inspect FILE --classes` lists the C++ classes found from run-time type information, and
  `inspect FILE --library` lists what the compiler's runtime supplied. In an MCP client, the `describe` and `triage` tools show the
  platform and lane.
- **Packed programs:** a UPX-packed program is unpacked first (`codebreaker unpack`). A packed 64-bit program that is not UPX is
  refused with the reason.

### Settings for developers

These switches change the route.

| Setting | Effect |
|---|---|
| `CB_CPP_TEXT=1` | The old text route |
| `CB_CPP_CHECK=0` | No compiler is run; nothing moves down a tier |
| `CB_CPP_CHECK_KEEP=<dir>` | Keeps the first text, the compiler's log and the C the typed tree would make (see below) |
| `CB_CPP_CHECK_TRACE=1` | Each round's error count |
| `CB_CPP_L2_TRACE=1` | What each function became (more values show library calls and "no way to write") |
| `CB_NATIVE_CPP_KEEP=<dir>` | The native C++ test keeps the C++ it wrote |

`CB_CPP_CHECK_KEEP` also writes `raw_reasons.txt` (why a function is kept as the decompiler's text), `moved_reasons.txt` (the
compiler's first error for each function that left C++) and `declined.txt` (what the writer declined).

The compiler's verdict is kept, so an unchanged program is not compiled again.

## What comes back

The way back is: the decompiler's typed tree for each function, then a class model (`decompile/cpp_l2`), then the C++17 back end's
`"cpp"` rules. A text rewrite of the decompiler's C is no longer the route (`CB_CPP_TEXT=1` still selects it).

| Part | How it is recovered |
|---|---|
| Classes, bases, virtual functions in table order | Visual C++ run-time type information, x64 and x86 |
| Data members | At their offsets, with padding where the layout needs it |
| Constructors and destructors | With the bases' constructors as the initialiser list (see the note below) |
| `new`, `delete`, `dynamic_cast`, virtual calls | Named from the runtime's calls and the tables; `cb_vcall<R>(object, slot, ...)` where the class is not known |
| `try` and `catch`, `throw` | From the unwinding tables (x86 FH3, x64 FH4): the handlers' funclets become the catch blocks |
| `std::string`, `std::vector` | Identified by signature and written as the library's own calls (`config/symbols/runtime_signatures.json`, `std_calls.txt`) |
| The C runtime on x86 | Identified by signature, not decompiled, and called by name (`config/symbols/runtime_signatures.json`) |
| Processor vector instructions | Inline functions over the `<immintrin.h>` intrinsics; unknown 16 and 32-byte values are `cb_bytes<N>` |
| Strings and globals | Read from the image |

An optimised build inlines base constructors, which then come back as `ctor_<rva>` methods.

Class names come from run-time type information. Names of data members, virtual functions and most other functions do not:
members are `f_<offset>`, virtual functions `vf<slot>`, unnamed functions `sub_<address>`. The output compiles and, for the small
test programs, behaves the same, but it reads like decompiled code, not like the author's source.

### The three tiers

The aim is to write every function, but some can still be missing (see [Limits](#limits)). What C++ would not take is moved down one
tier, by the compiler's own word (`decompile/cpp_check`: Visual C++ `/Zs`, else clang++):

1. Typed C++ (members and free functions).
2. A **companion C unit** `<name>_c.c`, the same typed tree written as C. The C++ declares every free function `extern "C"`, so each
   can call the other.
3. The decompiler's own C text, in the companion behind `#ifdef CB_RAW_C` ("kept raw": real and in the program, but not built).

The output is meant to be linked as one program. A function kept raw, a processor instruction the engine names as a function, and
library code the output doesn't include all become calls to `cb_raw_missing`. If the program reaches one, it says what is missing
and stops.

## How it is checked

The test programs have known source: `subsystems/Decompiler/tests/testdata/native_cpp` (`zoo.cpp`, `catches.cpp`, `strings.cpp`, `errors.cpp`),
built by `build.cmd` for x64 and x86, at `/O2` and `/Od`.

- **`engine.native_cpp.*`** (`subsystems/Engine/tests/native_cpp_test.cpp`) decompiles each with `convert`, compiles the result with Visual C++,
  runs it beside the original and compares what it prints.
- **`engine.native_vector.*`** compiles one probe program with every vector instruction written as an intrinsic and compares each
  with the emulator on random registers (2,860 calls, none differ).
- **A win64 check lane** rebuilds a 64-bit C++ program as C++ (compiled with `/TP`, with conversion errors repaired by the compiler's
  own message) and judges it function by function against the original.

## Results

Latest, from the 3.0.0 notes (2026-11-29 build; not measured again since):

- **Test programs:** zoo, catches and strings, built without optimisation, compile as C++ and print what the originals print on x64
  and x86. zoo and catches also do at `/O2`.
- **A large game's 64-bit launcher** (6,009 functions judged): verified functions rose from 981 to 1,119 and functions that do not
  compile fell from 85 to 67.
- **Its kept-as-C count:** of its C++, 35 functions are kept as C and none raw (599 and 335 raw before this work).
- **`msvc2017_mixed`,** a 1,400-function 32-bit program: 3 kept as C and none raw (77 and 49 raw before).
- **Fallbacks:** the launcher's output has 618 fallbacks to `cb_raw_missing`, 352 of them Windows imports. Two functions it uses are
  not defined (`sub_0F2A70`, `sub_184480`), and four more names are unchecked.

## Limits

> [!IMPORTANT]
> The launcher's C++ has only been compiled, never linked or run. Only the small test programs are proved by running.

- **Missing functions.** A large program's output can use functions it doesn't define, and can stop at a `cb_raw_missing` call.
- **Optimised code** that uses `std::string` and `std::vector` is not finished: `/O2` inlines their members, and small-string and
  growth sequences need an idiom matcher in L2. `strings` at `/O2` does not behave the same.
- **Classes with no virtual function** have no run-time type information. They come back as free functions. `errors.cpp` compiles on
  x64 `/Od` and does not behave the same yet.
- **Templates** and the **sizes of classes** (taken from the layout the code reads) are not recovered.
- **Packed programs** that are not UPX are refused. A game exe whose code is only in memory after its own loader runs cannot be
  converted.
- **C-only calls.** Some calls keep C's looser rules (`tolower()`, `sin()`, `round()` where the engine lost the argument register,
  such as float arguments in `XMM0`), so those functions stay in the C companion.
- **Stack cookie.** The x86 `main` of a program with a stack cookie returns the cookie check's value as its exit code; this is fixed
  for `main` only.

## What is next

In this order:

1. Bring the functions kept as C and raw to zero (the arguments the engine loses in `XMM0` are the main cause).
2. An idiom pass in L2 that rewrites the `/O2` string and vector sequences to `std::` calls.
3. Classes without virtual functions, grouped by the `this` register.
4. Recovery of classes without run-time type information from decorated names, table stores and `this` in `rcx`, and C++ constructs
   in place of their lowered forms (`this->vf3()` for a raw table call, library functions of the MSVC STL named).

Gate for each: verified counts do not fall, and the result reads as C++ to a person.

The full record, as of 3.0.0: [CPP_OUTPUT.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/CPP_OUTPUT.md) and
[EMIT_ALL_LANGUAGES.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/EMIT_ALL_LANGUAGES.md).
