# C++ out for programs written in C++

**The rule (Logan, 2026-11-29):** a program written in C++ comes out as C++. CodeBreaker should not write it as C at all.

## Where it stands

- **Two halves, two owners.**
  - *What `convert` writes* (the deliverable) goes through L2 and the C++17 back end's native rule set: `decompile/cpp_l2` and `cpp17tree::native`, owned by the coordination session's native-C++ agent. Its next fix writes every function into the `.cpp`.
  - *What the win64 check lane compiles and judges* is `decompile/c_text_x64`'s text with `build/functions` (this document's steps 1 and 2, below).
- **What decides C++.** `symbols::cpp_classes::x64::written_in_cpp`: any of RTTI, the C++ standard library (`MSVCP*.dll`), C++ exception handling (`__CxxFrameHandler*`, `_CxxThrowException`), or a decorated name imported or exported. Sea of Thieves' game exe has no RTTI names but imports `MSVCP140`, `__CxxFrameHandler4` and 454 decorated names; its launcher has all four.
- **Measured on the launcher (2026-11-29).** Its 5,576 functions compiled as C++ the plain way failed 5,199 times, for four reasons:
  1. The header itself: `typedef unsigned char bool;` is illegal in C++. This failed every function, out of sight of a count of errors by function file.
  2. Calls through `code` (`typedef uint8 code();`, any arguments in C, none in C++: C2197, 3,664 functions) and to functions declared `uint8 sub_X();` (C2660, 3,161).
  3. `return;` in a function declared to give a value (C2561, 3,079).
  4. Integer/pointer and pointer/pointer assignments without a cast (C2440, 549 functions once the others are gone).

  With the header in its C++ form and variadic declarations, 4,988 of 5,576 compile; the compiler-guided casts and the rest below bring it to 5,354 (96%).

## The steps, each with its gate

1. **C++-valid text, in the check lane — done (2026-11-29).** For a C++ program:
   - **The header in its C++ form:** declarations C's, taking any arguments; `code` variadic; C4716 off; `bool` as C's byte. C++'s `bool` turns every value but 0 into 1, which changed `(bool)param_3` comparisons.
   - **Each function written as C++** (`c_text::as_cpp_function`):
     - its body binds its C name to the C++ function (`/ALTERNATENAME`, as the methods do), so C-style callers link;
     - `return;` in a function giving a value runs off its end, which Visual C++ compiles to C's `return;`, the result register as it is (`return 0;` changed six functions' verdicts);
     - `(*)()` becomes `(*)(...)`.
   - **Compiler-guided repair:** `build::functions::cpp_repair` adds the cast the compiler named, for `'='`, `'initializing'` or `'return'` (C2440), over up to six rounds. A function still rejected is compiled as the C it was (`cpp_as_c`).
   - **Gate, measured:** the launcher, 5,354 of 5,576 functions as C++, gives **981 verified** (C: 981). Nothing that compiled as C stops compiling, except `sub_057160`, whose verdict varies between two C runs too. Three functions go from weak to unverified (`sub_05BEC0`, `sub_0D50E0`, `sub_0DCFD0`); their own code is the same instructions in both builds, so the change is in what they reach, not yet found. One goes from unverified to weak.
2. **Decide C++ from evidence — done for the check lane:** `written_in_cpp` above. The deliverable takes it up in the native-C++ agent's fix.
3. **Classes without RTTI.** Sources of evidence:
   - Decorated names (imports, exports, and a PDB when one is beside the program).
   - Virtual tables found by their stores: a constructor writes a table's address into `[rcx]`.
   - `this` in `rcx`/`ecx`.
   - For Unreal Engine, the engine's own reflection data. `sot-tools/catalog.jsonl` holds Sea of Thieves' class names, which can serve as a name source.
   - **Gate:** a hand-checked sample of recovered classes, with no wrong method assignments.
4. **C++ constructs instead of their lowered forms.**
   - `new` and `delete` for calls to `operator new`/`operator delete`.
   - `this->vf3()` instead of `(*(code **)(*this + 0x18))(this)`.
   - `try`/`catch` from the exception tables (`FuncInfo`).
   - Standard-library functions named: library signatures already identify the CRT; extend them to the MSVC STL.
   - **Gate:** verified counts do not fall, and the result reads as C++ to a person.

## Not covered here

- **Packed programs.** Sea of Thieves' game exe is one (its code is only in memory, after `.boot` has run), so `convert` refuses it with that reason.
- **UPX.** Programs packed by UPX are unpacked first (`formats/upx`), then converted by these same rules.
