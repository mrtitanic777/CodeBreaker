# Core.BuildTools

## Purpose

The tools that make programs from C source, a part of `Core.dll`: WinCompiler, CodeBreaker's own compiler with its linker, assembler and resource compiler, and
OpenWatcom's linker, `wlink` (`src/build/x86link`), run inside the process (`build/tools.hpp`). A run behaves as the program would.
Every run has its own state and its own folder, so any number go at once, each on its own thread. They run on Windows and Linux: what `wlink`
calls of Windows' C library is given elsewhere by `src/build/host/Posix`, and the same input makes the same file on both.

Programs reach it through the kernel's `Bd` functions (`CbBuild.h`); C++ code uses `build/own_tools.hpp` and `build/period_link.hpp`
(Build), which call them.

`src/build/x86link` is OpenWatcom's source, kept close to its origin; it has an `OPEN_WATCOM.md`.

`src/build/codegen16` is the 16-bit code generator of WinCompiler, CodeBreaker's own compiler: its front end (`src/build/front`) hands it each function, and it writes what Microsoft C 8
would ([own-compiler.md](../../docs/development/own-compiler.md)). `src/build/masm` is its assembler, for the language of Microsoft's MASM 6; the bytes of the
instructions come from `Core.Assembler`.

## Exports

None: it is linked into `Core.dll` only.

## Dependencies

Core.Assembler.lib
Runtime.lib
