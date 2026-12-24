# Core.Decompiler

## Purpose

The decompiler engine, linked into `Core.dll` (its `Dc` functions, `CbDecompiler.h`) and into `decompiler.exe`.

| Source, under `src/decompile/engine` | Holds |
|---|---|
| `core/` | the decompiler core: Ghidra's, with our changes (`docs/design/decompiler-fork.md`) |
| `session.hh` | an opened program: its description read once, and analyses that stay ready between functions |
| `governor.hh` | the account of the memory the engine holds, and the limits on one function |
| `decompiler.cc` | the program: a description in, every function's C out |
| `sleigh_*`, `pcode_emulator`, `capstone_*` | one instruction reader, assembler and emulator over the same descriptions |

## Exports

Its C++ headers, under `include/`. The C functions are Core.dll's.

## Dependencies

Runtime.lib
