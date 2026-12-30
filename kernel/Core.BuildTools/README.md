# Core.BuildTools

## Purpose

The tools that make programs from C source, a part of `Core.dll`: OpenWatcom's C compilers, `wcc` for 16-bit x86 code and `wcc386` for 32-bit
(`src/build/x86cc`), and its linker, `wlink` (`src/build/x86link`), run inside the process (`build/tools.hpp`). A run behaves as the program would.
Every run has its own state and its own folder, so any number go at once, each on its own thread. They run on Windows and Linux: what they
call of Windows' C library is given elsewhere by `src/build/host/Posix`, and the same input makes the same file on both.

Programs reach it through the kernel's `Bd` functions (`CbBuild.h`); C++ code uses `build/x86cc/x86cc.hpp` and `build/x86link/x86link.hpp`
(Build), which call them.

Both folders are OpenWatcom's source, kept close to its origin; each has an `OPEN_WATCOM.md`.

`src/build/codegen16` is the 16-bit code generator of WinCompiler, CodeBreaker's own compiler: with `-zmsc`, `wcc` hands it each function, and it writes what Microsoft C 8
would ([own-compiler.md](../../docs/development/own-compiler.md)). `src/build/masm` is its assembler, for the language of Microsoft's MASM 6; the bytes of the
instructions come from `Core.Assembler`.

## Exports

None: it is linked into `Core.dll` only.

## Dependencies

Core.Assembler.lib
Runtime.lib
