# CodeBreaker.App

## Purpose

The program: codebreaker.exe's commands, the window, the MCP and HTTP servers (to join the CodeBreaker shell).

Migrated from CodeBreaker's `src/app`, `src/ui` as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `codebreaker`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Build.lib, Compare.lib, Core.Base.lib, Core.Jobs.lib, Core.Knowledge.lib, Core.Store.lib, Decompiler.PowerPC.lib, Decompiler.lib, Engine.lib, Formats.Archives.dll, Formats.Media.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.Xbox.dll, Formats.lib, Invert.lib, Java.lib, Language.CSharp.lib, Language.Python.lib, Language.lib, Recompile.lib, Runtime.lib, Source.lib, Symbols.Naming.lib, Symbols.lib, Toolchain.lib, Verify.Coverage.lib, Verify.Exact.lib, Verify.lib, Xna.lib
