# Build

## Purpose

Building programs again from source: the assemblers, the x86 compiler and linker, and disc and boot images.

Migrated from CodeBreaker's `src/build` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_build`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Store.lib, Decompiler.lib, Formats.Platforms.lib, Formats.lib, Language.lib, Runtime.lib, Symbols.lib, Toolchain.lib, Verify.Exact.lib
