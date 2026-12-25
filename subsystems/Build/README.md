# Build

## Purpose

Building programs again from source: the assemblers, the build of whole modules, and disc and boot images.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_build`.
The C compilers and the linker are the kernel's (`Core.BuildTools`): `build/x86cc/x86cc.hpp` and `build/x86link/x86link.hpp` call its `Bd` functions.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Core.BuildTools.lib, Core.dll, Decompiler.lib, Formats.Media.dll, Formats.Platforms.lib, Formats.Windows.dll, Formats.lib, Language.L2.lib, Runtime.lib, Toolchain.lib, Verify.Exact.lib
