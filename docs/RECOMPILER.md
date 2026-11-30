# One recompiler

Unification item 5 (docs/ENGINE_UNIFICATION.md): `recompile/x360`, `recompile/xenonrecomp` and `recompile/rexglue` become one
static recompiler on the shared p-code / L2 core, with each console's runtime beside it. Tetris, Minecraft and Up must still play
at every step. Once that is done, the recompiler takes any CPU that has a SLEIGH description.

This file says what is there today, what the one design is, and the order of the steps, each with its proof. Each step gets its
status at the end as it lands.

## What there is today (2026-11-28)

The lane is one command, `codebreaker recompile-project <title> [--check]` (docs/RECOMPILE.md). Behind it, five engines do
work that overlaps.

| Piece | Where | What it does | Who uses it |
|---|---|---|---|
| XenonRecomp | `src/recompile/xenonrecomp/XenonRecomp` (3,600 lines; hedge-dev's, MIT, with our changes in CHANGES.md) | Translates each guest instruction into one C++ statement on a `PPCContext`. It decodes with its own copy of binutils' `ppc-dis.c` and reads a TOML configuration. | Every title `recompile-project` makes, the Dashboard's modules, and the `xenon-recompile` command |
| XenonAnalyse | `src/recompile/xenonrecomp/XenonAnalyse` | Finds switch tables by matching fixed instruction sequences. | `recompile-project`, to add the tables our own finder misses |
| CodeBreaker's analysis | `src/recompile/discover`, `switches`, `config`, `jumptable` | Finds every function (`.pdata`, calls, data pointers, built addresses, leaf functions), the save/restore runs, `setjmp`/`longjmp` and the switch tables, then writes XenonRecomp's configuration. It decodes with Capstone plus `decompile/vmx128`. | `recompile-project` |
| CodeBreaker's translator (**removed 2026-11-30**, step 5) | `src/recompile/powerpc`, `builders/` (3,400 lines, derived from rexglue's code generator) | The same per-instruction C++ form, one function at a time or a whole image. | The `recompile` command, its tests, and `recompile-project --runtime rexglue`. `recompile` now runs the p-code translator |
| rexglue (**removed 2026-11-30**, step 5) | `src/recompile/rexglue/kernel` (rexglue's kernel core) and `dxbc` (its shader translator to DXBC) | A second runtime, Xenia-shaped. It is copied into a `--runtime rexglue` project. Its headers are the include path for `recompile --check`. | Only the `--runtime rexglue` project form and `recompile --check`. No title plays on it. |
| The x360 runtime | `src/recompile/x360` (runtime, system UI, server) | The Xbox 360 as native code: the kernel and XAM export by export, Xenos on Direct3D 12, XMA, input, files, the Guide. | Every title that plays |

Beside these, the shared core already has the Xbox 360's CPU as a description:

- `decompile/engine/languages/src/ppc/ppc_64_xenon_be.slaspec` is the Power ISA with AltiVec and VMX128.
- The decompiler lifts from it.
- `sleigh_reader` reads instructions from it.
- The one emulator (`decompile/engine/pcode_emulator`, the PowerPC adapter in `emulate/cpu/pcode_cpu_ppc`) runs it. The vector
  and system user operations it needs are implemented once, in `emulate/cpu/pcode_ops_ppc*`.

So today three PowerPC decoders read the same instructions: binutils' in XenonRecomp, Capstone with vmx128 in our analysis,
and SLEIGH in the core. Two translators write the same C++ form, and two runtimes exist where one runs anything.

### What they share

- **The output form.** XenonRecomp and the `builders` both write `void sub_X(PPCContext& ctx, uint8_t* base)`, one statement per
  instruction, with memory through `PPC_LOAD_*` and `PPC_STORE_*`, calls by name and indirect calls through one table.
  The runtime depends only on this form: `PPCContext`'s layout (`ppc_context.h`, set by `ppc_config.h`), the macros, the
  `__imp__sub_X` / weak `sub_X` hook pair, and `PPCFuncMappings`.
- **The facts about a title.** The functions and their sizes, the switch tables, the save/restore helpers, `setjmp`/`longjmp`,
  and the register settings. Our analysis already decides all of them. XenonRecomp only reads them from the TOML it is given,
  except the switch tables XenonAnalyse adds.
- **The instruction semantics.** These are the same three times over: XenonRecomp's `switch` on `PPC_INST_*`, the builders,
  and the SLEIGH description with `pcode_ops_ppc`. Xenia's instruction tests (`xenonrecomp/ppc_tests`, 162 files with the
  console's results) check the first.

## The one design

```
title (XEX, package, disc)                      formats/xex, recompile/title
  -> image + facts                              recompile/discover, switches, config  (the one analysis)
  -> per instruction: p-code                    decompile/engine sleigh, ppc_64_xenon_be.sla  (the one decoder)
  -> per function: C++ on the context           recompile/emit  (the one translator)
  -> project                                    recompile/x360project
  -> program = generated C++ + console runtime  recompile/x360  (the Xbox 360's runtime, beside the core)
```

1. **One decoder: SLEIGH.** The recompiler reads instructions the way the decompiler and the emulator do. Binutils' `ppc-dis.c`,
   and Capstone for PowerPC, retire from this lane.
2. **One analysis: ours.** `discover`, `switches` and `config` decide every fact. XenonAnalyse retires once `switches` finds
   every table it adds (the projects' logs count them: `SwitchTables::added`).
3. **One translator, from p-code.** Each instruction's p-code (its varnodes in the register, unique, constant and ram spaces) is
   written as C++ on the context:
   - a register varnode is the context field SLEIGH's register maps to (a table from the description's register names to
     `PPCContext` fields);
   - a unique varnode is a local;
   - a LOAD or STORE goes through `PPC_LOAD_*` / `PPC_STORE_*`;
   - BRANCH, CBRANCH, CALL, CALLIND and RETURN become the same gotos, calls, switches and returns the current output uses;
   - a CALLOTHER (VMX128's vector operations, `mftb`, `sync`, the traps) calls the same implementation the emulator binds in
     `pcode_ops_ppc`. That code moves into a header both include, so the emulator and the recompiled program cannot disagree.

   The output keeps today's form (the `PPCContext` layout, the macros, the hook pair, the mappings), so **the runtime does not
   change** when the translator does. The C++ compiler folds the p-code's temporaries. "Never slower" is measured on the
   generated programs' frame times, not only on the time it takes to generate them.
4. **On L2.** A recompiled function is a list of statements on machine state, which is L2's `MachineFragment` and `Goto` /
   `Labeled` form. Once the p-code emitter is proven, its output is built as L2 and written by L2's C++ back end, the same back
   end every other front end uses. The emitter's knowledge (the register table, the memory macros, the call forms) becomes that
   back end's rule set `machine`. Nothing about the Xbox 360 sits in the back end: the register table comes from the description,
   and the macros and context come from the runtime's contract.
5. **One runtime per console, beside the core.** `recompile/x360` is the Xbox 360's runtime. rexglue's kernel and shader
   translator retire with the `--runtime rexglue` project form. `recompile --check` compiles against the x360 runtime's
   context header instead of rexglue's.
6. **Any CPU.** A second console is its SLEIGH description, its register table and a runtime of its own. The decoder,
   translator, project and build stay the same. The first after the Xbox 360 is chosen with Logan. The PS3's Cell PPU, on
   `ppc_64_isa_altivec_be.sla`, is the nearest.

What does not change: the `recompile-project` command and its project layout, the runtime's switches, and the `xenon-recompile`
command's interface (a configuration in, `ppc/` out), which the Dashboard builds with. That command is served by the one
translator once it is proven, so the Dashboard does not have to change at the same time.

## The steps

Each step lands on its own with its proof. "Plays" means what the slow regression tier checks (`tests/regress/slow.json`:
`recompile-project <title> --check` exits 0, meaning the title built, presented frames for the whole run, called no
unimplemented import and did not stop). Where a step leaves the generated C++ byte-identical, the titles play by construction,
and the proof is the byte comparison. A step that changes the generated C++ is proven by running the titles. Every step that
changes behaviour also needs a person to play each title for a while on a controller, because a headless run does not press
buttons.

0. **Baseline.** From this branch, recompile, build and check Minecraft and Up. Record frames and stops, and a digest of every
   generated file (`src/ppc/*`) as the golden for the byte-identical steps.
   - Tetris: its package is no longer on this machine. Logan's answer (2026-11-28): skip Tetris; every step is proven on Minecraft
     and Up.
1. **The p-code of one instruction, as data.** The core gains a lift API: the p-code ops of the instruction at an address,
   with their varnodes (space, offset, size) and the user operations' names. The emulator already decodes this internally, but
   nothing outside the core can see it. Proof: unit tests on known PowerPC words (`add`, `lwz`, `stwu`, `bl`, `bctr`, a VMX128
   op), checked against the emulator's results on the same words. No title is touched.
   What step 1 shows about the description, which shapes step 2:
   - Integer, load, store and branch instructions are a few operations each, on the description's own registers. For example,
     `lwz` is `INT_ADD`, `LOAD`, `INT_ZEXT`. `cmpwi` reads r3's low word as a part of r3 (4 bytes at r3's offset + 4).
   - A condition field is one packed byte, `cr6 = lt<<3 | gt<<2 | eq<<1 | so`, built from shifts and ORs. The context keeps four
     bytes per field (`ctx.cr6.eq`), so the register table says how each description register is read and written in the context
     (packed and unpacked for CR, XER's bits, the FPSCR).
   - Every floating-point operation also updates about 25 single-bit FPSCR registers (`fp_fx`, `fp_vxsnan`, ...). XenonRecomp
     does not model them and no title has needed them. The register table marks such registers as not kept: their writes are
     dropped and their reads are an error, so dropping them is never silent.
   - `bl` also copies r2 to a description register, `r2Save`, that the context does not have. It is marked as not kept too.
   - VMX128 operations are user operations (`vmaddfp128` is `CALLOTHER vectorMultiplyAddFloatingPoint` on `vs32`), served by
     `pcode_ops_ppc_vector`: the code step 2 shares with the emulator.
2. **The p-code translator, beside XenonRecomp.** `recompile/emit` writes a function from p-code in today's output form.
   Proof: Xenia's instruction tests and ours (`ppc_tests`, 162 files with the console's results) through the new translator,
   0 mismatches. The 8 tests XenonRecomp skips are counted, since the description may cover them. No title is touched, because
   XenonRecomp still writes their code.
3. **The titles on the new translator, behind a switch.** `recompile-project --translator pcode`. Proof: Minecraft and Up (and
   Tetris once it is back) `--check` as in the baseline, and frame times no worse than the baseline's. Then a person plays each
   title. Where a title differs, the debugging method in docs/RECOMPILE.md applies: swap function bodies between the two
   translations in bulk and bisect.
4. **The new translator is the default. XenonRecomp's translator, XenonAnalyse and binutils' decoder retire.** Logan's answer
   (2026-11-28): retire XenonRecomp once the Dashboard, Minecraft and Up build and run identically on the new recompiler, then
   delete it. So before this:
   `switches` finds every table XenonAnalyse added on the three titles, and `xenon-recompile` is served by the new translator,
   with the Dashboard's 7 modules giving the same `ppc/` as the step 3 build. Proof: the step 3 checks, run again, and Logan's
   go-ahead for the Dashboard. The memory note *xenonrecomp-one-home* says to delete nothing of the Dashboard's line until it
   builds from here and Logan agrees.
5. **rexglue and the builders retire** (done 2026-11-30, see Status). The `recompile` command (one function, `--all`, `--check`) runs the one translator.
   `--runtime rexglue` goes away, and with it `src/recompile/rexglue` and `src/recompile/builders`. Proof: the `recompile` unit
   tests rewritten on the one translator, and the three titles' generated C++ byte-identical to step 4's, since this step does
   not touch the project path.
6. **On L2.** The emitter builds L2 (`MachineFragment`, `Goto`, `Labeled`) and L2's C++ back end writes it, with the rule set
   `machine`. Proof: the three titles' generated C++ byte-identical to step 5's (or each difference reviewed and the titles
   checked again), and the instruction tests at 0 mismatches.
7. **A second CPU.** Its description, register table and runtime. The CPU is chosen with Logan. Proof: a program for it
   recompiled and run with the same result as on the emulator.

## Status

- 2026-11-28: design written.
- 2026-11-28: step 0, Minecraft: `recompile-project "C:/Nexia360/Games/Minecraft Xbox 360 Edition" --check 120` from this branch
  found 43,128 functions, 213 switch tables and no unimplemented instruction. It built, presented 6,600 frames in 120 s (the
  ceiling) with no stop, and exited 0. The whole run took 689 s. The digests of its 175 generated files are kept with the run.
- 2026-11-28: step 0, Up: `recompile-project "C:/Nexia360/Games/Disney-Pixar Up (USA).iso" --check 120` found 29,618 functions,
  461 switch tables and no unimplemented instruction. It built, presented 6,600 frames in 120 s with no stop, and exited 0 (649 s
  in all; the digests of its 123 generated files are kept). Tetris cannot be checked: its package is gone from the machine. Step 0
  is done for two of the three titles.
- 2026-11-28: step 1: `sleigh::Reader::pcode` gives an instruction's operations as data (`Op`, `Varnode`, `PcodeOp`, `Lifted`), with
  `register_name`, `register_named`, `user_op_name` and `space_name`. Proof: `recompile.pcode.*`, 5 tests and 35 checks, on
  `ppc_64_xenon_be.sla`: add, lwz, stwu, cmpwi, bl, blr, bctr, beq, vmaddfp128, sync, a word that is not an instruction, and
  add, lwz and stwu run on the emulator with the results the operations name. No title is touched: nothing on the project
  path calls the new API.
- 2026-11-28: step 2: the p-code translator (`recompile/pcode_emit`) beside XenonRecomp. XenonRecomp keeps the function around each
  instruction (labels, branches, calls, switch tables, the flush mode, its locals) and asks the translator first for every instruction
  (`XenonRecomp/instruction_translator.h`); the translator writes the instruction from its p-code or declines it (a way out of it, a
  user operation such as VMX128's arithmetic, a register the context lacks, a fused multiply-add, a store before `eieio`), and
  XenonRecomp writes what it declines. The description is `ppc_64_xenonexact_be.sla`: `ppc_64_xenon_be.slaspec` with `XENON_EXACT`,
  the console's 32-bit mode for record forms and carries, `divw`, `mulhw` and `lvebx`/`lvehx`/`lvewx` as the console's results
  (and XenonRecomp's own tests) give them (docs/GHIDRA_FORK.md L12); the decompiler's descriptions are unchanged but for line
  numbers. Proof: `recompile.x360.xenias_instruction_tests_through_the_pcode_translator`: every test file, 0 mismatches, 2,767
  instructions written by the translator and 1,608 by XenonRecomp (1,279 of them `blr`). On the way: the instruction tests had not
  built since a rename reached the harness's generated `main.cpp` (`xenon_log::println`), and a build failure was reported as a
  skip, so the test passed with nothing checked; both fixed, and the XenonRecomp-only run is 0 mismatches again.
- 2026-11-28: step 3: `recompile-project --translator pcode` (off by default). Minecraft and Up recompile with the p-code translator
  writing about 78% of their instructions. The rest stay XenonRecomp's: branches, calls, returns, VMX128's arithmetic, FPSCR
  reads and writes, MSR, the reservation, fused multiply-adds and MMIO stores. Both build, present 6,600 frames in a 120 s headless
  check with no stop, and exit 0, as in the baseline:

  | Title | p-code wrote | XenonRecomp wrote | Frames in 120 s |
  |---|---|---|---|
  | Minecraft | 1,609,893 | 445,124 | 6,600, no stop |
  | Up | 1,642,332 | 442,529 | 6,600, no stop |

  Without the switch both titles' generated files are byte-identical to the step 0 digests, and both present 6,600 frames.
  Running the titles found three faults that the instruction tests did not:
  - `XENON_EXACT`'s `divw` wrote 0 into D before dividing, so `divw r9,r9,r11` divided 0. Minecraft quit with an XAPI error.
  - `rldimi`'s mask is a value its subtable exports as a cell of the constant space, and the translator read that cell from guest
    memory. Minecraft took a null read.
  - `mtfsf` and the other writes of the FPSCR's controls (the enables, NI, the rounding mode) were dropped, although the context
    keeps them in `ctx.fpscr`. They are declined now.

  The two faults Minecraft hit were found with `CB_PCODE_ONLY` / `CB_PCODE_EXCEPT` (the mnemonics the translator may write),
  halving the 193 mnemonics it wrote, about 8 runs each. Each fault now has a test: `ppc_tests/own/instr_divide.s` (a destination
  that is an operand) and `instr_rldimi.s`, and `recompile.pcode_emit.*` (5 tests). The instruction tests stay at 0 mismatches,
  2,771 instructions by p-code. Not measured: frame times (the check caps at 60 frames a second). Also open: a person playing
  each title on the p-code translation.
- 2026-11-28: step 4, first part: the translator writes nearly everything. What it still left to XenonRecomp is now its own:
  - **Function structure.** XenonRecomp keeps the function, its labels and switch tables. It hands the translator its ways out:
    a branch to an address, a call (including setjmp/longjmp and the save/restore helpers), an indirect call, and an indirect
    branch (the switch of a `bctr` with a table). The condition, the CTR count-down and LR come from the p-code. A branch
    through LR is a return; a branch to the next instruction ends the instruction.
  - **System instructions.** MSR is `ctx.msr`, or the value the context starts with when the title keeps no MSR. The time base
    is `PPC_QUERY_TIMEBASE()`. `db16cyc` is `PPC_SPIN_HINT()`. A store before `eieio` goes through `PPC_MM_STORE_*`. The cache
    hints, barriers and traps are nothing, as XenonRecomp writes them, and `dcbz` clears 32 bytes.
  - **New `XENON_EXACT` user operations** (docs/GHIDRA_FORK.md L12):
    - the fused multiply-adds, served by XenonRecomp's `ppc_fmadd` family (one rounding, PowerPC's NaN rules);
    - `lwarx`/`ldarx`/`stwcx.`/`stdcx.` as the reservation and a host compare-and-exchange;
    - AltiVec's record compares now set CR6, which the description had left as a TODO;
    - CTR's count-down tests the low word, as in 32-bit mode.
  - **VMX128 and AltiVec** (`recompile/pcode_emit_vmx`). 70 of the description's vector user operations are written as
    XenonRecomp writes the instructions (SIMDe on the context's vectors, under the VMX flush mode), so a title's vector code
    computes what it did before. This deviates from the plan above, which wanted the emulator's `pcode_ops_ppc` shared. Those
    are exact models, and XenonRecomp's forms are what the titles play on and are faster. Sharing one implementation with the
    emulator is left for later.

  Proof:

  | Title | p-code wrote | XenonRecomp wrote | Frames in 120 s |
  |---|---|---|---|
  | Minecraft | 2,054,079 | 938 | 6,600, no stop |
  | Up | 2,083,468 | 1,393 | 6,600, no stop |

  Without the switch, both titles' generated files are byte-identical to the step 0 digests and present 6,600 frames. The
  instruction tests show 0 mismatches through p-code (5,012 instructions by p-code, 75 by XenonRecomp) and through XenonRecomp.
  On the way: a branch through LR (`bdzlr`) had been a tail call to the return address, which Minecraft hit as an indirect call
  to 0.

  Left, all of it AltiVec or FPSCR:
  - `stvewx`, `stvehx` and `lvsl`'s AltiVec forms (the description passes rA as a register, not as 0);
  - `vsldoi`, `vsldoi128` and `lvsr` (32-byte values);
  - the AltiVec words the description has no instruction for (`vaddubm`, `vadduhm`, `vsubuhm`: 77 in Up);
  - `mffs` and `mtfsf` (the FPSCR's controls);
  - `ldarx`'s EH form;
  - `vmrglh` and `vmrglb`.
- 2026-11-28: step 4, second part: the translator writes every instruction of both titles. `XENON_EXACT` now covers the rest:
  - AltiVec's element stores and `lvsl`/`lvsr` by one address (the description passed rA as a register where the instruction
    means 0);
  - `vsldoi`/`vsldoi128` as one operation (the description used a 32-byte value);
  - `vaddubm`, `vadduhm` and `vsubuhm`, which the compiled description had no instruction for;
  - `mffs`/`mtfsf` as the context's FPSCR, and `ldarx`'s EH form.

  The translator also writes XER as a whole (its SO, OV and CA bits), and its vector table gains the merges of halfwords and
  bytes, the modulo adds, `vmaxsw`, `vavgsb`, `vavgsh` and `vadduws` (75 operations in all). Proof:

  | Title | p-code wrote | XenonRecomp wrote | Frames in 120 s |
  |---|---|---|---|
  | Minecraft | 2,055,017 | 0 | 6,600, no stop |
  | Up | 2,084,860 | 1 (the word 0x00008200, which has opcode 0 and is no instruction) | 6,600, no stop |

  Without the switch, both titles' generated files are byte-identical to the step 0 digests and present 6,600 frames. The
  instruction tests show 0 mismatches through p-code and through XenonRecomp.
- 2026-11-28: step 4, third part: the translator declines nothing. Up's one word with primary opcode 0 is written as nothing, as
  XenonRecomp writes it. The vector table gains the AltiVec operations only the instruction tests use (the signed halfword
  max/min, packs and saturating subtracts, vsl, vsro, vrlh, vspltish, vandc, vavguh, vaddsws), 92 in all. Proof:

  | Title | p-code wrote | XenonRecomp wrote | Frames in 120 s |
  |---|---|---|---|
  | Minecraft | 2,055,017 | 0 | 6,600, no stop |
  | Up | 2,084,861 | 0 | 6,600, no stop |
  | Instruction tests | 5,087 | 0 | 0 mismatches |

  Without the switch, both titles' generated files are byte-identical to the step 0 digests and present 6,600 frames.

  Costs measured:
  - The generated C++ is 3.4 times the size: Minecraft 465 MB against 137 MB, Up 496 MB against 141 MB. The p-code's
    temporaries are left for the compiler to fold.
  - The programs are 5% larger: 57.6 MB against 55.0 MB, and 60.7 MB against 58.1 MB.
  - Both run at the check's 60-frames-a-second cap. Minecraft's GPU time is 4.4 ms a frame against 4.8 ms on the default path,
    and Up's is 6.4 ms.

  Not measured: the CPU time a frame takes (the cap hides it) and the time a clean build takes. Both are needed before the
  p-code translator becomes the default, under the never-slower rule.

  Left for step 4:
  - Make `--translator pcode` the default.
  - Move what XenonRecomp still keeps into the one translator: the function loop, labels, switch tables, the configuration
    and the files it writes.
  - Retire XenonAnalyse and binutils' decoder.
  - Retire XenonRecomp, which waits for Logan to build and run the Dashboard on the new recompiler.
- 2026-11-28: step 4, the cost. `recompile-project --check` now reports each build's time and CPU time, and the CPU time the
  program took in its run. It reads the job object's accounting, so the 60-frames-a-second cap does not hide the CPU time. The
  p-code translator now folds what the description spells out, so most instructions are one statement, as XenonRecomp writes
  them:
  - Single-use temporaries become expressions. A register's copy, widening or address is used at each of its reads, and a
    temporary that nothing reads is not written.
  - Compares are the runtime's `compare<uint32_t>` / `compare<int32_t>`, in the width the values had. `fcmpu` is
    `compare(double, double)`.
  - Floating values are the register's `f64` (no bit casts). A rotated word is `__builtin_rotateleft32`.
  - Constants are int literals where they fit. A conditional return (`beqlr`) is `if (c) return;`, and a branch is
    `if (c) goto ...;`.

  Measured one title after another, with the same CodeBreaker build, on a machine other sessions were also using:

  | Title | Translator | Source | Build | Build CPU | CPU a frame | Frames in 120 s |
  |---|---|---|---|---|---|---|
  | Minecraft | XenonRecomp | 137 MB | 123.8 s | 455.5 s | 21.16 ms | 6,600 |
  | Minecraft | p-code | 142 MB | 114.5 s | 428.9 s | 20.74 ms | 6,600 |
  | Up | XenonRecomp | 141 MB | 84.1 s | 314.3 s | 20.84 ms | 6,600 |
  | Up | p-code | 148 MB | 129.1 s | 404.7 s | 22.28 ms | 6,600 |

  Before this work the p-code source was 465 MB and 496 MB. On an idle machine (measured earlier the same day) XenonRecomp's
  builds took 86.6 s and 83.2 s, and the p-code builds 91.1 s and 86.5 s. The load from other sessions moves these times by
  30% or more, so the run-to-run noise is larger than the difference: Minecraft came out faster on p-code and Up slower. The
  instruction tests show 0 mismatches through both translators. The unit tests for each new form are in
  recompile.pcode_emit.common_instructions_are_one_statement.

  Left for the cost: the p-code source is still 4% to 5% larger. Two things make up most of the difference: the instructions
  with a branch inside them (`divw`, `bdnzlr`), which are not folded, and the vector operations' load/store wrappers. The build
  and frame comparison also needs to be repeated on an idle machine, several runs each, before the never-slower rule can be
  said to hold.
- 2026-11-28: step 4, the cost, second part: the instructions with a branch inside them are folded too (`divw`, `bdnzlr`), and
  vector operands no longer go through `__uint128_t` twice. Generated source: Minecraft 141 MB (XenonRecomp 137 MB), Up 147 MB
  (141 MB). Both titles present 6,600 frames; the instruction tests show 0 mismatches.
- 2026-11-28: step 4, the driver, first part: CodeBreaker writes the functions and the files. With `--translator pcode`, the new
  module `recompile/emit` writes each function: its labels, its instructions, the ways out (goto, tail call, call by name,
  setjmp/longjmp, the save/restore helpers, a switch for a bctr with a table, a call through the indirect-call table to an
  unknown address), the flush mode, the fall-through into the next function, and the locals. It also writes the program's files
  (ppc_config.h, ppc_context.h, ppc_recomp_shared.h, ppc_func_mapping.cpp, ppc_recomp.N.cpp).

  Its input is plain data: `emit::Program`, `emit::Function`, `emit::Settings` and `emit::Layout`. For now XenonRecomp's analysis
  fills them through an adapter in the fork (`Recompiler::MakeEmitProgram`, `WriteWithFunctionWriter`, and the files writer
  hook in `instruction_translator.h`). XenonRecomp still writes:
  - a function the writer declines (a word the translator declines);
  - relocatable code (the Dashboard's modules);
  - a function with a mid-assembly hook.

  Proof: both titles' generated files are byte-identical with and without the new writer, every one of them (Minecraft and Up,
  `--translator pcode`). Both present 6,600 frames in a 120 s headless check. The unit tests are recompile.emit.* (4). The
  default path does not set the hooks, so it is unchanged.

  Left for the driver:
  - The configuration: emit's input made from CodeBreaker's `config::Title` directly, not from XenonRecomp's reading of the TOML.
  - The analysis: the function list (the save/restore helpers, .pdata, SEH funclets, code addresses in data, call targets, gap
    analysis with XenonAnalyse's `Function::Analyze`) from `recompile/discover`.
  - The switch tables from `recompile/switches` alone, so that XenonAnalyse retires.
  - The comments' disassembly, which is still the binutils decoder's.
- 2026-11-28: step 4, the driver, second part: the function list is CodeBreaker's. XenonRecomp's analysis is ported onto
  `recompile/discover` (`function_list`, the types in `function_list.hpp`): its `Recompiler::Analyse`, XenonAnalyse's
  `Function::Analyze` (`analyze_size`) and `FindNonVolatileInContext` (`non_volatile_in_context`). It finds, in order:
  - the save/restore helpers, one function for each register count;
  - the configuration's functions, then the .pdata functions not yet named;
  - the SEH filter funclets inside another function, and the code addresses in data right after a function's end (each an
    entry running to the end of the function it is in; a switch's case label is never one);
  - every `bl` target, then the gaps between the functions found.

  With `non_volatile_as_local`, it also finds the functions that keep the non-volatile registers in the context: the SEH
  parents, their funclets (the scope tables' and those that build the parent's frame from r12), the funclets' callers and the
  helpers. The titles' configuration does not set it, so only the unit tests reach this rule.

  For now XenonRecomp's analysis still runs under `--translator pcode`. A hook in the fork (`set_function_lister`,
  `Recompiler::ListWithFunctionLister`) then hands the port the same image and configuration, compares the two lists, logs what
  differs, and writes CodeBreaker's list. Proof:

  | Title | Functions | Symbols | Differences | Generated files |
  |---|---|---|---|---|
  | Minecraft | 42,718 | 43,128 | 0 | byte-identical to the baseline (492dbbca4's) |
  | Up | 29,402 | 29,618 | 0 | byte-identical |

  Both titles present 6,600 frames in a 120 s headless check. The instruction tests show 0 mismatches through both translators,
  and the recompile unit tests pass, with recompile.function_list.* (4) new. The default path's generated files are
  byte-identical to the baseline.
- 2026-11-28: step 4, the driver, third part: under `--translator pcode` XenonRecomp does not run. `recompile/driver` writes the
  program's files from `config::Title` directly:
  - the image as the program loads it (`driver::loaded_memory`): `Title::memory` and `Title::imports`, the import records left as
    XenonRecomp's loader left them (each record's word byte-reversed, each function's thunk `nop; nop; nop; blr`);
  - the configuration as data: `config::configure` gives the helpers, setjmp/longjmp and the functions .pdata leaves out (`make`
    writes the same facts as TOML for the default path), `kRegisterSettings` gives the register settings, and the switch-table
    file gives each table with its register;
  - the function list from `discover::function_list` and the names: `_xstart` for the entry, and each thunk the name of its
    import from Xenia's export tables (`recompile/import_names`, the tables the runtime implements its exports by);
  - then `emit::write_function` for each function and `emit::write_files` for the program.

  The pcode project has no configuration TOML any more. A word the translator declines is now an error, since nothing else writes
  instructions. The comments still come from binutils' decoder (`xenon::binutils_word`, through the fork's XenonUtils), and the
  switch tables still include XenonAnalyse's. The fork's hooks (the function writer, the files writer, the function lister) stay
  for the instruction tests, which still run through XenonRecomp's test recompiler. Proof:

  | Title | Generated files | Frames in 120 s |
  |---|---|---|
  | Minecraft | byte-identical to the baseline (171 files) | 6,600, no stop |
  | Up | byte-identical (119 files) | 6,600, no stop |

  The instruction tests show 0 mismatches through both translators, and the recompile unit tests pass, with recompile.driver.*
  (3) and recompile.import_names.* (1) new. The default path's generated files are byte-identical to the baseline.
- 2026-11-28: step 4, the driver, fourth part: under `--translator pcode` the switch tables come from `recompile/switches` alone.
  XenonAnalyse does not run for the one recompiler (`x360project::translate`), so the table file holds the finder's tables only.
  On both titles XenonAnalyse had added no table the finder lacked: its run on Minecraft found none, and of the 82 it found in
  Up it added none. So the generated files are byte-identical:

  | Title | Switch tables (the finder's) | XenonAnalyse added before | Generated files | Frames in 120 s |
  |---|---|---|---|---|
  | Minecraft | 213 | 0 | byte-identical to the baseline | 6,600, no stop |
  | Up | 461 | 0 (of its 82) | byte-identical | 6,600, no stop |

  The instruction tests show 0 mismatches through both translators, and the recompile unit tests pass. The default path still
  runs XenonAnalyse, and its files are byte-identical to the baseline. Before XenonAnalyse can be deleted, the Dashboard's 7
  modules need the same check (`xenon-recompile` is still XenonRecomp's).
- 2026-11-28: step 4, the driver, fifth part: the comments come from CodeBreaker's one disassembler. Under `--translator pcode`
  every word is read by SLEIGH (`driver::sleigh_words`, on the description the translator reads, `ppc_64_xenonexact_be.sla`). That
  reading gives each instruction's comment (its mnemonic and operands as SLEIGH prints them, `.long 0x...` for no instruction), and
  it tells the function list and the writer whether a word is an instruction. A word ends the flow when it is `b`, `blr` or `bctr`,
  the unconditional branch, return and branch through CTR without link (by its bits, as binutils' opcodes classed them). Binutils'
  decoder is no longer used on this path.

  The comments read differently, for example `mfspr r12,LR` for `mflr r12`, `or r29,r3,r3` for `mr r29,r3`, and `-0xc0(r1)` for
  `-192(r1)`. The code is the same. One word needed the description: POWER's `attn` (primary opcode 0, extended opcode 256), which
  binutils reads and the description did not. Up holds one, at 0x82880A2C, among data in its code section. Without it the function
  there ended one word earlier, and the next word became a function of its own. `XENON_EXACT` now has `attn` as an instruction
  that does nothing, as XenonRecomp wrote it (docs/GHIDRA_FORK.md L12). Only the recompiler's `ppc_64_xenonexact_be.sla` changes;
  the decompiler's descriptions are unchanged (`ppc_64_xenon_be.sla` rebuilt from the new source is byte-identical). Proof, the generated files against the baseline with the instructions' comment
  lines left out:

  | Title | Files | Files whose code differs | Frames in 120 s |
  |---|---|---|---|
  | Minecraft | 171 | 0 | 6,600, no stop |
  | Up | 119 | 0 | 6,600, no stop |

  The instruction tests show 0 mismatches through both translators, and the recompile unit tests pass, with
  recompile.driver.the_comments_are_codebreakers_disassembler new. The default path's files are byte-identical to the baseline.

  What is left of step 4:
  - Make `--translator pcode` the default (after the timing re-measure on a quiet machine, under the never-slower rule, and a
    person playing each title).
  - The Dashboard's modules: `xenon-recompile` is still XenonRecomp's. The one recompiler has no relocatable code or mid-assembly
    hooks yet, and the Dashboard's switch tables need checking without XenonAnalyse.
  - The instruction tests still go through XenonRecomp's test recompiler, with the p-code translator and CodeBreaker's writer
    asked through the fork's hooks.
  - Then XenonRecomp, XenonAnalyse and binutils' decoder retire, once Logan has built and run the Dashboard on the new recompiler.
    Xenia's export tables (`XenonUtils/xbox/*_table.inc`, which `recompile/import_names` reads) and the runtime's `ppc_context.h`
    move out of the fork first.
- 2026-11-30: step 5 (brought forward as step 1 of docs/XBOX360_ENGINE.md): rexglue and the builders retire. `recompile` runs the one
  translator: `recompile/standalone` writes a function by itself (`--at`), `driver::write_program` the program (`--all`, `--limit`),
  and `--check` compiles the files with clang-cl against the XenonRecomp fork's `ppc_context.h`. `src/recompile/rexglue`, `builders`,
  `powerpc.*`, `jumptable.*`, `gpu.*` and the rexglue project form are gone, with their tests; their coverage is `recompile.standalone.*`
  (6 tests), `recompile.command.*`, `source.ppc_recompiled.*` (C compiled with the Xbox 360 compiler, recompiled by p-code, built with
  clang-cl against `ppc_context.h`, run: the same 5 cases as before) and Xenia's instruction tests. Measured: Minecraft's and Up's generated
  files byte-identical before and after on both the default path and `--translator pcode` (180 and 128 files each); the instruction tests
  0 mismatches through both translators; `recompile LoganMinecraftTest.xex --all` writes 5,751 functions, 595,237 of 595,237
  instructions, in 12 s on one thread, and its 27 files compile (`--check`, 25 s, 4 at a time). The old command's recorded test
  output had 8,561 functions for the same program (not re-run here; a different function finder: the new one is the project's, as `recompile-project` uses it).
