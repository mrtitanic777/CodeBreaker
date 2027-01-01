# Toolchain

## Purpose

Where each period compiler and assembler is and how it runs (CodeBreaker's own, Microsoft C 6, MASM), and their DOS hosting.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_toolchain`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Assembler.lib (the headers of a run), Core.Base.lib, Core.dll, Formats.Windows.dll, Runtime.lib
