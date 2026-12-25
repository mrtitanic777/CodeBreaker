# Verify

## Purpose

Behavioural equivalence: running the original and the rebuild and comparing them, lane by lane.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_verify`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Build.lib, Core.Base.lib, Core.Jobs.lib, Core.Knowledge.lib, Core.Store.lib, Decompiler.lib, Emulator.lib, Formats.Archives.dll, Formats.Media.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.lib, Java.lib, Language.Java.lib, Language.L2.lib, Runtime.lib, Symbols.lib, Toolchain.lib
