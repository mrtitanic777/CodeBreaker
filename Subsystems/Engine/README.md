# Engine

## Purpose

The per-lane pipelines and the loop that drives them (to become subsystem registrations and Core's request routing).

Migrated from CodeBreaker's `src/engine` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_engine`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Build.lib, Core.Base.lib, Core.Jobs.lib, Core.Knowledge.lib, Core.Store.lib, Decompiler.PowerPC.lib, Decompiler.Retro.lib, Decompiler.lib, Emulator.lib, Formats.Archives.dll, Formats.Consoles.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.Xbox.dll, Formats.lib, Java.lib, Language.L2.lib, Runtime.lib, Source.lib, Symbols.Naming.lib, Symbols.lib, Toolchain.lib, Verify.Exact.lib, Verify.lib
