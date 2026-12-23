# Build

## Purpose

Building programs again from source: the assemblers, the x86 compiler and linker, and disc and boot images.

A library linked into the program (RULES.md, "Linked components"), built by `Migration/Build.cmake` as `cb_build`.
The compilers and the linker in `src/build/x86cc` and `src/build/x86link` are OpenWatcom's source, kept apart as it came.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Decompiler.lib, Formats.Media.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.lib, Language.L2.lib, Runtime.lib, Toolchain.lib, Verify.Exact.lib
