# Engine

## Purpose

The per-lane pipelines and the loop that drives them (to become subsystem registrations and Core's request routing).

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_engine`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Analysis.lib, Build.lib, Core.Base.lib, Core.Jobs.lib, Core.Knowledge.lib, Core.Store.lib, Core.dll, Decompiler.PowerPC.lib, Decompiler.Retro.lib, Decompiler.lib, Emulator.lib, Formats.Archives.dll, Formats.Consoles.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.Xbox.dll, Formats.lib, Java.lib, Language.L2.lib, Runtime.lib, Source.lib, Symbols.Naming.lib, Symbols.lib, Toolchain.lib, Verify.Exact.lib, Verify.lib
