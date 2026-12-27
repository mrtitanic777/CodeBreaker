# Verify.Translate

## Purpose

Translated programs judged: a program and its translation to another language run side by side, and the languages' conformance.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_conform`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Build.lib, Core.Base.lib, DotNet.Client.lib, Java.lib, Language.CSharp.lib, Language.Go.lib, Language.Java.lib, Language.L2.lib, Language.Python.lib, Language.Rust.lib, Language.Swift.lib, Language.lib, Runtime.lib
