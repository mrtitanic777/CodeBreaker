# Compare

## Purpose

Matching two builds of a program function by function.

Migrated from CodeBreaker's `src/compare` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_compare`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Core.Base.lib, Core.Jobs.lib, Core.Store.lib, Decompiler.lib, Formats.Platforms.lib, Formats.lib, Runtime.lib, Symbols.lib
