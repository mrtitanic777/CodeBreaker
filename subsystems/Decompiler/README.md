# Decompiler

## Purpose

The decompiler: the SLEIGH engine, every instruction set's lane, and the C and C++ writers (to be split into one subsystem per instruction set).

A library linked into the program (RULES.md, "Linked components"), built by `migration/Build.cmake` as `cb_decompile`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Analysis.lib, Core.Base.lib, Core.Knowledge.lib, Decompiler.PowerPC.lib, Decompiler.Retro.lib, Formats.Consoles.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.Xbox.dll, Formats.lib, Language.L2.lib, Runtime.lib, Symbols.lib, Toolchain.lib
