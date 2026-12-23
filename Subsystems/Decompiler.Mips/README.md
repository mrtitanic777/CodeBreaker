# Decompiler.Mips

## Purpose

The MIPS processors: R3000 to R4300, the PS2's Emotion Engine, the PSP's Allegrex and the N64's RSP.

Split from `Subsystems/Decompiler`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`decompile/<x>.hpp`), and it is built into the static library `cb_decompile` with `Subsystems/Decompiler` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Runtime.lib, Toolchain.lib
