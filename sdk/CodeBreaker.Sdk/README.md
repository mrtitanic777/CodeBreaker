# CodeBreaker.Sdk

## Purpose

The SDK as CodeBreaker ships it (cbsdk.dll and include/cb), to join CodeBreaker.lib.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_sdk`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.Store.lib, Decompiler.lib, Engine.lib, Formats.Platforms.lib, Formats.Windows.dll, Language.L2.lib, Runtime.lib, Source.lib, Verify.Translate.lib, Verify.lib
