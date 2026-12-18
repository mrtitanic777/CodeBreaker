# Recompile

## Purpose

Static recompilation: the Xbox 360 recompiler and its title projects.

Migrated from CodeBreaker's `src/recompile` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_recompile`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Store.lib, Decompiler.lib, Formats.Platforms.lib, Formats.lib, Runtime.lib, Source.lib, Symbols.lib, Xbox360.lib
