# Core.Knowledge

## Purpose

The knowledge base: API and library facts, values, the program database's tables.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_knowledge`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.dll (the database, through `CbKnowledge.h`), Runtime.lib
