# Core.Assembler

## Purpose

The x86 assembler, a part of `Core.dll`: x86asm, a C++ port of NASM's engine with a MASM-compatible mode
([how it works](../../docs/design/compiler-tools.md#x86asm-the-assembler)). A run is wholly in memory: it reads the files it is given, or asks
its caller for them, and gives back the files it wrote. Runs share nothing, so any number go at once. It runs on every system.

Programs reach it through the kernel's `BdAssembleSource` (`CbBuild.h`); C++ code uses `toolchain/x86asm/x86asm.hpp` (Toolchain), which calls it.

`src/x86asm/LICENSE.txt` is NASM's licence.

## Exports

None: it is linked into `Core.dll` only.

## Dependencies

Runtime.lib
