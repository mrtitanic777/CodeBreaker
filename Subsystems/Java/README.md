# Java

## Purpose

Class files and jars, bytecode to L2, Fernflower and the Minecraft ports.

Migrated from CodeBreaker's `src/java` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_java`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, Formats.Archives.dll, Formats.Media.dll, Formats.Windows.dll, Formats.Xbox.dll, Language.Java.lib, Language.L2.lib, Language.lib, Runtime.lib
