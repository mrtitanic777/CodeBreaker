# Decompiler.Arm

## Purpose

The ARM processors: AArch64 with its SIMD, ARM and Thumb with Thumb-2 and NEON, and the extensions.

Split from `Subsystems/Decompiler`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`decompile/<x>.hpp`), and it is built into the static library `cb_decompile` with `Subsystems/Decompiler` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Runtime.lib, Toolchain.lib
