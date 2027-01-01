[Documentation](../README.md) / Guides

# C++ output

A program written in C++ comes back as C++, not as C. This page says what you get, how to use it, how it is checked and what is not
finished. It is the native-program side of [languages](../design/languages.md#41-native-c-with-classes).

## At a glance

| Question | Answer |
|---|---|
| How do I use it? | `codebreaker convert program.exe` |
| What is proved by running? | Only small test programs |
| Biggest limit | A large program's output can use functions it does not define and stop at a `cb_raw_missing` call. The one large program tried has only been compiled, never linked or run |

## What decides C++

One decision, shared by `convert` and the decompiler (`decompile/cpp_program::written_in_cpp`). A program is C++ if it has run-time
type information, imports of the C++ runtime (`MSVCP*.dll`, `__CxxFrameHandler*`, `_CxxThrowException`) or a decorated (mangled)
name. A C program has none and stays C (test `engine.native_cpp.a_c_program_stays_c`). A C++ program of free functions and the
library's string and vector is still C++.

## How to use it

```powershell
codebreaker convert program.exe
```

The output folder holds a `.cpp` and, when needed, a `_c.c` companion. `codebreaker decompile program.exe --out FILE --by-class` also
writes a header and a source file per class beside FILE.

- **The `Language:` line** says what was found and what it came back as, and for C++ how many functions were written as C++, how many
  of them kept as C and how many raw.
- **Evidence:** `codebreaker inspect FILE --classes` lists the classes found from run-time type information, `--library` what the
  compiler's runtime supplied.
- **Packed programs:** UPX-packed ones are unpacked first. A packed program that is not UPX is refused with the reason.

Developer switches:

| Setting | Effect |
|---|---|
| `CB_CPP_TEXT=1` | The old route (a text rewrite of the decompiler's C) |
| `CB_CPP_CHECK=0` | No compiler is run; nothing moves down a tier |
| `CB_CPP_CHECK_KEEP=<dir>` | Keeps the first text, `declined.txt` (what the writer declined), `raw_reasons.txt` (why a function stays the decompiler's text) and `moved_reasons.txt` (the compiler's first error for each function that left C++) |
| `CB_CPP_CHECK_TRACE=1` | Each round's error count |
| `CB_CPP_L2_TRACE=1` | What each function became |
| `CB_CPP_BEFORE_1998=1` | The C++ is written as Visual C++ 2 and 4 read it: `(T)x` casts, `0` for `nullptr`, `int` for `bool`, no `override`. A few functions they still refuse; the C companion is written as before |
| `CB_NATIVE_CPP_KEEP=<dir>` | The native C++ test keeps the C++ it wrote |

The compiler's verdict is cached, so an unchanged program is not compiled again.

## What comes back

The route is the decompiler's typed tree for each function, then a class model (`decompile/cpp_l2`), then the C++17 back end's `"cpp"`
rules.

| Part | How it is recovered |
|---|---|
| Classes, bases, virtual functions in table order | Visual C++ run-time type information, x64 and x86 |
| Data members | At their offsets, with padding where needed |
| Constructors and destructors | Base constructors as the initialiser list; where an optimised build inlined them they can come back as `ctor_<rva>` methods |
| Methods no table holds (x86) | The object comes in `ECX`. One a class's own functions call on their object is that class's, or its base's; the others are methods of `Class_<address>`, a class for the functions called on one object |
| Values kept in a register (x86) | Written where they are used: `return f();`, not `v = f(); return v;`. A function that only gives back what a call left, and whose value nobody takes, is `void`, and so is every function of a virtual function's slot when one of them gives nothing back |
| `new`, `delete`, `dynamic_cast`, virtual calls | Named from the runtime's calls and the tables; `cb_vcall<R>(object, slot, ...)` where the class is unknown |
| Arguments pushed for a later call (x86) | `add(l->state(), r, n)` pushes `n` and `r` before it calls `state`: they are given to `add` where it needs all of them. Where the stack can be read in two ways, as in `add(s->weigh(r, 2), l->state(), 9)`, the arguments can come back at the wrong call |
| Objects made before `main` (x86, `CB_CPP_BEFORE_1998=1`) | The C runtime's table of start-up functions says which there are: `Class_X data_43bc08(args);`, a definition outside the functions |
| Windows' structures on the stack (x86, `CB_CPP_BEFORE_1998=1`) | What the system's functions are declared to take: `RECT rectStack_14;` and `rectStack_14.left`, where the code shows separate variables (`decompile/windows_records`: 23 structures) |
| Objects of a class without virtual functions (x86) | The unwinding tables name the destructor; what is called first on such an object in a frame is a constructor. `Class_01796a object_14(a1);`, and no calls of the two |
| What a function gives back (x86, `CB_CPP_BEFORE_1998=1`) | A `char` or a `short` where the code sets only that part of `EAX`. In code built without optimisation, the variable the value was kept in (`result = f(); return result;`); nothing where the code runs into the end |
| Inline functions, variables and conditions of unoptimised code (x86, `CB_CPP_BEFORE_1998=1`) | Visual C++ leaves a jump to the next instruction where an inline function ended: `cb_inlined();`, a function that does nothing, stands there and makes the same jump. Two places in the frame are two variables, whose made-up names are chosen so that Visual C++ 4, which orders a frame by a sum over the names, puts them in those places. One way out for two values is `return a && b ? 1 : 0;` |
| `try`, `catch`, `throw` | From the unwinding tables (x86 FH3, x64 FH4); the handler funclets become the catch blocks |
| `std::string`, `std::vector` | Identified by signature (`config/symbols/runtime_signatures.json`, `std_calls.txt`) and written as library calls |
| The C runtime on x86 | Identified by signature, not decompiled, called by name |
| Vector instructions | Inline functions over `<immintrin.h>`; unknown 16 and 32 byte values are `cb_bytes<N>` |
| Strings and globals | Read from the image |

Class names come from run-time type information. Other names do not: members are `f_<offset>`, virtual functions `vf<slot>`, unnamed
functions `sub_<address>`. The output reads like decompiled code, not the author's source.

### The three tiers

What C++ will not take moves down a tier, by the compiler's own word (`decompile/cpp_check`: Visual C++ `/Zs`, else clang++):

1. Typed C++ (members and free functions).
2. A companion C unit `<name>_c.c`, the same typed tree written as C. The C++ declares every free function `extern "C"`, so each can
   call the other.
3. The decompiler's own C text, in the companion behind `#ifdef CB_RAW_C`: present but not built.

A function kept raw, a processor instruction the engine names as a function and library code the output lacks all become calls to
`cb_raw_missing`: a program that reaches one says what is missing and stops.

## How it is checked

The test programs with known source are in `subsystems/Decompiler/tests/testdata/native_cpp` (`zoo`, `catches`, `strings`, `errors`),
built by `build.cmd` for x64 and x86 at `/O2` and `/Od`.
`frames` and `locals` are programs of 1995: built with Visual C++ 4.0 (`cl /nologo /O2 /GX /GR /MD`), whose constructors and destructors set up their exception
handling themselves.

- `engine.native_cpp.*` converts them, compiles the result with Visual C++, runs it beside the original and compares the printed
  output: `zoo` and `catches` on both targets and both levels, `strings` at `/Od` only, `frames` and `locals` as they are.
- `engine.native_vector.*` compiles one probe program of every vector intrinsic and compares each with the emulator on random
  registers (2,860 calls, none different, in the 3.0.0 notes).
- A 64-bit check lane rebuilds a C++ program as C++ and judges it function by function against the original.

## Results

From the 3.0.0 notes (2026-11-29 build), not measured again:

| Program | Result |
|---|---|
| A large game's 64-bit launcher (6,009 functions judged) | Verified rose from 981 to 1,119, not compiling fell from 85 to 67; 35 functions kept as C, none raw |
| `msvc2017_mixed` (1,400 functions, 32-bit) | 3 kept as C, none raw |
| The launcher's fallbacks | 618 calls to `cb_raw_missing`, 352 of them Windows imports; `sub_0F2A70` and `sub_184480` are used but not defined, and four more names are unchecked |

## Limits

- **Only the small test programs are proved by running.** The launcher's C++ has never been linked or run.
- **Missing functions** can stop a large program at `cb_raw_missing`.
- **Optimised `std::string` and `std::vector`** are not finished: `/O2` inlines their members, and the small-string and growth
  sequences need an idiom matcher in L2. `strings` at `/O2` does not behave the same.
- **Classes with no virtual function** have no run-time type information: on x64 their methods come back as free functions, on x86 as
  methods of a class without a name, `Class_<address>` (where the program has other classes). Two classes can come back as one. `errors.cpp` compiles on
  x64 `/Od` but does not behave the same (3.0.0 notes).
- **Templates** and the **true sizes of classes** (only the layout the code reads) are not recovered.
- **Packed programs** that are not UPX are refused, and a program whose code exists only after its own loader runs cannot be
  converted.
- **C-only calls** (`tolower()`, `sin()`, `round()` where the engine lost an argument register, such as floats in `XMM0`) keep those
  functions in the C companion. Lost `XMM0` arguments are the main cause of functions kept as C.
- **Stack cookie:** the x86 `main` of a program with one returns the cookie check's value as its exit code; fixed for `main` only.
