# Symbols.Naming

## Purpose

The naming pipeline: putting a function's names together, identification, proposals.

Migrated from CodeBreaker's `src/naming` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_naming`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Build.lib, Core.Base.lib, Core.Knowledge.lib, Core.Store.lib, Decompiler.lib, Engine.lib, Formats.Platforms.lib, Formats.lib, Runtime.lib, Source.lib, Symbols.lib, Toolchain.lib
