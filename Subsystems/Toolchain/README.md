# Toolchain

## Purpose

Where each period compiler and assembler is and how it runs (OpenWatcom, Microsoft C 6, MASM), and their DOS hosting.

Migrated from CodeBreaker's `src/toolchain` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_toolchain`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Formats.lib, Runtime.lib, Symbols.lib
