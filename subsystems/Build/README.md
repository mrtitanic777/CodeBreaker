# Build

## Purpose

Building programs again from source: the assemblers, the build of whole modules, and disc and boot images.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_build`.
The C compiler and the linkers are the kernel's (`Core.BuildTools`): `build/own_front.hpp`, `build/own_tools.hpp` and `build/period_link.hpp` call its `Bd` functions.

`build MODULE --microsoft` builds a 32-bit module a second time, with the Microsoft tools of its day (`module_microsoft.hpp`): the
compiler and linker the version in its header says, MASM for what was kept as instructions, and the resource compiler of the same kit.
It says how many functions have the original's bytes again. The build with WinCompiler comes first and stays the one that is judged.

A C++ program's C++ is compiled too (`microsoft_cpp.hpp`), with each of the settings such programs were built with. A function whose C++ gives
the original's code, and whose names are at the original's addresses, is taken from the C++: its C, where that gives other code, is left out. Its
addresses are the build's, so the C++ need not be complete for the program to link.

`swift_program.hpp` makes a Windows program from Swift source, with these same tools and nothing else (`codebreaker compile PROGRAM.swift`).

`src/build/compare` measures the 16-bit half of WinCompiler, CodeBreaker's own compiler (`cb_compiler_compare`): its code beside Microsoft C 8's, byte for byte, and random programs
run ([own-compiler.md](../../docs/development/own-compiler.md)).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.BuildTools.lib, Core.dll, Decompiler.lib, Formats.Media.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.lib, Language.L2.lib, Language.Swift.lib, Runtime.lib, Symbols.lib, Toolchain.lib, Verify.Exact.lib
