[Documentation](../README.md) / Xbox 360

# The Xbox 360 toolchain

This page says how the Xbox 360's own build tools turn C and C++ into a title, stage by stage, and which of those facts
CodeBreaker's PowerPC lane depends on.

## At a glance

| Question | Answer |
|---|---|
| The chain | `cl.exe`, then `c1` and `c1xx`, then `c2`, then `link.exe`, then `imagexex` |
| The compiler | Visual C++ 10 (16.00.11886), with the 128-register vector file switched on |
| What the lane uses | The driver's defaults, VMX128 encodings, shared register save runs, relocation types, and the linker's folding |
| Where the facts came from | A study of the SDK's tools, made on the author's own SDK and checked against what the tools emit |
| The biggest limit | The findings describe one SDK version. Nothing from the SDK is in the repository |

**Jump to:** [The chain](#the-chain) · [What the lane takes from each stage](#what-the-lane-takes-from-each-stage) ·
[The other tools of the SDK](#the-other-tools-of-the-sdk) · [Limits](#limits)

The study covered the compiler driver (`cl.exe`), the front ends (`c1.dll`, `c1xx.dll`), the back end (`c2.dll`), the linker
(`link.exe`) and the packager (`imagexex.exe`).

The tools and their decompiles belong to Microsoft. They stay on the machine that has the SDK and are never committed
([What isn't in the repository](../development/not-in-repo.md)). This page keeps only the findings, in our own words.

## The chain

Each stage hands its output to the next:

```text
source.c / .cpp
  cl.exe        reads the options and loads each phase DLL in-process
  c1 / c1xx     preprocess, parse, semantics; write the program as an IL byte stream
  c2            reads the IL; optimizes; allocates registers; selects PowerPC and VMX128; writes .obj
  link.exe      resolves symbols; /OPT:REF then /OPT:ICF; lays out a big-endian PowerPC PE
  imagexex      packs the PE as an XEX2 (compressed, page-hashed, signed)
```

CodeBreaker works this chain backwards:

1. `drivers/Formats.Xbox/src/formats/xex` unpacks the XEX2 to the PE, the basefile ([XEX files](xex.md)).
2. `drivers/Formats.Xbox/src/powerpc_image.cpp` reads the PE.
3. The decompiler turns the PE's functions back into C.
4. `subsystems/Build/src/functions.cpp` compiles that C with the same `cl.exe` and links it with the same `link.exe`.
5. `subsystems/Verify/src/lanes/powerpc.cpp` runs both images side by side.

## What the lane takes from each stage

### The driver's defaults

Every compile gets these from `cl.exe` before the user's own options:
`-D_M_PPCBE -D_XBOX_VER=200 -QVMX128 -Zp8 -fp:fast -Gd -Ob0 -Ot -ML`. The compiler is Visual C++ 10 (16.00.11886).

So a title's code is `__cdecl`, packs structures to 8 bytes, does not inline unless told to, and has the 128-register vector file
switched on. CodeBreaker compiles through the same driver, so the defaults come along without being named.

`match <module> --try` (the `match` command) finds the switches a module was built with. On the SDK's `hud` sample, `/O1` matched
46 functions exactly and `/O2` matched 45 (measured once, not repeated).

### VMX128

The Xenon has 128 vector registers. AltiVec's encodings (primary opcode 4, 5-bit register fields) can name only 32 of them. So each
vector operation also has a `*128` form in primary opcodes 5 and 6, with each 7-bit register number split across several fields.

In the compiler's machine description every AltiVec operation is followed by its `*128` twin, which has its own operand-format
class and encoding word. The back end picks the twin whenever the register allocator puts a value in `v32` to `v127`, and the
allocator colours the whole 128-register file. That is why most vector code in a title is `*128` code (Minecraft: 33,163 of its
38,074 vector words).

- The decode table is `subsystems/Decompiler.PowerPC/src/vmx128.cpp` (77 rows). Its base encodings agree with the compiler's own table:
  `vperm128 14000000`, `vor128 140002D0`, `vand128 14000210`, `vxor128 14000310`.
- The SLEIGH description (`PowerPC:BE:64:Xenon`) is generated from that table.
- `vsel128` has an operand-format class of its own, because its destination is also the selector. The table writes it as
  `(vA & ~vD) | (vB & vD)`.
- The compiler lists two names that the decoder spells differently: `vmr128`, a move (`vor128` with both sources the same), and
  `dcbz128`, the 128-byte cache-line clear, which the decoder prints by its POWER name `dcbzl`.

### Register allocation

`c2` colours with a graph-colouring allocator, run once per register class: 32 general, 32 floating-point and 128 vector registers.
It saves callee-saved registers through shared helper runs (`__savegprlr` and `__restgprlr`, and the runs that save `stfd` and
`lfd` registers).

A function calls into those runs instead of saving inline, and often leaves by jumping into the restore run instead of ending in
`blr`. `powerpc_image.cpp` treats these runs as part of their callers, and `match` accepts that tail jump as a function's end.

### Instruction selection

`c2` routes each of 174 IL operations through 41 handlers to its PowerPC form, with strength reductions (`a * 4` becomes `slwi`).
This is the gradient that `repair` searches along: the C that compiles back to the original bytes is the C whose operations select
the same instructions.

### Objects

`c2` writes COFF with big-endian code and little-endian headers. Every place the linker fills in is a relocation of one of the
PowerPC types:

| Relocation type | What the linker fills in |
|---|---|
| `REL24`, `ADDR24` | The 24-bit distance of `b` and `bl` |
| `REL14`, `ADDR14` | The 14-bit field of `bc` |
| `REFHI`, `REFLO`, `ADDR16`, `TOCREL*`, `SECREL16` | A 16-bit half of an address (`lis` and `addi`, loads and stores) |
| `ADDR32`, `SECREL` | A whole word |

`match` masks exactly those bits and keeps comparing the opcode and registers of a relocated instruction. Labels inside a
function (`$M...`, storage class 6) are not function symbols.

### The linker

`/OPT:REF` runs first and drops what nothing references. `/OPT:ICF` then folds sections with identical contents into one, keyed by
a content hash. So one body in a title can stand for several functions of the source, and those functions can no longer be told
apart: the image keeps one address for all of them.

A function's `.pdata` record gives its length, the length of its prologue and whether it has an exception handler. A record's
length can take in the padding after the function and a small leaf function that has no record of its own. `match` therefore ends
a function at the first zero word.

### C++

Run-time type information sits beside each virtual table. The locator (signature 0) before the table points at the type
descriptor, which holds the decorated class name. Where that chain survives, `powerpc_image.virtual_methods` names every slot
(`Class_vfN`). C++ names use Microsoft's decoration scheme, which `subsystems/Symbols/src/demangle.cpp` reads.

### The packager

The XEX2 container (zero-omitted pages, LZX, AES, the page-hash chain, the signature) is the subject of [XEX files](xex.md).

## The other tools of the SDK

The same study covers the tools around the build chain.

- **The shader compiler** (`fxc`, `vsa`, `psa`) turns HLSL into Xenos GPU microcode. The microcode is the console's second
  instruction set: 96-bit ALU words that pair a vector and a scalar operation, plus fetch and control-flow words.
  `subsystems/Decompiler.PowerPC/include/decompile/xenos_hlsl.hpp` reads it.
- **The patch builder** (`deltaxex`): a title update is an LZX delta over the decompressed base image.
- **The audio encoder** (`xma2encode`) writes the XMA2 container. The XMA reader is in `drivers/Formats.Xbox/src/xbox/`.
- **The UI compiler** (`XuiTool`) turns `.xui` scenes into XUR files. `drivers/Formats.Xbox/src/xbox/xur.cpp` reads them.

## Limits

- The findings describe the SDK version the study used (the compiler is 16.00.11886). Another SDK build may differ.
- Nothing from the SDK is in the repository. Compiling with the same driver needs the SDK on your
  machine (the setting `xbox360_sdk`).
