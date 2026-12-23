# DotNet

## Purpose

The .NET metadata reader and the decompiler ported from ILSpy.

Migrated from CodeBreaker's `src/dotnet` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `cb_dotnet`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Formats.Archives.dll, Formats.Windows.dll, Java.lib, Language.CSharp.lib, Language.Java.lib, Language.L2.lib, Runtime.lib
