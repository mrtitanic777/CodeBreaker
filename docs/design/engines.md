[Documentation](../README.md) / Design

# One engine per job

CodeBreaker keeps one engine for each job (decompile, assemble, link, emulate and so on) and builds it into `codebreaker.exe`
instead of starting a separate program. This page gives the rule, shows what the one engine is for each job today, and lists
what is still not one.

## At a glance

| Question | Answer |
|---|---|
| What is the rule? | One core per job, plus data that describes languages, processors and formats. |
| Where do languages meet? | In [L2](l2.md), the shared program tree. |
| What is still a separate program? | `decompiler.exe`, `pcodecheck.exe`, OpenWatcom `wasm`, `wrc` and `wmake`, `javac`, `de4dot`. |
| How is a change proved? | The new engine gives the same output as the old one on a recorded corpus. Only then is the old one deleted. |
| What is the biggest open piece? | The sixteen unification items: several are started, and items 10, 11 and 16 have no recorded progress. |

**Jump to:** [The rule](#the-rule) · [The engine for each job today](#the-engine-for-each-job-today) · [Built-in engines](#built-in-engines) · [The unification items](#the-unification-items) · [Status](#status)

## The rule

Decided 2026-11-19 and 2026-11-26: for every job there is one core plus descriptions of the languages, processors and formats.
Every language goes through L2, the shared program tree ([L2](l2.md)). A new language or machine is a description (data),
not another engine.

Where a tool is open source, its limits are ours to remove. CodeBreaker takes its source into the program, proves the copy gives
the same bytes, and only then refactors it.

The proof is always differential: the new engine must give the same output as the old one on a recorded corpus, and an old engine
is deleted only after that.

## The engine for each job today

The table names the one engine for each job, where it lives, and what is not yet one.

| Job | The engine | Where | Not yet one |
|---|---|---|---|
| Decompile a native program | The decompiler core, a fork of Ghidra's C++ decompiler ([Decompiler core](decompiler-fork.md)) | `subsystems/Decompiler/src/decompile/engine` | Started as `decompiler.exe`, see below |
| Disassemble x86, PowerPC, ARM, Thumb, AArch64 | The SLEIGH reader behind the Capstone API, printing and numbering as Capstone 5 does | `subsystems/Decompiler/src/decompile/engine/capstone_x86.cc`, `capstone_ppc.cc`, `capstone_arm.cc`, `capstone_a64.cc`, `kernel/Runtime/src/capstone_api.cpp` | |
| Decompile Java bytecode | Fernflower ported to C++ | `subsystems/Java/src/decompiler` | Its writer still prints Java text (item 4) |
| Decompile .NET | ILSpy ported to C++ | `subsystems/DotNet/src/decompiler` ([.NET decompiler](dotnet.md)) | Its C# writer is the one C# back end |
| The tree of the translator | `translate::ir`, with L2 as its JSON form | `subsystems/Language.L2/include/l2/ir.hpp` | None: the old second tree (the Python-valued one) is deleted. `cb_l2` is now the library that holds `translate::ir` and the C and C++17 back ends |
| C back end | `translate/backends/c` on `translate::ir` | `subsystems/Language.L2/src/backends/c` | `c_java` is still a separate pair back end |
| C++17 back end | `translate/backends/cpp17_tree` | `subsystems/Language.L2/src/backends/cpp17_tree` | `cpp03`, `csharp_cpp17` are separate |
| C# back end | ILSpy's builders and writer | `subsystems/DotNet/src/decompiler/csharp` | None: the old writer is deleted |
| Emulate | The p-code emulator on SLEIGH descriptions | `subsystems/Decompiler/src/decompile/engine/pcode_emulator.cc`, `subsystems/Emulator/src/cpu` | None: every listed core runs on it. The adapters carry what SLEIGH lacks (the SH-4's FPU and banks, the RSP's vector unit, DMA and COP0) |
| Assemble, any processor | SLEIGH's assembler plus a dialect layer | `sleigh_assembler.cc`, `subsystems/Source/src/dialect.cpp`, `config/dialects` | x86 is x86asm; `source/a64_asm` and `build/mips_asm` stay as directive layers |
| Assemble x86 | x86asm (NASM 3.02 with a MASM mode) | `subsystems/Toolchain/src/x86asm` | OpenWatcom's `wasm` is still started |
| Write a console's source | `source/console_writer` and one description per platform | `config/platforms/<name>.json` | Four machines keep a descriptor in `drivers/Formats.Platforms` |
| Compile C for x86 | x86cc: OpenWatcom's `wcc` and `wcc386`, in the program | `subsystems/Build/src/build/x86cc` | x64 stays with MSVC |
| Link x86 | x86link: OpenWatcom's `wlink`, in the program | `subsystems/Build/src/build/x86link` | None |
| Run DOS tools and programs | The DOS executive, in the program | `subsystems/Verify.Exact/src/exact/emu/dosexec` | None: DOSBox-X is gone |
| Recompile Xbox 360 | The p-code translator | `subsystems/Recompile` | `xenon-recompile` writes side by side, a translator per thread; the Dashboard is to be timed again. See [Xbox 360 recompiler](../xbox360/recompiler.md) |

The front doors follow the same rule. `codebreaker disassemble`, `assemble`, `compile`, `link` and `decompile` each pick the
engine behind them by what the input is, never by a different command (`shells/CodeBreaker.App/src/app/role_commands.cpp`).

## Built-in engines

An engine is built in when it runs inside `codebreaker.exe` with no process of its own, no description files on disk and no
child to crash. These are built in:

- **x86asm** replaced NASM, which was started as a child process. See [Compiler tools](compiler-tools.md).
- **x86link** and **x86cc** replaced OpenWatcom's `wlink`, `wcc` and `wcc386`. `process::run` asks them first, so every older
  caller of those names reaches them without change. `CB_WLINK=exe` and `CB_WCC=exe` start the real programs again.
- **The DOS executive** runs Microsoft C 6.0a, MASM, ML and Visual C++ 1.52, and DOS programs. It is the only way DOS tools run,
  and a run it cannot finish fails with its reason.
- **The disassembler** replaced `capstone.dll`, which is no longer shipped. Every caller of the Capstone API (`core/capstone_api`,
  about 180 files) reads x86, PowerPC (32 and 64-bit, big-endian), ARM, Thumb and AArch64 with the SLEIGH reader. Text, ids,
  operands, groups and the registers each instruction reads and writes come out as Capstone gives them. A program's `main()`
  installs it (`decompile::install_capstone_provider`). Capstone's headers stay, for the types its callers use.
  - x86 (`x86.sla`, `x86-64.sla`): the registers and operand access come from Capstone's tables, generated into
    `capstone_x86_forms.inc`.
  - PowerPC (`ppc_64_isa_altivec_be.sla`): SLEIGH says which instruction it is; `capstone_ppc.cc` writes it with Capstone's aliases
    and number style, and takes ids, groups and implicit registers from Capstone's tables (`capstone_ppc_tables.inc`).
  - ARM and Thumb (`ARM7_le.sla`) and AArch64 (`AARCH64.sla`): SLEIGH says whether there is an instruction and how long, and gives
    its operands; which of Capstone's forms it is comes from Capstone's own decoder tables, generated into
    `capstone_arm_tables.inc` and `capstone_a64_tables.inc`.
- **The .NET decompiler** replaced `ilspycmd`. The `ilspycmd` setting still runs a program it names, for comparison.
- **Fernflower and the Minecraft preparation** replaced the original Minecraft tooling. `codebreaker java fernflower <jar> <dir>` runs the decompiler on
  any jar.
- **The XEX engine** is a library of the program, not started as `xex.exe`. XenonRecomp, once a library here too, was retired on
  2026-12-06.

### How the replacement was checked

With Minecraft's options, every class of the Gradle wrapper (31) and of the original tool's own jar (585) came out byte for byte as the
original writes it (2026-11-20; not repeated since, the inputs are outside the repository).

The x86 disassembler was read beside Capstone 5.0.7 over every code section of 17 binaries (2026-12-17). Its text was the same for
99.57% of 11,794 16-bit, 99.96% of 3.9 million 32-bit and 99.95% of 7.0 million 64-bit instructions. For those, the detail
(operands, implicit registers, `cs_regs_access`) was the same for 100%, 99.999% and 99.98%. Over 22 rebuilt Windows 95 16-bit modules
(620,372 instructions) the text was the same for 99.46%, and the detail for 99.997% of those. Most of the rest are Capstone's
mistakes, which CodeBreaker does not copy:
- In 16-bit code, `98` and `99` are `cbw` and `cwd`, not `cwde` and `cdq`.
- A `3E` prefix on a 16-bit call is `ds`, not `notrack`.
- A 16-bit branch target wraps at 64K.
- `enter`'s operands are unsigned, and its level is the whole byte.
- A `lock` prefix on an instruction that cannot take it (`lock add ax, [bx]`) is no instruction, as on the processor.
- A far indirect `call`/`jmp` is `lcall`/`ljmp`.
- A `cmp` predicate's pseudo-op has its own id.

The goldens that recorded these were updated: the analysis of seven 16-bit modules (`subsystems/Analysis/tests/testdata`), the early-C and
MSC 6 models (`subsystems/Invert/tests/testdata`), the CMPP listings (`subsystems/Verify.Exact/tests/habits/testdata`), and the writers' counts and NE golden. With
`cbw` and `cwd` read right, the NE and DOS writers write fewer instructions as bytes (LZEXPAND 98 to 85, DRVSPACE 132 to 128).
PowerPC, ARM, Thumb and AArch64 were read beside Capstone 5.0.7 the same way (2026-12-17). Of the instructions both read, the text
was the same for:
- PowerPC: 99.995% of 462,091 in a GameCube program, 99.99% or more in three more GameCube and Wii programs, all 3,579 in the Xbox
  360 slice of `subsystems/Recompile/tests/testdata`, and 99.98% of 500,000 random 32-bit and 64-bit words.
- ARM and Thumb: 100% of the jsmolka GBA test ROMs (2,167 ARM, 1,754 Thumb) and of 100,000 random words each.
- AArch64: 100% of two Switch programs (2.15 million instructions) and of 100,000 random words.

Ids and groups were the same for all of those. What is left differs on purpose:
- PowerPC: Capstone swaps the two halves of `xvtstdc*`'s data-class mask, prints `cmprb`'s field as a condition bit, and accepts
  words whose reserved bits are set (`sc`, `lmw`, `mtmsr` ... with bits the processor requires zero, about 1 random word in 100);
  CodeBreaker reads those as no instruction.
- ARM, Thumb and AArch64: Capstone reads some words SLEIGH does not (6% of random ARM words, 1% of Thumb and AArch64, a few in
  real code); those are no instruction to CodeBreaker. In AArch64 they are SME and SVE2 instructions Ghidra's description does not
  have yet (`za` tile loads and stores, `fmopa`, `psel`, `cdot`, `histcnt` ...: 0.2% of ftpd, 0.4% of NX-Shell); adding them to
  `AARCH64.slaspec` would close it. Capstone also carries a Thumb IT block's conditions to the instructions after it within one
  `cs_disasm` call; CodeBreaker reads each instruction alone, as a call for one instruction does. PowerPC's paired-single, QPX
  and SPE units are read by neither (Capstone
  reads them only in modes of their own).

The tables (`capstone_x86_*.inc`, `capstone_ppc_tables.inc`, `capstone_arm_tables.inc`, `capstone_a64_*.inc`) were generated
once from Capstone 5.0.7's source, under its BSD licence (`thirdparty/Bundled/bin/capstone-LICENSE.txt`). An instruction read once is kept by its bytes (per thread, a few thousand), so a module's many repeated instructions
are read only once.

`codebreaker java decompile <version>` gave 6,545 of 6,551 source files of six versions as the original tool writes them. In the other six,
the original tool's own output depends on the JVM's identity hashes; ours is the text of its ordered build.

### Still separate programs

These programs are still started as children.

| Program | What it does | Called from | Plan |
|---|---|---|---|
| `decompiler.exe`, `pcodecheck.exe` | Every native decompile, and the emulator's check | `decompile/decompiler.cpp`, `emulate/pcode.cpp` | Link the core into `codebreaker.exe` and pass the description as a structure |
| OpenWatcom `wasm` | MASM-style assembly of DOS programs, VxDs and Win16 modules | `build/driver`, `build/module_build16`, `engine/lane_kit`, `source/vxd/owbuild` | Move to x86asm, whose MASM mode largely overlaps; not started |
| OpenWatcom `wrc`, `wmake` | Resources, and the source-form check | `build/resources`, `build/source_form` | None yet |
| The JDK's `javac` | The Java translator's front end (TreeDump) | `java/frontend.cpp` | None: porting javac is about 120,000 lines |
| `de4dot` | Removes an obfuscator before a .NET decompile | `app/convert_backends.cpp` | None |

### Moving the decompiler in-process

Linking the decompiler into `codebreaker.exe` has three conditions:

1. **Crashes stay contained.** A function that crashes the core must not kill CodeBreaker. Each batch would run on a worker thread
   with structured-exception and C++ exception guards, and a function that faults would be reported as not decompiled, as it is now.
2. **Parallel decompiles keep working.** The core's state is one object per architecture.
3. **The core stays CodeBreaker's fork,** with its licence and notice kept.

## The unification items

Decided 2026-11-26, and 2026-11-27 for items 7 to 16. The code cites these numbers as "item N".
Each item is proved by identical output on its existing tests before the old code is deleted.

| Item | What | State |
|---|---|---|
| 1 | One translator hub | Step 1 done; step 2 not done |
| 2 | One emulator | Done for every listed core; the translated-block cache's speed target is open |
| 3 | One assembler | Done for the listed processors |
| 4 | One decompiler core for bytecode | Done for .NET; open on the Java side |
| 5 | One recompiler | The p-code translator is the one translator (2026-12-06); L2 is open |
| 6 | The compiler middle on L2 | Started; nothing uses it by default |
| 7 | One source writer for every console | Done 2026-11-28 |
| 8 to 16 | Detection, readers, compiler models, tables | See the table under item 8 |

### Item 1: one translator hub, N front ends and M back ends

Step 1, one tree, is done (2026-11-27): the old Python-valued tree and its values are deleted, and the C and C++17 back ends run on
`translate::ir` (the library named `cb_l2` now holds them). The back ends still take their arguments as JSON text in-process, which typed calls would remove.

Step 2, one back end per target language with a rule set per source language, is not done. `cpp03`, `csharp_cpp17`, `c_java`,
`go_java` and `rust_java` still exist. The C# target is the exception: it is one back end with rule sets `java` and `cil`
([.NET decompiler](dotnet.md)). Step 3, deleting the pair code, waits on step 2.

Proof of step 1:

- A recording of 75,878 calls into the old C back end replayed answer for answer, with 15% less CPU time (but 144 MB peak instead
  of 43 MB, as each document's tree is kept).
- All 40 translate test groups gave the same results with the new back ends on and off.
- 34 converted programs were byte-identical.
- 223 of 223 recorded C++17 and core calls matched.

### Item 2: one emulator

The target is one p-code emulator on SLEIGH descriptions, with a translated-block cache so it is never slower than a
hand-written interpreter. On 2026-11-21 it was 1.1 to 2.7 times slower on the 68000, PS1, N64 and GBA. `runBlocks` in
`pcode_emulator.cc` is the block run, tested against single steps for the 6502 and the Z80.

Done 2026-11-27: the Z80, Game Boy (SM83), 6502, 6809, 65C816, HuC6280, CP1610, 8048, F8, TLCS-900/H and V810 lanes run only on it.
Done 2026-12-04 and 2026-12-05: the ARM, Allegrex, Emotion Engine, 68000, PlayStation (R3000A) and N64 (R4300i) lanes run only on it.
Done 2026-12-06: the SuperH (SH-2, SH-4), AArch64, PowerPC and N64 RSP cores run only on it; their interpreters are retired. The
RSP's scalar unit runs on `mips32be.sla`, and its vector unit, DMA and COP0 are in the adapter.

Where an old core had behaviour SLEIGH's description lacked, a second description (`z80exact.sla`, `tlcs900exact.sla`,
`v810exact.sla`, `mips32leexact.sla`, `mips64beexact.sla`, built with `EXACT`) carries it. A core was deleted only after random programs and the whole homebrew corpus ran
the same on both (for example 400,000 random Z80 instructions and 2,151 edited Z80 programs, 0 differences).

Still open:

- The RSP's vector unit has no SLEIGH description; the adapter runs it.
- Unicorn stays the x86 oracle unless the p-code emulator matches it.

### Item 3: one assembler

SuperH, PowerPC, ARM, MIPS, AArch64, CP1610 and SM83 fold into `sleigh_assembler.cc`. The text forms SLEIGH's syntax lacks (each
lane's period dialect: GNU as, armips, rgbds) live in the dialect layer. x86asm stays where MASM's directives have no SLEIGH form.

Done 2026-11-27 for SuperH and PowerPC, and by the 3.0.0 notes for ARM, MIPS, AArch64 and CP1610. Their hand assemblers are gone,
and the dialects `gas-sh`, `gas-ppc`, `gas-arm`, `gas-mips`, `gas-a64` and `as1600` assemble through the one engine. The files
`source/a64_asm` and `build/mips_asm` remain as the GNU-as directive layer.

### Item 4: one decompiler core for bytecode

JVM and CIL are both stack bytecode, and both decompilers end in L2. The front halves stay (Fernflower's flow analysis, ILSpy's
ILAst and transforms) and each lowers into `translate::ir`. The text halves become back ends.

- **.NET:** done. These are stages 13 to 15 of [.NET decompiler](dotnet.md).
- **Java:** Fernflower's tree lowers to L2 and the one C# back end writes it. Fernflower's own writer has not become the Java back
  end with rule sets `c`, `cpp` and `bytecode`.

### Item 5: one recompiler

`recompile/x360` and XenonRecomp become one static recompiler on the p-code and L2 core. `rexglue` was removed 2026-11-30.

Done so far: the p-code translator is the one translator. XenonRecomp, XenonAnalyse and binutils' PowerPC decoder were retired on
2026-12-06, and `xenon-recompile` runs the p-code translator for the Dashboard's modules. On 2026-11-28 the p-code translator (under
`--translator pcode`) wrote Minecraft and Up, and both presented 6,600 frames in a 120-second check. Since XenonRecomp's retirement
(2026-12-06) no game or the Dashboard has been built and run from the translator's output. Open: L2 (step 6). The
design and its steps: [Xbox 360 recompiler](../xbox360/recompiler.md).

### Item 6: the compiler middle on L2

One optimizer and code generator under every language, from L2 down. x86cc is the first back end, then OpenWatcom's generator for
16- and 32-bit, and MSVC stays for x64 (the 2026-11-26 exception). Started: seam 1 of [Compiler tools](compiler-tools.md).
Nothing uses it by default.

### Item 7: one source writer for every console

Done 2026-11-28. Every console is written by `source/console_writer` from `config/platforms/<name>.json`. There are 46
descriptions today, on seven shapes (z80-block, banked, cart6502, segmented, vectored, flat, executable).

The 42 per-console writers and 40 descriptors are deleted (8,835 fewer lines in `subsystems/Source`, `drivers/Formats.Platforms` and
`config/platforms`), with the written source byte-identical on the tests, goldens and homebrew samples.

WonderSwan, PS4, PS5 and Xbox One keep a `drivers/Formats.Platforms` descriptor for what a description cannot say yet (a Capstone decoder and
a calling convention).

### Items 8 to 16

| Item | What | State |
|---|---|---|
| 8 | File detection from the `.fmt` descriptions | First part done 2026-11-27: `detect` rules replace 20 of 41 lane probes |
| 9 | The remaining hand-written readers onto the format engine | Partly: MZ, CAB, 32-bit ELF, XBE, XDBF, PCK, XUR, XPR, XZP, PS3 and Vita SELF read through generated readers; others remain |
| 10 | One inverse compiler-model engine, compiler versions as data (about 28,000 lines) | No record of progress |
| 11 | Compiler-habit detectors as data | No record of progress |
| 12 | The x86 32- and 64-bit pairs merged | One part done: one C++ class reader for the PowerPC and x64 run-time type information |
| 13 | NID tables as data | Done: `config/nids/*.nids` replaced 10,705 lines of C++ |
| 14 | Small duplicates: ISO, XACT, ZIP, PNG, zlib, EXEPACK | Done per the 3.0.0 notes: one reader each |
| 15 | The Direct3D reference templates | Reported under way 2026-11-27; completion not checked |
| 16 | The Watcom linker's own loaders onto the shared readers | No record of progress |

## Status

State as of 2026-12-08; items 2 and 5 carry their own later dates. The old notes stop at 2026-11-28. Items 10, 11 and 16 have no commit that names them, and item 15's
completion is not recorded.

- **Open for the rule:** the decompiler still runs as `decompiler.exe`; `wasm`, `wrc` and `wmake` are still started; `javac` stays.
- **Open in the items:** item 1 step 2 (one back end per target), item 2 (the translated-block cache's speed target on each
  lane), item 4's Java side, item 5 (L2) and item 6 (started, not the default), items 8 to 16 as the table says.
- **Not taken:** the old plan's idea of a CodeBreaker-written C compiler instead of porting OpenWatcom's front end and generator.
  x86cc is OpenWatcom's own source, so every build's bytes stay as they were.

The full record, as of 3.0.0: [ENGINE_UNIFICATION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/ENGINE_UNIFICATION.md)
and [BUILTIN_ENGINES_PLAN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/BUILTIN_ENGINES_PLAN.md).
