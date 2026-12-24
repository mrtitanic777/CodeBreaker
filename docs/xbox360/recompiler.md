[Documentation](../README.md) / Xbox 360

# The Xbox 360 recompiler

This page describes how CodeBreaker's Xbox 360 recompiler works: the one design it is moving to, the numbered steps with what
each one proved, the latest results, and what is left. For how to run it on a game, see [Games](games.md).

## At a glance

| Question | Answer |
|---|---|
| What it does | Translates a whole Xbox 360 program ahead of time into C++ that a PC runs as native code |
| The default translator | The p-code translator, the only one. XenonRecomp was retired on 2026-12-06 |
| The plan | One decoder (SLEIGH), one analysis (ours), one translator (from p-code) |
| Steps done | 1 to 5. Steps 6 and 7 are not started |
| The biggest limit | The owner has not yet built and run the Dashboard on `xenon-recompile`'s output |

**Jump to:** [What there is](#what-there-is) · [The one design](#the-one-design) · [The steps](#the-steps) ·
[Latest results](#latest-results) · [What is left](#what-is-left) · [Limits](#limits)

## What there is

A recompiler translates a whole program ahead of time, so a PC can run it as native code. The command is
`codebreaker recompile-project <title> [--check]` ([Games](games.md)). Behind it are these pieces.

| Piece | Where | What it does |
|---|---|---|
| CodeBreaker's analysis | `subsystems/Recompile/src/discover`, `function_list`, `switches`, `config` | Finds every function, the save and restore runs, `setjmp` and `longjmp`, and the switch tables |
| The p-code translator | `subsystems/Recompile/src/pcode_emit`, `pcode_emit_vmx`, `emit`, `driver`, `standalone` | Writes C++ from the instructions' p-code. The only translator: `recompile`, `recompile-project` and `xenon-recompile` all use it |
| A title's configuration | `subsystems/Recompile/src/title_config` | Reads a configuration in XenonRecomp's TOML form for `xenon-recompile` |
| The instruction tests | `subsystems/Recompile/src/ppc_tests` | Xenia's PowerPC instruction tests and ours, run through the one translator |
| Xenia's export tables | `subsystems/Recompile/include/recompile/import_tables` | `xam_table.inc` and `xboxkrnl_table.inc`, read by `recompile/import_names`, with Xenia's licence beside them |
| The runtime | `subsystems/Xbox360/src/xbox360/runtime` | Runs the result. In the repository and the download ([Runtime](runtime.md)). The setting `xbox360_runtime` can name another |

XenonRecomp (hedge-dev's, under the MIT licence), XenonAnalyse and binutils' PowerPC decoder were retired on 2026-12-06, and
`src/recompile/xenonrecomp` was deleted with its `CHANGES.md`. What stays of it moved:

- the runtime's `ppc_context.h` to `subsystems/Xbox360/src/xbox360/runtime/ppc_shared`, with the MIT licence beside it as `LICENSE-XenonRecomp.md`.
  The licence also covers the code ported from XenonRecomp: `pcode_emit_vmx.cpp`, `emit.*` and `function_list.*` (see
  [Where the code comes from](README.md#where-the-code-comes-from));
- SIMDe to `thirdparty/Bundled/simde`;
- Xenia's export tables to `subsystems/Recompile/include/recompile/import_tables`;
- the PowerPC instruction tests, Xenia's and ours, to `subsystems/Recompile/src/ppc_tests`.

The shared core already holds the Xbox 360's CPU as a description. `ppc_64_xenon_be.slaspec` is the Power ISA with AltiVec and
VMX128. The decompiler lifts from it, `sleigh_reader` reads instructions from it, and the one p-code emulator runs it.

Two PowerPC decoders are left: SLEIGH, which the translator reads every word with, and Capstone with `decompile/vmx128` in the
analysis. One translator writes the C++.

### What the translators shared

Until 2026-12-06 there were two translators, XenonRecomp and the p-code translator. The p-code translator kept XenonRecomp's
output form, so the runtime did not change when XenonRecomp retired:

- **The output form.** `void sub_X(PPCContext& ctx, uint8_t* base)`, one statement per instruction. Memory goes through
  `PPC_LOAD_*` and `PPC_STORE_*`, calls by name, and indirect calls through one table.
  - The runtime depends only on this form: the layout of `PPCContext` (`ppc_context.h`, set by `ppc_config.h`), the macros, the
    `__imp__sub_X` and weak `sub_X` hook pair, and the function mappings.
- **The facts about a title.** The functions and their sizes, the switch tables, the save and restore helpers,
  `setjmp` and `longjmp`, and the register settings. CodeBreaker's analysis decides all of them.
- **The instruction semantics.** These now exist twice: the SLEIGH description with the emulator's operations, and the p-code
  translator's own tables. Xenia's instruction tests check them.

## The one design

The plan is one decoder, one analysis and one translator, in this flow:

```text
title (XEX, package, disc)                      formats/xex, recompile/title
  -> image + facts                              recompile/discover, switches, config  (the one analysis)
  -> per instruction: p-code                    decompile/engine sleigh, ppc_64_xenonexact_be.sla  (the one decoder)
  -> per function: C++ on the context           recompile/emit  (the one translator)
  -> project                                    recompile/x360project
  -> program = generated C++ + console runtime
```

1. **One decoder: SLEIGH.** The recompiler reads instructions the way the decompiler and the emulator do. Binutils' decoder
   retired on 2026-12-06. Capstone for PowerPC is still used by the analysis.
2. **One analysis: ours.** `discover`, `switches` and `config` decide every fact. XenonAnalyse retired on 2026-12-06.
3. **One translator, from p-code.** Each instruction's p-code (its varnodes in the register, unique, constant and ram spaces) is
   written as C++ on the context:
   - a register varnode is the context field SLEIGH's register maps to (a table from the description's register names to
     `PPCContext` fields);
   - a unique varnode is a local;
   - a load or store goes through `PPC_LOAD_*` and `PPC_STORE_*`;
   - branch, call, indirect call and return become the same gotos, calls, switches and returns as before;
   - a user operation (VMX128's vector arithmetic, `mftb`, `sync`, the traps) calls a named implementation.

   The output keeps today's form, so **the runtime does not change** when the translator does. The C++ compiler folds the
   p-code's temporaries. "Never slower" is measured on the generated programs' frame times, not only on the time it takes to
   generate them.
4. **On L2.** A recompiled function is a list of statements on machine state, which is what L2 calls a machine fragment with
   `Goto` and `Labeled` statements.
   - Once the p-code emitter is proven, its output is built as L2 and written by L2's C++ back end, under a rule set named
     `machine`.
   - Nothing about the Xbox 360 sits in the back end: the register table comes from the description, and the macros and the
     context come from the runtime's contract.
5. **One runtime per console, beside the core.** The Xbox 360's runtime stays outside the engine.
6. **Any CPU.** A second console is its SLEIGH description, its register table and a runtime of its own. The decoder, the
   translator, the project and the build stay the same.
   - The nearest candidate is the PS3's Cell PPU, whose description (`ppc_64_isa_altivec_be.sla`) exists.
   - The first one is not chosen yet.

What does not change: the `recompile-project` command and its project layout, the runtime's switches, and the interface of
`xenon-recompile` (a configuration in, `ppc/` out). The Dashboard (the owner's own Xbox 360 shell program) builds its
modules with that command (52 linked into it, and versioned ones such as `xam_17559` and `dash_1888`). Since 2026-12-06 the one translator serves it, and the Dashboard's configurations did not change.

## The steps

Each step lands on its own with its proof. A step that leaves the generated C++ byte-identical plays by construction, and the
proof is the byte comparison. A step that changes the generated C++ is proven by running the titles. A step that changes
behaviour also needs a person to play each title on a controller, because a headless run does not press buttons.

"Plays" means what the slow regression tier checks (`tools/tests/regress/slow.json`): `recompile-project <title> --check` exits 0, meaning
the title built, presented frames for the whole run, called no unimplemented import and did not stop.

| Step | What | State |
|---:|---|---|
| 0 | Baseline | Done, for Minecraft and Up |
| 1 | The p-code of one instruction, as data | Done 2026-11-28 |
| 2 | The p-code translator, beside XenonRecomp | Done 2026-11-28 |
| 3 | The titles on the new translator, behind a switch | Done 2026-11-28 |
| 4 | The new translator is the default; XenonRecomp retires | Done 2026-12-06 |
| 5 | rexglue and the older translator retire | Done 2026-11-30 |
| 6 | On L2 | Not started |
| 7 | A second CPU | Not started |

### Step 0: baseline

From the branch, recompile, build and check Minecraft and Up, and record frames, stops and a digest of every generated file as
the golden for the byte-identical steps. Tetris is skipped: its package is no longer on the machine (the owner's answer
2026-11-28), so every step is proven on Minecraft and Up.

Measured 2026-11-28:

- Minecraft has 43,128 functions and 213 switch tables, and Up 29,618 functions and 461 tables, with no unimplemented
  instruction.
- Both built, presented 6,600 frames in 120 s with no stop, and exited 0.
- A full run takes about 11 minutes (689 s and 649 s).

### Step 1: the p-code of one instruction, as data

The core gains a lift API: the p-code operations of the instruction at an address, with their varnodes (space, offset, size) and
the user operations' names (`sleigh::Reader::pcode`).

**Proof:** `recompile.pcode.*`, 5 tests on `ppc_64_xenon_be.sla` (`add`, `lwz`, `stwu`, `cmpwi`, `bl`, `blr`, `bctr`, `beq`,
`vmaddfp128`, `sync`, a word that is no instruction), and `add`, `lwz` and `stwu` run on the emulator with the results the
operations name.

What step 1 showed about the description, which shaped step 2:

- **Simple instructions are a few operations each,** on the description's own registers. `lwz` is an add, a load and a
  zero-extension. `cmpwi` reads r3's low word as a part of r3 (4 bytes at r3's offset plus 4).
- **A condition field is one packed byte** (`cr6 = lt<<3 | gt<<2 | eq<<1 | so`), built from shifts and ORs. The context keeps four
  bytes per field (`ctx.cr6.eq`), so the register table says how each description register is read and written in the context
  (packed and unpacked for CR, XER's bits, the FPSCR).
- **Floating point touches about 25 single-bit FPSCR registers** on every operation. XenonRecomp does not model them and no title
  has needed them. The register table marks such registers as not kept: writes are dropped and reads are an error, so dropping
  them is never silent.
- **`bl` also copies r2** to a description register, `r2Save`, that the context does not have. It is marked as not kept too.
- **VMX128 operations are user operations** (`vmaddfp128` is a vector multiply-add on `vs32`).

### Step 2: the p-code translator, beside XenonRecomp

`recompile/pcode_emit` writes an instruction from its p-code in today's output form. XenonRecomp keeps the function around it
(labels, branches, calls, switch tables, the flush mode, its locals). For each instruction it asks the translator first, and the
translator either writes it or declines it.

The description it reads is `ppc_64_xenonexact_be.sla`, built from `ppc_64_xenon_be.slaspec` with `XENON_EXACT` set. It gives
the instructions as the console computes them where the stock description differs: the console's 32-bit mode for record forms
and carries, `divw`, `mulhw`, and `lvebx`, `lvehx` and `lvewx`. The decompiler's descriptions are unchanged. The `XENON_EXACT`
changes are listed as L12 in [Decompiler core](../design/decompiler-fork.md).

**Proof:** `recompile.x360.xenias_instruction_tests_through_the_pcode_translator`, every test file, 0 mismatches.

A lesson from this step: the instruction tests had silently stopped building after a rename, and a build failure was reported as a
skip, so the test passed with nothing checked. Both are fixed.

### Step 3: the titles on the new translator, behind a switch

`recompile-project --translator pcode` (off by default). History: the switch is gone since 2026-12-06.

**Proof:** Minecraft and Up `--check` as in the baseline, with frame times no worse. Without the switch, both titles' generated
files are byte-identical to the baseline digests.

Running the titles found three faults the instruction tests had not:

- **`divw`:** `XENON_EXACT`'s `divw` wrote 0 into the destination before dividing, so `divw r9,r9,r11` divided 0. Minecraft quit with
  an XAPI error.
- **`rldimi`:** its mask is a value its subtable exports as a cell of the constant space, and the translator read that cell from
  guest memory. Minecraft took a null read.
- **`mtfsf`:** it and the other writes of the FPSCR's controls were dropped, although the context keeps them. They are declined.

Each fault now has a test (`ppc_tests/own/instr_divide.s`, `instr_rldimi.s`, and `recompile.pcode_emit.*`). A person still
needs to play each title on the p-code translation.

### Step 4: the new translator is the default

Done so far, all behind `--translator pcode` (history: the switch is gone, pcode is the one translator):

- **The translator writes every instruction.** What it first left to XenonRecomp (function structure, system instructions, the
  fused multiply-adds, the reservation instructions, AltiVec and VMX128 operations, `mffs` and `mtfsf`) it now writes itself.
  - New `XENON_EXACT` operations cover the fused multiply-adds (one rounding, PowerPC's NaN rules), `lwarx` and `stwcx.` as a
    reservation, AltiVec's record compares setting CR6, and CTR's count-down testing the low word.
  - The vector operations are written as XenonRecomp wrote them (92 operations, SIMDe on the context's vectors, under the VMX
    flush mode), so a title's vector code computes what it did before.
  - This departs from the first plan, which wanted the emulator's operations shared: the emulator's are exact models,
    XenonRecomp's forms are what the titles play on and are faster. Sharing one implementation is left for later.
- **The source is as small as XenonRecomp's.** The first version wrote 3.4 times the source. What changed:
  - Single-use temporaries became expressions, and compares use the runtime's `compare<>`.
  - Floating values are the register's `f64`, a rotated word is `__builtin_rotateleft32`, and a conditional return is
    `if (c) return;`.
  - The instructions with a branch inside them are folded too.
- **The driver is CodeBreaker's.** `recompile/emit` writes each function, and `recompile/driver` writes the program's files from
  `config::Title` directly. XenonRecomp does not run.
  - `emit` writes labels, instructions, the ways out (goto, tail call, call by name, `setjmp` and `longjmp`, the save and
    restore helpers, a switch for a `bctr` with a table, a call through the indirect-call table), the flush mode, the
    fall-through into the next function, and the locals.
- **The function list is CodeBreaker's.** XenonRecomp's analysis is ported onto `recompile/discover` (`function_list`).
  - In order, it finds the save and restore helpers, the configuration's functions, the `.pdata` functions, the SEH filter
    funclets and the code addresses in data right after a function's end, every `bl` target, and the gaps between the functions
    found.
  - Compared with XenonRecomp's list on both titles: 0 differences.
- **The switch tables are CodeBreaker's alone.** XenonAnalyse added no table the finder lacked: it found none in Minecraft and
  added none of the 82 it found in Up. XenonAnalyse does not run under the switch.
- **The comments come from SLEIGH.** Every word is read by SLEIGH, so the comments read differently (`mfspr r12,LR` for
  `mflr r12`). The code is the same.
  - One word needed the description: POWER's `attn`, which binutils reads and the description did not.
  - Up holds one among data in its code section, and without it the function ended one word early.

**Proof, latest measurements** (2026-11-28). The titles' generated files are byte-identical to the baseline digests without the
switch, the instruction tests give 0 mismatches through both translators, and both titles present 6,600 frames in 120 s with no
stop:

| Title | Instructions written by p-code | Written by XenonRecomp | Functions | Switch tables |
|---|---:|---:|---:|---:|
| Minecraft | 2,055,017 | 0 | 42,718 (43,128 symbols) | 213 |
| Up | 2,084,861 | 0 | 29,402 (29,618 symbols) | 461 |
| Instruction tests | 5,087 | 0 | — | 0 mismatches |

**Cost.** Measured one title after another with the same build on a machine other work was also using. The load moves these times
by 30% or more, so the run-to-run noise is larger than the difference.

| Title | Translator | Source | Build | Build CPU | CPU a frame |
|---|---|---:|---:|---:|---:|
| Minecraft | XenonRecomp | 137 MB | 123.8 s | 455.5 s | 21.16 ms |
| Minecraft | p-code | 142 MB | 114.5 s | 428.9 s | 20.74 ms |
| Up | XenonRecomp | 141 MB | 84.1 s | 314.3 s | 20.84 ms |
| Up | p-code | 148 MB | 129.1 s | 404.7 s | 22.28 ms |

On an idle machine earlier the same day, XenonRecomp's builds took 86.6 s and 83.2 s, and the p-code builds 91.1 s and 86.5 s.

The p-code source is still 4% to 5% larger: the instructions with a branch inside them were the largest part (since folded) and the
vector operations' load and store wrappers remain. `--check` reports each build's time and CPU time and the CPU time the
program took in its run, read from the job object, so the 60-frames-a-second cap does not hide it.

**The Dashboard's modules** (2026-12-06). `xenon-recompile <config.toml>` now runs the one recompiler. `recompile/title_config`
reads the configuration in XenonRecomp's TOML form, and the one recompiler writes everything the Dashboard's modules use:

- **Relocatable code** (`relocatable_code = true`): labels `loc_<offset>`, calls through `PPC_LOOKUP_FUNC`, relocated immediates
  and return addresses as `PPC_RI(k)` and `PPC_RL(k)`, and a `//@R` line of values after each function, the form the Dashboard's
  `unify_module.py` reads.
- **The register settings:** `skip_lr`, `skip_msr` and the `*_as_local` settings.
- **Mid-assembly hooks** (`[[midasm_hook]]`): `registers`, `return`, `return_on_true` and `return_on_false`, `jump_address`,
  `jump_address_on_true` and `jump_address_on_false`, and `after_instruction`.
- **Patch files:** `patch_file_path`, applied with `formats/xex`'s patcher, and the patched module kept at `patched_file_path`
  when it is named.
- **`invalid_instructions`.**

A key or table the form does not have is refused. The command prints "N functions; X files generated, Y changed, Z stale
removed; W warning lines".

The rest of the retirement:

- `recompile-project --translator` is gone. `--translator pcode` is accepted and says pcode is the one translator; any other value
  is refused.
- The switch tables are the finder's alone (`recompile/switches`). `switch-tables` no longer writes `<out>.analysed.toml`.
- The instruction tests run through the one translator only.

**Proof, 2026-12-06:** the archived Dashboard's modules regenerated by both recompilers and compared.

| Modules | What was compared | Result |
|---|---|---|
| All 52 the Dashboard links (`bootanim`, `dash`, 50 system modules) | Function tables, bodies and files | The same, except `title_zune`: 70,093 entries agree |
| `dash_1888` (the 2.0.1888 dashboard; two mid-assembly hooks, one `return`, one `jump_address_on_true`) | Table entries, bodies, files, hooks | 13,333 table entries, 12,971 bodies and 55 files the same, the hooks called at the same places |
| `xam_17559` (relocatable, 8 hooks) | Functions, labels, lookups, hook calls, relocated values | 21,247 functions with the same labels, lookups and hook calls. Relocated values: 370,920 in both, the same in every function |

In `title_zune` XenonRecomp has one extra function, 0x92896D48. It took a word of `.reloc` (a relocation entry) for a pointer to
code. The one recompiler does not read `.reloc` as data.

The comparison found these faults in the one recompiler. Each is fixed and has a test:

- **Words that are no Xenon instruction** (POWER's `rlmi`, the PowerPC 440's `mullhwu` and `machhwsu`: data read as code) are now a
  trap, as XenonRecomp wrote them.
- **Instructions it declined** are written now: `vaddcuw`, `vsubcuw`, `vrlw` and `vrlw128`, `vrlb`, the VMX128 load and store
  left and right forms with the LRU hint (`stvlxl128` and the others), and `dcbt` with a TH hint.
- **A `b` to the next instruction as a function's last word** (8 in xam) was written as a jump to the next instruction of the same
  function. It now runs on into the next function, as on the console. This affected every program the one recompiler writes.
- **A warning about a branch to no known function** was printed twice.

Not done: the owner building and running the Dashboard on this output. The old rule was that XenonRecomp is deleted only after the
owner has run the Dashboard on the new recompiler. On 2026-12-05 the owner said to do both: add the Dashboard's forms and retire
XenonRecomp. The build and run on the Dashboard is still to be done by the owner.

**Speed** (the one place the times are given). Before 2026-12-06, `xenon-recompile` on the Dashboard's `dash` module took 21 to 37 s (by the machine's load), against XenonRecomp's
4.8 s, and on all 52 linked modules (three at a time) 1 min 10 s to 3 min 47 s, against 29 s: the writer ran on one thread, and the
SLEIGH reader holds a lock for each instruction. Since 2026-12-06 the driver writes the functions side by side, each thread with a
translator of its own (`driver::Workers`, `xenon::pcode_workers`; readers are made one at a time, under `isa::loading_lock`), the
files and log in function order as one thread writes them. On the project's test XEX (5,751 functions) `xenon-recompile` went from
6.9 s to 2.1 s on 16 processors, its output byte-identical. The Dashboard was not timed again, so its current time is not known.

### Step 5: rexglue and the older translator retire

Done 2026-11-30. `recompile` (one function with `--at`, the program with `--all`, `--check`) runs the one translator
(`recompile/standalone` and `recompile/driver`).

- **Gone:** `--runtime rexglue`, `src/recompile/rexglue`, `builders`, `powerpc`, `jumptable`, `gpu` and the rexglue project form,
  with their tests: 1,168 files and 17.4 MB.
- **Their coverage now:** `recompile.standalone.*` (6 tests), `recompile.command.*`, `source.ppc_recompiled.*` (C compiled with the
  Xbox 360 compiler, recompiled by p-code, built with clang-cl against `ppc_context.h`, and run: 5 cases) and Xenia's instruction
  tests.

**Proof, 2026-11-30:** Minecraft's and Up's generated files byte-identical before and after on both translators, and the
instruction tests 0 mismatches through both. Of the project's own test XEX (a small program), `recompile --all` writes 5,751
functions and 595,237 of 595,237 instructions in 12 s on one thread, and its 27 files compile (`--check`, 25 s, four at a time).

### Step 6: on L2

The emitter builds L2 and L2's C++ back end writes it, with the rule set `machine`.

**Proof:** the titles' generated C++ byte-identical to step 5's (or each difference reviewed and the titles checked again), and
the instruction tests at 0 mismatches.

### Step 7: a second CPU

A second CPU's description, register table and runtime. The CPU is chosen with the owner.

**Proof:** a program for it recompiled and run with the same result as on the emulator.

## Latest results

| What | Result | Date |
|---|---|---|
| The Dashboard's 52 linked modules, both recompilers | The same function tables, bodies and files, except one extra function of XenonRecomp's in `title_zune`; 70,093 entries agree | 2026-12-06 |
| `dash_1888`, both recompilers | 13,333 table entries, 12,971 bodies and 55 files the same; hooks at the same places | 2026-12-06 |
| `xam_17559`, both recompilers | 21,247 functions, the same labels, lookups and hook calls; relocated values: 370,920 in both, 0 functions different | 2026-12-06 |
| `xenon-recompile` time | See Speed under step 4 | 2026-12-06 |
| Minecraft, Up on the p-code translator (history: the switch is gone) | Every instruction by p-code, 6,600 frames in 120 s, no stop, before the output changed on 2026-12-05 and 2026-12-06 | 2026-11-28 |
| Both titles, generated files, default path and p-code path | Byte-identical to the baseline | 2026-11-30 |
| Xenia's instruction tests, both translators | 0 mismatches, 5,087 instructions by p-code (162 test files when counted on 2026-11-28) | 2026-11-30 |
| `recompile.*` unit tests after step 5 | 121 passed | 2026-11-30 |
| Whole-title checks of 51 recompilable titles | 47 ran 120 s with no stop, 36 at 6,600 frames, on XenonRecomp's output ([Games](games.md#how-titles-run)). Not repeated since 2026-12-06 | 2026-11-18 |

## What is left

- **The Dashboard on the one recompiler.** The owner building and running it on `xenon-recompile`'s output.
- **The speed of `xenon-recompile` on the Dashboard.** It writes side by side now; the Dashboard's modules are to be timed again.
- **Speed of the titles.** The never-slower rule is not yet shown on a quiet machine: CPU time a frame and clean build time each
  need several runs.
- **A person playing** each title on the p-code translation, and a run of Minecraft and Up after the output changed on 2026-12-05 and 2026-12-06 (0911fbabe, a96644494).
- **Step 6 and step 7.**

## Limits

- `xenon-recompile`'s function list (recompile/discover) is found on one thread; only the writing is side by side.
- The one recompiler does not read `.reloc` as data, so a code pointer XenonRecomp found only there (one function in
  `title_zune`) is not a function root.
- Eight of Xenia's tests were left out for XenonRecomp, which did not implement their instructions. They are no longer left out by
  name; a test the translator cannot write is left out and named in the run's output.
- A title is only as good as its runtime. Nothing here makes a title play by itself.

The full record, as of 3.0.0: [RECOMPILER.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/RECOMPILER.md).
