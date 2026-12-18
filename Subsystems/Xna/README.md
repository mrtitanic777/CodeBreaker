# Xna

## Purpose

XNA games: content, effects and their ports.

Migrated from CodeBreaker's `src/xna` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_xna`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Store.lib, Decompiler.lib, DotNet.lib, Formats.lib, Java.lib, Runtime.lib
