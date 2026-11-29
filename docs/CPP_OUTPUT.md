# C++ out for programs written in C++

**The rule (Logan, 2026-11-29):** a program written in C++ comes out as C++. CodeBreaker should not write it as C at all.

## Where it stands

- **What exists.**
  - `symbols/cpp_classes` reads MSVC run-time type information (RTTI), for x64 and PowerPC.
  - `decompile/cpp_text_x64` declares those classes and writes the functions the RTTI ties to them as members.
  - The win64 check lane compiles those members with `/TP`.
  - `as_c` writes a `.cpp` only when at least one member was recovered. Everything else comes out as C.
- **What decides C++ today.** Only RTTI does. A program built without it gets C, even when its imports say C++.
  - Unreal Engine games turn RTTI off by default. Sea of Thieves' game exe has no RTTI names, yet it imports `MSVCP140`, `__CxxFrameHandler4` and 454 decorated `?name@@` symbols.
- **The test that failed (2026-11-29).** I compiled every function of a C++ program as C++. On Sea of Thieves' launcher, verified functions fell from 981 of 6,009 to 0, and all 5,576 stopped compiling. The change was reverted. The decompiler's text is C, and C++ rejects three things it does:
  1. Integer-to-pointer and pointer-to-integer assignments without a cast (`int4 *p = xVar;`, `xVar = &local;`). This is C2440, by far the most common.
  2. Calls through `code`, which is `typedef uint8 code();`. In C that takes any arguments; in C++ it takes none (C2197). The member path already declares `code(...)` under `__cplusplus`.
  3. `void *` to `T *` without a cast, and names that are C++ keywords (`this`, `new`, `class`, `delete`, `template`, `operator`).

## The steps, each with its gate

1. **C++-valid text.** Give the C writer a C++ dialect that casts at every integer/pointer boundary. At each assignment, argument and return, the decompiler knows both types, so it can write `(T)`. Make `code` variadic, cast `void *`, and rename identifiers that are keywords.
   - **Gate:** the launcher, compiled entirely as `/TP`, keeps all 981 verified functions, and none of its 5,492 compiling functions stops compiling.
   - **Open decision:** this could be the C writer's own dialect, or it could go through the L2 hub's C++17 back end (`convert --to cpp17`, which is already proved by running both versions). Under the one-engine-per-role rule, it should be whichever of the two is the C++ printer going forward.
2. **Decide C++ from evidence, not from RTTI alone.** The program counts as C++ when it has any of these: RTTI; the C++ standard library (`MSVCP*.dll`); C++ exception handling (`__CxxFrameHandler*`, `_CxxThrowException`); or a decorated name it imports or exports.
   - Then write `<name>.cpp`, and have the check lane compile every function `/TP`. This is the change that was reverted; it lands again only after step 1 passes its gate.
   - **Gate:** step 1's numbers hold, and a C program is still detected as C (lz32, and the C corpus).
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
