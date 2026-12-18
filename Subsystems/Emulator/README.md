# Emulator

## Purpose

Running programs: the emulators, the tracer and the p-code machine.

Migrated from CodeBreaker's `src/emulate` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_emulate`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Knowledge.lib, Decompiler.lib, Engine.lib, Formats.Platforms.lib, Formats.lib, Runtime.lib, Source.lib, Symbols.lib, Verify.lib
