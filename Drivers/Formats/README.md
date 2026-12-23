# Formats

## Purpose

Every binary, archive, image and console format CodeBreaker reads and writes (to be split into one driver per format).

Migrated from CodeBreaker's `src/formats` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_formats`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Knowledge.lib, Formats.Archives.dll, Formats.Consoles.dll, Formats.Windows.dll, Formats.Xbox.dll, Runtime.lib
