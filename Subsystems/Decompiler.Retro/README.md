# Decompiler.Retro

## Purpose

The 8- and 16-bit processors of consoles and home computers: 6502, 65816, HuC6280, Z80, SM83, 6809, 68000, CP1610, F8, 8048, SH-2/SH-4, V810, TLCS-900.

Split from `Subsystems/Decompiler` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`decompile/<x>.hpp`), and it is built into the static library `cb_decompile` with `Subsystems/Decompiler` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Analysis.lib, Core.Base.lib, Core.Knowledge.lib, Core.Store.lib, Formats.Platforms.lib, Formats.lib, Language.lib, Runtime.lib, Symbols.lib, Toolchain.lib
