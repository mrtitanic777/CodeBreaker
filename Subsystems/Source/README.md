# Source

## Purpose

The source writers: placement, assembly listings and each platform's source tree.

Migrated from CodeBreaker's `src/source` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_source`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Build.lib, Compare.lib, Core.Base.lib, Core.Jobs.lib, Core.Knowledge.lib, Core.Store.lib, Decompiler.lib, Emulator.lib, Engine.lib, Formats.Platforms.lib, Formats.lib, Language.lib, Recompile.lib, Runtime.lib, Symbols.lib, Toolchain.lib, Verify.lib
