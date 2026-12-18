# Core.Store

## Purpose

The function store: bodies, verdicts and versions of every function CodeBreaker has read.

Migrated from CodeBreaker's `src/store` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_store`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Compare.lib, Core.Base.lib, Core.Knowledge.lib, Formats.lib, Runtime.lib
