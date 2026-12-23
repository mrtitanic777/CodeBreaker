# Language

## Purpose

L2 and the translator: front ends, the typed tree and every language back end (to be split into Language.L2 and one subsystem per language).

Migrated from CodeBreaker's `src/translate` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_translate`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Language.CSharp.lib, Language.Java.lib, Language.L2.lib, Runtime.lib
