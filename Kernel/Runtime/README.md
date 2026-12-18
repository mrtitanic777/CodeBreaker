# Runtime

## Purpose

The C++ helpers every component uses: files, errors, text, bytes, JSON, logging, the environment, processes, sockets, crypto and the test framework.

Migrated from CodeBreaker's `src/core` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_core`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Decompiler.lib
