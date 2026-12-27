# Port

## Purpose

Porting recovered source to modern compilers: the commands `port` and `port-check` ([docs/guides/port.md](../../docs/guides/port.md)).

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_port`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.Store.lib, Language.lib, Runtime.lib, Verify.Exact.lib
