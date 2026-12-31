# CodeBreaker.exe, as one file

## Purpose

What a download holds: one program, with everything that the other form of the build has in files side by side. The source is the same. Every
DLL's code is compiled once, as objects; the DLL is linked from them, and so is this program.

- **The DLLs in it.** It exports their functions, each under its DLL's ordinal plus the number `component.json` gives that DLL
  (`"base"`), as `xboxkrnl.exe` exports the kernel's. `CbProgram_GetPartName` says which parts are inside.
  [parts.hpp](../../kernel/Runtime/include/core/parts.hpp) and `CbPlatform_LoadModule` then find a part here when it is not beside the program.
- **The programs in it.** Judge, Worker, decompiler and pcodecheck are this file started again under their names
  (`src/PartProgram.cpp`), each in a process of its own, as before.
- **The memory.** The program has one allocator, which tells the decompiler's governor what its threads hold.

The other form stays the wall between the parts: there, a part that reaches into another's insides does not link.

## Exports

`CbProgram_GetPartName`, and every export of the DLLs in it.

## Dependencies

CodeBreaker.App.lib, Core.Decompiler.lib, Runtime.lib, and its parts.
