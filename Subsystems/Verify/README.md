# Verify

## Purpose

Behavioural equivalence: running the original and the rebuild and comparing them, lane by lane.

Migrated from CodeBreaker's `src/verify` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_verify`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Build.lib, Core.Base.lib, Core.Jobs.lib, Core.Knowledge.lib, Core.Store.lib, Decompiler.lib, Emulator.lib, Formats.Platforms.lib, Formats.lib, Java.lib, Language.lib, Runtime.lib, Source.lib, Symbols.lib, Toolchain.lib
