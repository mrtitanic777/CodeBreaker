# Invert

## Purpose

Compiler models that recover source from what a known compiler wrote.

Migrated from CodeBreaker's `src/invert` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_invert`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Decompiler.lib, Formats.Platforms.lib, Formats.lib, Runtime.lib, Symbols.lib, Toolchain.lib, Verify.Exact.lib
