# Toolchain

## Purpose

Where each period compiler and assembler is and how it runs (OpenWatcom, Microsoft C 6, MASM), and their DOS hosting.

A library linked into the program (RULES.md, "Linked components"), built by `Migration/Build.cmake` as `cb_toolchain`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Formats.Windows.dll, Runtime.lib
