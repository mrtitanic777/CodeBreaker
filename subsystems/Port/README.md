# Port

## Purpose

Porting recovered source to modern compilers.

A library linked into the program (RULES.md, "Linked components"), built by `migration/Build.cmake` as `cb_port`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.Store.lib, Language.lib, Runtime.lib, Verify.Exact.lib
