# Decompiler

## Purpose

The decompiler: the SLEIGH engine, every instruction set's lane, and the C and C++ writers (to be split into one subsystem per instruction set).

Migrated from CodeBreaker's `src/decompile` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_decompile`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Core.Base.lib, Core.Knowledge.lib, Decompiler.PowerPC.lib, Decompiler.Retro.lib, Formats.Consoles.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.Xbox.dll, Formats.lib, Language.L2.lib, Runtime.lib, Symbols.lib, Toolchain.lib
