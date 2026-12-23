# CodeBreaker.Sdk

## Purpose

The SDK as CodeBreaker ships it (cbsdk.dll and include/cb), to join CodeBreaker.lib.

Migrated from CodeBreaker's `src/sdk` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_sdk`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Core.Store.lib, Decompiler.lib, Engine.lib, Formats.Windows.dll, Formats.lib, Language.L2.lib, Language.lib, Runtime.lib, Source.lib, Verify.lib
