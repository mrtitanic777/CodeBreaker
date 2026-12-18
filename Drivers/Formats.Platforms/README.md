# Formats.Platforms

## Purpose

What CodeBreaker knows of each target machine (Win16, VxD, consoles), beside the formats that carry it.

Migrated from CodeBreaker's `src/platforms` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_platforms`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Formats.lib, Runtime.lib, Source.lib
