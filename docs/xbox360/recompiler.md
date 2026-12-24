[Documentation](../README.md) / [Xbox 360](README.md) / Recompiler

# The Xbox 360 recompiler

The recompiler translates a whole PowerPC program ahead of time into C++ that a PC runs as native code. There is one translator,
which works from the instructions' p-code. To run it on a game, see [Games](games.md).

```text
title (XEX, package, disc)          recompile/title, the XEX engine
  -> image and facts                recompile/discover, function_list, switches, config
  -> p-code for each instruction    the Xenon's SLEIGH description
  -> C++ for each function          recompile/pcode_emit, pcode_emit_vmx, emit
  -> a project                      recompile/driver, x360project
```

The sources are in `subsystems/Recompile`.

## The analysis

- **Every function, sized,** including those `.pdata` leaves out. In order: the register save and restore runs, the
  configuration's functions, `.pdata`, SEH filter funclets and code addresses in data right after a function's end, every `bl`
  target, and the gaps between what was found (`function_list`).
- **The save and restore runs** (`__savegprlr_14` to `__restvmx_64`), found by their code, and the C runtime's `setjmp` and
  `longjmp`, found by the jump buffer they use.
- **Switch tables:** `switches` walks back from every `bctr` and evaluates CTR symbolically (`codebreaker switch-tables` writes
  them out).
- **Which registers are locals.** Non-volatile registers stay in the context, because a compiler-generated `__finally` block is
  called with `bl` and reads its parent's `r30` and `r31`.
- `.reloc` is not read as data, so a code pointer that appears only there is not a function root.

The analysis also uses the disassembler (`core/capstone_api`) and the VMX128 table (`decompile/vmx128`); the translator reads every word with SLEIGH.

## The translator and its output form

The runtime depends only on this form:

- `void sub_X(PPCContext& ctx, uint8_t* base)`, one statement per instruction. The runtime calls `__imp__sub_X`, with a weak
  `sub_X` in front, so a host function named `sub_X` replaces it.
- Guest memory is one flat big-endian 4 GB space, reached through `PPC_LOAD_*` and `PPC_STORE_*`.
- Every function takes the whole context, so any branch target can be a function and a branch to it a tail call.
- A `bctr` through a table becomes a `switch`; other indirect calls go through one table, which the function mappings fill.
- The context's layout is set by the title's `ppc_config.h`. The runtime must be built with the same settings.
- `midasm_hook` entries put host code at single instructions.

Instruction meanings come from `ppc_64_xenonexact_be.sla`, built from `ppc_64_xenon_be.slaspec` with `XENON_EXACT` set. It gives
what the console computes where the stock description differs: 32-bit record forms and carries, `divw`, `mulhw`, the vector
element loads, fused multiply-adds with one rounding and PowerPC's NaN rules, and `lwarx`/`stwcx.` as a reservation (item L12 in
[Decompiler core](../design/decompiler-fork.md)). The decompiler's descriptions are unchanged.

Facts about the description that the translator depends on:

- A condition field is one packed byte in the description and four bytes in the context, so a register table says how each is
  read and written (also XER's bits and the FPSCR).
- Floating-point operations touch about 25 single-bit FPSCR registers that the context does not keep. Writes are dropped and
  reads are an error. `mtfsf` and other writes of the FPSCR's controls are kept.
- `bl` also copies r2 to `r2Save`, which the context does not have.
- Vector operations are user operations. They are written as SIMDe code on the context's vectors, under the VMX flush mode,
  following XenonRecomp's forms. So their meaning exists twice (here and in the emulator's exact models).

## Configurations for `xenon-recompile`

`codebreaker xenon-recompile <config.toml>` reads XenonRecomp's TOML form (`title_config`) and brings its output folder up to
date. A key or table the form does not have is refused. It supports:

- relocatable code (`relocatable_code = true`): `loc_<offset>` labels, calls through `PPC_LOOKUP_FUNC`, relocated immediates and
  return addresses as `PPC_RI(k)` and `PPC_RL(k)`, and a `//@R` line of values after each function;
- `skip_lr`, `skip_msr` and the `*_as_local` settings;
- mid-assembly hooks (`[[midasm_hook]]`), with their return and jump options and `after_instruction`;
- patch files (`patch_file_path`, kept at `patched_file_path`) and `invalid_instructions`.

It writes functions side by side, a translator per thread (the function list is found on one thread).

## Checking the translation

- **Instruction tests:** Xenia's PowerPC tests (inputs and results measured on the console) and CodeBreaker's own, in
  `subsystems/Recompile/src/ppc_tests`. Each is assembled with PowerPC binutils that know VMX128 (the setting `ppc_binutils`),
  translated, built and run. The slow test `recompile.x360.xenias_instruction_tests_through_the_one_recompiler` needs
  `CB_SLOW_TESTS=1`. Two files are left out by name (`ppc_testing_native_thunks`, `seq_jumptable_constants`); a test of an
  instruction the translator cannot write is left out and named.
- **Words that are no Xenon instruction** (data read as code) become a trap.
- **A whole title:** `recompile-project <title> --check 120` ([Games](games.md)). The slow regression cases
  (`tools/tests/regress/slow.json`) run it for Minecraft, Up and Tetris where their packages are configured. They expect exit
  code 0, which `--check` gives whenever the build succeeds, so they do not show that a title ran.

## Latest results

| What was measured | Result | Date |
|---|---|---|
| 52 system modules of another project, p-code translator against XenonRecomp | Same function tables, bodies and files, except one function in `title_zune` that XenonRecomp took from `.reloc` (70,093 entries agree) | 2026-12-06 |
| `dash_1888` (two mid-assembly hooks), same comparison | 13,333 table entries, 12,971 bodies and 55 files the same; hooks at the same places | 2026-12-06 |
| `xam_17559` (relocatable, 8 hooks), same comparison | 21,247 functions with the same labels, lookups and hook calls; 370,920 relocated values, the same in every function | 2026-12-06 |
| `xenon-recompile` on the project's test XEX (5,751 functions, 16 processors) | 2.1 s (6.9 s on one thread), output byte-identical | 2026-12-06 |
| Instruction tests | 0 mismatches, 5,087 instructions (162 test files counted 2026-11-28) | 2026-11-30 |
| Minecraft and Up | Every instruction by p-code (2,055,017 and 2,084,861), 6,600 frames in 120 s, no stop | 2026-11-28 |

Cost against XenonRecomp (2026-11-28, on a loaded machine, so differences under 30% mean little):

| Title | Translator | Source | Build | CPU a frame |
|---|---|---:|---:|---:|
| Minecraft | XenonRecomp | 137 MB | 123.8 s | 21.16 ms |
| Minecraft | p-code | 142 MB | 114.5 s | 20.74 ms |
| Up | XenonRecomp | 141 MB | 84.1 s | 20.84 ms |
| Up | p-code | 148 MB | 129.1 s | 22.28 ms |

## Not done

- **Nothing built from the output has been run** since it changed on 2026-12-05 and 2026-12-06, neither a title nor the modules
  above. XenonRecomp was retired before that run.
- **Speed is not proven never-worse:** the titles' frame time and build time need repeated runs on a quiet machine, and
  `xenon-recompile` on the 52 modules has not been timed since it began writing side by side (it was several times slower than
  XenonRecomp before).
- **On L2:** the plan is to build the output as L2 and write it with L2's C++ back end under a `machine` rule set. Not started.
- **A second CPU** through the same translator (its SLEIGH description, a register table and a runtime). Not started; the PS3's
  PPU is the nearest candidate.

The older record, as of 3.0.0: [RECOMPILER.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/RECOMPILER.md).

## The console's compiler and linker

These facts about how a title was built are what CodeBreaker's PowerPC decompile and rebuild lane relies on. They describe one
SDK version (Visual C++ 10, compiler 16.00.11886) and were not checked again in this edit. Nothing from the SDK is in the
repository; compiling with the same driver needs your own (`xbox360_sdk`).

```text
source.c / .cpp
  cl.exe        reads the options and loads each phase DLL
  c1 / c1xx     front ends: write the program as an IL byte stream
  c2            optimizes, allocates registers, selects PowerPC and VMX128, writes .obj
  link.exe      resolves symbols, /OPT:REF then /OPT:ICF, lays out a big-endian PowerPC PE
  imagexex      packs the PE as an XEX2
```

CodeBreaker works it backwards: the XEX engine unpacks the basefile, `drivers/Formats.Xbox/src/powerpc_image.cpp` reads it, the
decompiler gives C back, `subsystems/Build/src/functions.cpp` compiles and links it with the same tools, and
`subsystems/Verify/src/lanes/powerpc.cpp` runs both images side by side.

- **Driver defaults:** `-D_M_PPCBE -D_XBOX_VER=200 -QVMX128 -Zp8 -fp:fast -Gd -Ob0 -Ot -ML`. So title code is `__cdecl`, packed
  to 8 bytes and not inlined unless asked. `codebreaker check <module> --bytes --try` searches for the switches a module was
  built with (on the SDK's `hud` sample, `/O1` matched 46 functions exactly and `/O2` 45; measured once).
- **VMX128:** AltiVec encodings name 32 vector registers, the Xenon has 128, so each vector operation also has a `*128` form in
  primary opcodes 5 and 6 with register numbers split across fields. The allocator uses the whole file, so most vector code is
  `*128` (Minecraft: 33,163 of 38,074 vector words). The decode table is `subsystems/Decompiler.PowerPC/src/vmx128.cpp`, and the
  SLEIGH description is generated from it. `vsel128`'s destination is also its selector. The compiler's `vmr128` is `vor128`
  with equal sources; its `dcbz128` prints as `dcbzl`.
- **Register saves:** callee-saved registers go through shared runs (`__savegprlr`, `__restgprlr` and the float and vector
  ones). A function often leaves by jumping into the restore run instead of ending in `blr`.
- **Instruction selection:** 174 IL operations go through 41 handlers, with strength reductions (`a * 4` becomes `slwi`).
- **Objects:** COFF with big-endian code and little-endian headers. The linker's fill-ins are relocations: `REL24`, `ADDR24`
  (`b`, `bl`), `REL14`, `ADDR14` (`bc`), `REFHI`, `REFLO`, `ADDR16`, `TOCREL*`, `SECREL16` (half an address), `ADDR32`,
  `SECREL` (a word). Byte matching masks exactly those bits. `$M...` labels (storage class 6) are not functions.
- **The linker folds** identical sections, so one body can stand for several source functions. A `.pdata` record's length can
  take in padding and a small leaf function that follows, so matching ends a function at the first zero word.
- **C++:** where run-time type information survives, the locator before a virtual table leads to the decorated class name, and
  slots get names (`Class_vfN`). Names use Microsoft's decoration.
- **Other SDK tools:** the shader compiler makes Xenos microcode (96-bit ALU words pairing a vector and a scalar operation, plus
  fetch and control flow), read by `decompile/xenos_hlsl`. A title update (`deltaxex`) is an LZX delta over the unpacked image.
  `xma2encode` writes XMA2, and `XuiTool` turns `.xui` scenes into XUR.
