# Xbox360

## Purpose

The Xbox 360 runtime that recompiled programs link, and its system libraries (built by its own CMake files).

Migrated from CodeBreaker's `src/xbox360` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library ``. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

None
