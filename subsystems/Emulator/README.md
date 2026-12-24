# Emulator

## Purpose

Running programs: the emulators, the tracer and the p-code machine.

A library linked into the program (RULES.md, "Linked components"), built by `migration/Build.cmake` as `cb_emulate`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.Knowledge.lib, Decompiler.Arm.lib, Decompiler.Mips.lib, Decompiler.Retro.lib, Decompiler.lib, Formats.Consoles.dll, Formats.Platforms.lib, Formats.Windows.dll, Runtime.lib, Symbols.lib
