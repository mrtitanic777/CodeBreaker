# Decompiler.PowerPC

## Purpose

PowerPC with the Xbox 360's VMX128, and the Xbox 360's GPU programs (Xenos shaders, effects) as HLSL.

Split from `Subsystems/Decompiler`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`decompile/<x>.hpp`), and it is built into the static library `cb_decompile` with `Subsystems/Decompiler` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Formats.Xbox.dll, Runtime.lib, Toolchain.lib
