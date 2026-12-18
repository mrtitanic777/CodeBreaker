# Analysis

## Purpose

Facts about a module: call graph, classes, calling conventions, globals, strings, structures.

Migrated from CodeBreaker's `src/analyze` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_analyze`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Knowledge.lib, Formats.Platforms.lib, Formats.lib, Runtime.lib, Symbols.lib
