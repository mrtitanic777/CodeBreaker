[Documentation](../README.md) / Windows 95

# Windows 95

Windows 95 is the largest real-world proof of CodeBreaker. This page says what has been proven, where each group of modules stands,
what stays assembly, and what is left to do. Related pages: [lessons from the 16-bit rebuild](lessons.md) and [drivers](vxd.md).

![The Windows 95 proof](../images/architecture/09-windows95-proof.svg)

## At a glance

| Question | Answer | When |
|---|---|---|
| What boots? | 22 rebuilt modules take Windows 95 from Setup to the desktop (`regress install`) | PASS on 2026-11-30, one run. Not rerun since the 16-bit gate changes of 2026-12-05 to 12-07 |
| How much is C? | 808 of 8,727 functions (9%) of those 22 are built from C | Records of 2026-11-23 (the build of 2026-11-30 has 812 C functions in the 15) |
| How much is assembly? | 4,433 (51%) are called hand-written (a heuristic); 3,486 (40%) are compiled code shipped as instructions | Records of 2026-11-23 |
| What has no C at all? | Four of Setup's seven programs: SUWIN, SETUPX, SYSDETMG, NETDI (SETUP.EXE, W95INF16 and SUEXPAND have 36 functions as C since 2026-12-16) | Records of 2026-11-23; `regress install` of 2026-12-16 |
| What about the rest? | About 1,150 more modules are in the tree as older decompiler output; none is rebuilt or run | Audit of 2026-11-27 |
| Are the drivers done? | 222 drivers re-assemble byte for byte; 13 have booted rebuilt | Results of 2026-10-28 |

**Jump to:** [What has been proven](#what-has-been-proven) · [How the numbers are made](#how-the-numbers-are-made) ·
[Latest state](#latest-state) · [Which modules stay assembly](#which-modules-stay-assembly-and-why) ·
[The curated standard](#the-curated-standard-and-the-measured-gap) · [Open work](#open-work-ranked) · [Limits](#limits)

## The aim

Every function of every rebuilt module comes back as source in the language it was written in: C where it was compiled, assembly
where it was written by hand. The source must be readable, maintainable and modifiable, build with the period tools (OpenWatcom for
C, MASM-compatible assembly), and behave like the original.

It does **not** have to match the original byte for byte. Hand-written assembly stays assembly.

The standard for the C is the hand-curated source of two modules, `lzexpand` and `lz32`. The decompiler's output is measured
against it ([below](#the-curated-standard-and-the-measured-gap)), and the curated files are never overwritten.

## What has been proven

Rebuilt modules are put on Windows 95's own Setup CD in place of the originals, and Windows 95 is booted in QEMU (an emulator).
Each run uses a fresh CD and a fresh copy of the prepared disk.

| Gate | What is rebuilt | Pass means | Last recorded result |
|---|---|---|---|
| `regress all15` | the 15 modules of Setup's MINI.CAB | Setup's License Agreement page is on the screen | PASS on 2026-11-29 (5 min 2 s, one run, from the author's notes; no log in this checkout). The `regress setup` of 2026-11-30 also booted the 15 to the License page (57 s) |
| `regress setup` | the 15, plus Setup's seven 16-bit programs | the same | PASS on 2026-12-16 (one run all assembly, 35 min 39 s with the decompile cache cold; one run with SETUP.EXE, W95INF16 and SUEXPAND from C, 10 min 38 s with it warm) |
| `regress install` | all 22: Setup's wizard, the copy, FIX95CPU's disk, the restart, Windows finishing its setup | the desktop is on the screen | PASS on 2026-12-16, two runs (10 min 26 s and 10 min 57 s of machine time) with SETUP.EXE, W95INF16 and SUEXPAND from C |
| `vxd boot` | 12 drivers and `VMM32.VXD` | the desktop | PASS on 2026-10-28 ([drivers](vxd.md)); not repeated since |

- **Released 1.0.0 (2026-11-14):** gated with two runs of each: all15 2 of 2, setup 2 of 2, install 2 of 2.
- **The regression's rule is two runs.** Later work used one run per change to save machine time.
- **The 2026-11-30 runs** (Setup and install) were release checks, made between 12:11 AM and 12:51 AM, before that day's release commit.
- **Not rerun since the 16-bit gate changes of 2026-12-05 to 12-07** (27dec56be, ca6ead34f and others). No `regress` result after 2026-11-30 is recorded.

The screenshots below are from 2026-11-14.

| Welcome | License | Wizard | Copying | Desktop |
|---|---|---|---|---|
| ![Setup's Welcome dialog](../images/win95-setup-welcome.png) | ![Setup's License page](../images/win95-setup-license.png) | ![Setup's wizard](../images/win95-setup-wizard.png) | ![Setup copying files](../images/win95-setup-copy.png) | ![The desktop](../images/win95-desktop.png) |

### Exactly what was rebuilt

22 modules, 8,727 functions:

- **The 15 of MINI.CAB (Setup's mini-Windows):** KRNL386.EXE, GDI.EXE, USER.EXE, KEYBOARD.DRV, VGA.DRV, SYSTEM.DRV, MINIKBD.DLL,
  MSMOUS31.DRV, NOMOUSE.DRV, LMOUSE31.DRV, SOUND.DRV, COMM.DRV, VER.DLL, LZEXPAND.DLL, WIN87EM.DLL. Built from C where it proved
  safe, and from assembly otherwise.
- **Setup's seven 16-bit programs:** SUWIN.EXE, SETUPX.DLL, SYSDETMG.DLL, NETDI.DLL, SUEXPAND.DLL, W95INF16.DLL, SETUP.EXE.
  SUWIN, SETUPX, SYSDETMG and NETDI are built **as all assembly**, on purpose, because their C versions crash. SUEXPAND (30 of 46
  functions C), W95INF16 (5 of 12) and SETUP.EXE (1 of 7) are built from C with the gate, as MINI.CAB's are, since 2026-12-16.
- **Not rebuilt:** SUUTIL and W95INF32 (32-bit) and the WIN95_xx cabinets are still the originals (checked 2026-10-20, not
  re-checked since), and so are about 1,286 of the 1,308 binaries Windows 95 installs.
- **Stand-ins** (a function replaced by one that returns 0): none, in any of the 22.

## How the numbers are made

Every number comes from a tool's own output, so a table can be made again. Rule for this page: each total uses one date. Where a
newer measurement covers only some rows, it is shown beside the table, never added into it.

```powershell
codebreaker regress all15 --runs 2     # per module: functions, C, assembly, gated; also boots Setup to the License page
codebreaker regress setup              # the same with Setup's seven programs (four all assembly, three from C; --c NAME,... for more)
codebreaker regress install            # Setup to the desktop on all 22 modules
codebreaker build <module> --no-run    # one module: its report, module.l2.json, and <build folder>/source
codebreaker build <module> --check-source   # make the source form alone with wmake and compare the image
codebreaker origin <module>            # which functions were written in assembly
codebreaker source-score <curated folder> <source form> --pairs   # the gap to curated C
codebreaker teeth <module>             # break functions the judge passed: does it notice?
```

`<build folder>/module.l2.json` is the build's own record of every function. Each one is a C function, or a machine fragment with
the recorded reason ("written in assembly: ..." or "its C is not used: ...").

The columns of the tables below mean this:

- **C:** a function built from decompiled C and trusted.
- **Hand asm:** a function the original's author wrote in assembly (the `origin` classification).
- **Kept as asm:** a function that `origin` says was compiled C, but whose instructions the image keeps because its C is not trusted.
- **No C compiled:** the part of "kept" where the compiler rejected the C.

`regress` builds exactly two lists: the 15 modules (`all15`) and Setup's seven (`setup`); `install` is both, 22 in all.

## Latest state

Each part below has its own date. Totals are never added across dates.

### The 22 boot modules, 2026-11-23

From each module's `module.l2.json` of 2026-11-23. This is the newest complete per-module table. The earlier audit of 2026-11-14
read C 753, kept 367 and gated 72 for all15; the work since then is in these numbers.

The totals, all of 2026-11-23:

| Set | Functions | C | Hand asm | Kept as asm |
|---|---:|---:|---:|---:|
| all15 | 3,771 | 808 (21%) | 2,651 (70%) | 306, plus 6 with no C compiled |
| setup7 | 4,956 | 0 | 1,782 (36%) | 3,174 (102 with no C compiled) |
| install (22) | 8,727 | 808 (9%) | 4,433 (51%) | 3,486 (40%) |

Of all15's 808 C functions, 138 (17%) have a real name (as of 2026-11-23).

<details>
<summary>Per-module table, 22 modules, 2026-11-23</summary>

| Module | Functions | C | Hand asm | Kept as asm | No C compiled | C named |
|---|---:|---:|---:|---:|---:|---:|
| KRNL386.EXE | 679 | 21 | 639 | 19 | 0 | 8 |
| GDI.EXE | 883 | 132 | 702 | 47 | 2 | 40 |
| USER.EXE | 1,613 | 576 | 814 | 222 | 1 | 54 |
| KEYBOARD.DRV | 34 | 3 | 26 | 5 | 0 | 2 |
| VGA.DRV | 197 | 3 | 191 | 2 | 1 | 3 |
| SYSTEM.DRV | 13 | 2 | 11 | 0 | 0 | 2 |
| MINIKBD.DLL | 2 | 0 | 2 | 0 | 0 | 0 |
| MSMOUS31.DRV | 50 | 2 | 46 | 2 | 0 | 2 |
| NOMOUSE.DRV | 4 | 0 | 4 | 0 | 0 | 0 |
| LMOUSE31.DRV | 59 | 3 | 52 | 4 | 0 | 1 |
| SOUND.DRV | 37 | 6 | 29 | 2 | 0 | 4 |
| COMM.DRV | 84 | 2 | 82 | 0 | 0 | 2 |
| VER.DLL | 31 | 24 | 3 | 2 | 2 | 7 |
| LZEXPAND.DLL | 46 | 32 | 13 | 1 | 0 | 12 |
| WIN87EM.DLL | 39 | 2 | 37 | 0 | 0 | 1 |
| **all15** | **3,771** | **808 (21%)** | **2,651 (70%)** | **306, plus 6 with no C compiled** | — | **138 (17% of the C)** |
| SUWIN.EXE | 779 | 0 | 130 | 649 | 26 | n/a |
| SETUPX.DLL | 1,466 | 0 | 299 | 1,167 | 40 | n/a |
| SYSDETMG.DLL | 1,170 | 0 | 331 | 839 | 9 | n/a |
| NETDI.DLL | 1,476 | 0 | 1,000 | 476 | 27 | n/a |
| SUEXPAND.DLL | 46 | 0 | 13 | 33 | 0 | n/a |
| W95INF16.DLL | 12 | 0 | 5 | 7 | 0 | n/a |
| SETUP.EXE | 7 | 0 | 4 | 3 | 0 | n/a |
| **setup7** | **4,956** | **0** | **1,782 (36%)** | **3,174** | **102** | — |
| **install (22)** | **8,727** | **808 (9%)** | **4,433 (51%)** | **3,486 (40%)** | — | — |

</details>

The sums follow from the rows (checked for this page). In the setup7 rows the "kept" count is what `regress setup` builds on
purpose, so the reason text "its C is not used:" with nothing after it says nothing about the function.

Built the same way but outside the 22: REGEDIT.EXE (152 C functions, no assembly), XCOPY32.EXE (40 C) and UNINSTAL.EXE (5 C, 4
assembly, 1 kept).

**Newer regress lines, 2026-11-28 to 29** (not added to the table):

- USER C 579, gated 37; GDI C 133, gated 16; VER C 24; LZEXPAND C 32, gated 0.
- `regress all15` passed on that build.
- The source-form work after that (names only) was not run through `regress`, because the images the gate booted did not change.

### Why 306 functions are still instructions

Each of the 306 kept functions has one reason, read from the recorded reason text (2026-11-23, all15 only).

| Reason | Functions | Where |
|---|---:|---|
| no room in a fixed-size segment (KERNEL, GDI and USER's segment 1 must keep the original's size) | 104 | USER 78, GDI 12, KRNL386 10 |
| its return register, or a result register the callers read (AX, DX, ES, flags) | 50 | USER 45, GDI 5 |
| its C differs when run beside the original (the gate's verdict) | 43 | USER 32, GDI 6, LMOUSE31 3, MSMOUS31 2 |
| reads a variable the C never sets (a register live in at entry) | 43 | USER 29, GDI 8, KRNL386 3 |
| calls a function that leaves DS changed | 20 | USER 14, GDI 3, KRNL386 2 |
| reads ES as entered | 19 | USER 10, GDI 5, KRNL386 4 |
| passes the caller's CS | 9 | — |
| other (flags return, contract) | 17 | — |
| the OpenWatcom compile of the decompiled C fails (counted apart) | 6 | VER 2, GDI 2, VGA 1, USER 1 |

The class counts match the 306 only within rounding: a reason that names two causes is assigned to the first one printed. What each
class means, and how the solved ones were solved, is in [the lessons](lessons.md#what-makes-a-function-unsafe-in-c).

### Where the readable source is kept

Since 2026-11-28 all 15 MINI.CAB modules are in the Windows 95 source tree in authored form: 14 as the build's *source form*, and
LZEXPAND as its curated C. A 16-bit module build writes `<build folder>/source`:

- **C files:** one per function rebuilt from C (`s<segment>/<name>.c`).
- **Assembly pieces:** the functions kept as instructions, in `asm/`, each with its reason.
- **Shared files:** `data.c`, one `m.h`, the `.def`, the public header, the resources, the original's DOS stub.
- **Build files:** a linker file (`m.lnk`) and a `makefile` for OpenWatcom's own `wmake`, with no absolute path.
- **A generated `RECOVERY.md`:** what is C, what is assembly and why, and where every name came from.

`build --check-source` makes the form with stock `wmake`, `wcc`, `wasm`, `wlink` and `wrc` in a copy and compares the image. It
links an image identical to the build's for all 15 modules. KRNL386's delivered file also gets the build's three-byte length patch
of the MZ header, a CodeBreaker step.

Imports are called by name as the SDK spells them (`GlobalLock`, not `KERNEL_18`): imports called by number 450 to 18, call sites
967 to 1 (2026-11-28). In the Windows95 repository this is commit `32c1b125`. The old Microsoft-C `build.mk` files and generated
`STATUS.md` files of those folders are gone.

### The rest of the tree, 2026-11-27 snapshot

The audit of 2026-11-27 counted the other modules in the Windows95 repository (HEAD `7573d480`, before the commit above).
[The module table](modules.tsv) holds one row per module folder; the totals below were computed from it. The 14 folders replaced
afterwards still read "shell" in it.

| State | Modules | Meaning |
|---|---:|---|
| `vxd-asm` | 222 | ring 0 driver as driver-kit macro assembly, plus byte-exact per-segment assembly |
| `curated` | 2 | lz32 and lzexpand: `RECOVERY.md`, named, headers, `owbuild.json` |
| `raw-compiles` | 130 | function bodies; every `.c` compiles with OpenWatcom as it stands |
| `raw-no-compile` | 488 | function bodies; at least one file does not compile |
| `shell` | 303 | a `.c` of globals and cross-reference comments only, no function body |
| `vendored-original` | 21 | `msdos/`: MS-DOS source rebased to 7.10, not a reconstruction. Its origin and licence are not stated here |
| `no-source` | 6 | comm/ras, drivers/_root, print/HPVRES, shell/MORICONS, vmm32/_root, vnet/_root |
| **all** | **1,172** | 1,126 map to a corpus binary |

What the tree holds:

- **Function bodies:** 620 modules (not counting the vendored DOS source) hold 30,649 bodies in C.
- **How much that is:** the function store knows 149,203 functions in those modules, so the tree carries about a fifth of what the
  current engine can already produce.
- **`unsorted/`:** 535 folders (46% of the tree) are modules whose component was never decided (placement confidence `low` for 487,
  `none` for 48).
- **Build recipes:** all 186 `build.mk` files in the tree use Microsoft C flags with paths into a folder that no longer exists, and
  none names OpenWatcom (measured 2026-11-27, before the 14 folders above were replaced). Two modules (lz32, lzexpand) have an
  `owbuild.json`.
- **Ledgers of the older pipeline** (2026-11-20 and earlier): of 922 authored modules, 917 link, with 4,519 stubs across 879 modules
  and an image a median 46% of the retail file's size. `modules.tsv` totals 4,325 stubs, a few fewer, because it is joined by
  module name.

**Compiles with OpenWatcom as it stands** (`codebreaker compile`, OpenWatcom's own headers, no module include path):

| Set | Files | Compile |
|---|---:|---:|
| modules with function bodies | 2,092 | 518 (25%) |
| shell modules | 1,261 | 1,090 (nothing in them to compile) |
| all | 3,353 | 1,608 (48%) |

131 of the 620 modules compile completely (130 `raw-compiles` and lzexpand). The 1,574 failing files that hold bodies fail first on
one of these:

| First error | Files |
|---|---:|
| an undeclared symbol (the decompiler's own temporaries, such as `r24`) | 1,030 |
| a type the file never declares (`WORD`, MFC macros) | 320 |
| a function returning a value it is declared not to | 102 |
| other causes | 107 |
| no finish in 120 seconds | 15 |

These are the audit's per-file counts; the TSV keeps the first error per module only. Replacing these files with the current
engine's output, not patching them, is the fix.

### How well the engine's C behaves, by function store

`design/codebreaker/functions.sqlite` (in the Windows95 repository, not in this one), judged 2026-11-20 and 21, 1,149 modules, on the
verifier profile of that date. These are verdicts on the engine's candidates, not on the tree's committed C.

> [!WARNING]
> An older verifier passed 41% of bodies it should have rejected (found 2026-10-12), so older "verified" numbers are void.

| Verdict | Functions |
|---|---:|
| verified | 83,773 (41%) |
| weak | 50,409 |
| unverified | 47,441 |
| does not compile | 7,779 |
| not judged or no source | 14,502 |
| **total** | **203,904** |

For the boot modules, verified of judged:

| Module | Verified | Share |
|---|---:|---:|
| USER | 505 of 2,317 | 22% |
| GDI | 293 of 1,657 | 18% |
| KRNL386 | 154 of 1,166 | 13% |
| SETUPX | 1,018 of 2,932 | 35% |
| SUWIN | 638 of 1,558 | 41% |
| SYSDETMG | 372 of 2,340 | 16% |

The two small ones: LZEXPAND 54 of 92, VER 30 of 62.

- **Against the original:** whole-export runs (the ledger `BEHAVIOR.csv`, 2026-10, Win16 modules only) tested 4,414 exports and
  found 174 equivalent (3.9%). No PE module was tested. This is an October figure from the old verifier: treat it as void, like the
  other numbers from before the fix of 2026-10-12.
- **Tree C:** nothing outside the 22 modules has been run by building the tree's own C.
- **Drivers:** the 222 drivers re-assemble byte for byte (903 of 903 objects) and 13 of them booted rebuilt on 2026-10-28: see [drivers](vxd.md).

## Which modules stay assembly, and why

The rule: hand-written assembly stays assembly. Reasons differ, and it matters which one applies.

| What | How many | Why it is assembly |
|---|---:|---|
| Windows 95's 222 drivers | 222 modules | written in assembly with the driver kit's macros: the right language |
| MS-DOS source | 21 modules | the source as vendored in the Windows95 repository; its origin and licence are not stated here |
| The real-mode boot chain (IO.SYS, COMMAND.COM and others) | — | annotated assembly in the Windows95 repository's `design/recon/` |
| Boot-set functions the `origin` check calls hand-written | 4,433 of 8,727 | a classification by instruction shapes, not a recovered fact (see the note below) |
| GDI's flat-thunk segments (36 and 38) | — | 32-bit assembly written by the thunk compiler: correct as assembly |
| Compiled functions kept as instructions in the 15 boot modules | 306 | the C is not trusted yet; [reasons above](#why-306-functions-are-still-instructions). These are work, not a decision |
| Compiled functions of Setup's seven programs | 3,174 (2026-11-23) | the C versions of SUWIN, SETUPX, SYSDETMG and NETDI crash, so they are built as assembly; 36 of SETUP.EXE, W95INF16 and SUEXPAND are C since 2026-12-16; also work, not a decision |

`origin` judges "hand-written" by instruction shapes: an argument in CX, `JCXZ`, `IN`, a function that reads a register it never
sets.

Two cautions:

- **The 51% "hand assembly" is high** for modules Microsoft is unlikely to have written mostly in assembly (USER 814 of 1,613, GDI
  702 of 883). Any that are compiled C belong with the 306.
- **The assembly of a 16-bit function is readable only in what it keeps.** The pieces carry their reason, but no names beyond the
  function's own, and `db` runs for encodings the assembler would not reproduce.

## The curated standard and the measured gap

`codebreaker source-score <curated folder> <source form>` pairs each function of the curated C with the source form's function of
the same place (by name, by address, else by order within the segment). It counts, on both sides, what makes the difference.

The only boot module with curated C is LZEXPAND (lz32 is 32-bit and has no source form yet). Of its 31 functions, 20 pair (12 by
name, 8 by order): the curated one is of a fuller build whose segments 10 and 11 lie differently from MINI.CAB's.

Gap by kind (a kind's gap sums its metrics):

| Kind | 2026-11-28 start | 2026-11-29, after 18 fixes |
|---|---:|---:|
| names | 1,280 | 929 |
| types | 992 | 36 |
| expressions | 832 | 364 |
| constants | 448 | 115 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |
| **sum** | **3,745** | **1,637** |

What the fixes were, in one line each:

- **Globals:** the data segment's globals by name (`g_<offset>`, tables as arrays).
- **Spelling:** the period's spelling (`WORD`, `DWORD`, `MAKELONG`) in place of the decompiler's `uint2`, `CONCAT22`.
- **Locals:** named for what they hold (`hMem`, `lpMem`, `hf`).
- **Calls:** Windows functions in the SDK's argument order, with the SDK's constants by name (`GMEM_MOVEABLE`).
- **Far pointers:** kept as words made one pointer, and held in locals or parameters.
- **Structures:** one structure per table of handles, once for the module; fields, parameters and locals named by the SDK type they
  are passed as.

Each fix was checked with `--check-source`, and the ones that changed an image were gated and run through `regress all15`.

What is left, and why the numbers have a floor for now:

- **Comments (168) and files (21 against 11).** The decompiler writes no comments; the curated source has 168. The source form uses
  32 C files where the curated has 11 (one function per file against its groups).
- **Names (929).** The binary gives no names. A global `g_0030` is still a placeholder, and so are most `sub_<seg>_<off>` functions
  (138 of 808 C functions have a real name). Names come from the symbol store, the module's own tables and the SDK; the rest
  needs a person or accepted proposals (`codebreaker names`).
- **Control flow already matches** (loops and returns equal, 3 gotos).
- **LZEXPAND's far pointers and handle table** are now `lpMem->hf`-style structures.
- **Still open:** the far addresses of globals written as `MK_FP(codebreaker_ds(), 0x27c)` (9 in LZEXPAND), the DWORD fields still
  kept as two words (`cbOrig`, `pos`, `base`), and globals named by role (`g_current`).

## Open work, ranked

Ranked by how much each blocks and whether other work waits on it. The finish line: every function of every rebuilt module back as
source in its original language, no gated functions, no stand-ins, and `regress all15`, `setup` and `install` passing.

1. **Setup's seven programs: 3,174 compiled functions, 36 as C** (SETUP.EXE, W95INF16 and SUEXPAND, 2026-12-16). The largest single block.
   - SUWIN's C reaches the License page and then faults.
   - SETUPX's faults at start (14 functions bisected, cause unknown: `config/build/kept_as_asm.txt`).
   - NETDI refuses assembly in 5 segments and falls back to C, and its build takes 30 to 100 minutes.
   - Method that worked: first ring 3 fault, then the live-VM gdb tools ([lessons](lessons.md#finding-a-bug-that-only-the-vm-shows)).
   - Order: smallest module first. Done: SETUP.EXE, W95INF16, SUEXPAND (2026-12-16, `regress install` twice). Next: SUWIN 649, SYSDETMG 839, NETDI 476, SETUPX 1,167; try one with `regress setup --c NAME` (or `install`).
2. **The 306 (plus 6) kept functions of the 15 boot modules** (USER 222, GDI 49, KRNL386 19 on 2026-11-23). Each class fixed once
   moves many functions, and each fix is proved by `regress all15`. In order of size:
   - No room in fixed segments (104): a packing change, not a decompiler one (pack into holes and the resident part).
   - Result-register and ES/DS/CS contracts the C cannot express (98).
   - Register live-in the lifter does not model (43): the keystone item, in the decompiler core and `describe_ne_facts.cpp`.
   - The gate's verdicts (43): the mouse drivers' `DISABLE` and `POWEREVENTPROC` are a gate artefact (it answers a call through a
     data-segment pointer with `INQUIRE`). Relaxing the gate needs `codebreaker teeth` first.
3. **Check the "hand assembly" classification (4,433 functions).** A comparison with compiler idioms and the Win3.1 and Win95 SDK
   samples, per segment, settles which are really compiled C.
4. **Names, types and structure of the boot set's C** (808 functions): the gaps above.
   - The decompiler does not yet type a 16-bit export's parameters from the SDK prototype (the source form only renames them).
   - Doing so changes the code every boot module is compiled from, so it needs the gate and `regress all15` again.
   - Next steps: far addresses of globals, DWORD fields, names for globals by role and functions by their callers.
5. **Put the authored form of the other modules in the tree** (Setup's seven first, then the engine's output for the rest, about
   1,150 modules and 149,000 functions).
   - Make the tree's C self-contained and compilable by fixing the writer once: declare or remove temporaries, include the SDK
     header the imports imply, one `m.h` per module.
   - Decide the 535 `unsorted` components.
   - One recipe form only (`makefile` for OpenWatcom), no absolute paths; the remaining `build.mk` files go.
6. **Prove more modules.** `regress install` on more than the 22 (the neighbours of MINI.CAB: KERNEL32, USER32, GDI32, SHELL32, the
   drivers the boot loads), and behaviour evidence beyond the function store's 41%.
7. **Drivers:** names from the VMM and driver service tables and symbol files for 18,243 `sub_` routines; booting more than 13 of
   222 (`vxd boot --bisect` over the rest).
8. **The edges:** the Setup chain's remaining originals; the 6 no-source folders, the 3 code-less resource DLLs, fonts and 1,067
   data files that have no place in the tree; a `RECOVERY.md` per module (generated for the 14 source forms, written by hand for 2,
   missing for the rest).

Also: KEYBOARD.DRV still keeps 5 compiled functions as instructions (three small stubs that find no room), and the `regress` help
line lists `all15|setup|slow` although `install` also works.

## modules.tsv

[The module table](modules.tsv) is the per-module table of 2026-11-27: 1,172 rows, one per module folder of the Windows95
repository, tab-separated, with a header row. It is a snapshot: it does not show the commit of 2026-11-28.

<details>
<summary>The columns of modules.tsv (13 groups)</summary>

| Column | Meaning |
|---|---|
| `component`, `module` | the folder (`base`, `core`, `drivers`, `vmm32`, `comm`, `mmedia`, `ole`, `print`, `setup`, `shell`, `mapi`, `games`, `unsorted`, `msdos`, `vnet`) |
| `corpus`, `fmt` | the binaries the folder holds and their format (PE, NE, LE, MZ) |
| `origin_lang` | what the original was written in (C/PE, C/NE, asm/LE, asm/MZ, C/MZ), from the authored layer |
| `tree_lang` | what the tree holds: C, asm, vendored, none |
| `state` | `vxd-asm`, `curated`, `raw-compiles`, `raw-no-compile`, `shell`, `vendored-original`, `no-source` |
| `readability` | `shell`, `raw`, `partly-named`, `named`, `ddk-macro-asm`, `original`, `none` (see the note below) |
| `files`, `c_files`, `asm_files`, `loc` | file counts and lines |
| `bodies`, `statements`, `sub_refs`, `gotos`, `comments` | counted from the C by a brace-depth scan |
| `db_lines`, `asm_code_lines`, `asm_labels` | counted from the assembly |
| `store_functions`, `v_verified`, `v_weak`, `v_unverified`, `v_nocompile`, `v_other` | the function store's latest verdicts for the module's corpus binaries |
| `compile_ok`, `compile_total`, `first_error` | the OpenWatcom sweep: files that compile, files, first error of the module |
| `authored_build`, `authored_size_pct`, `authored_stubs`, `export_parity`, `exports_missing`, `behav_tested`, `behav_equiv` | the authored layer's ledgers: links, size against retail, stubs, exports present, exports run against the original |
| `buildall` | the older build-all ledger (status and build) |
| `placement_conf`, `curated`, `boot_set`, `legacy_files` | how sure the placement is; `yes` for lz32 and lzexpand; `all15`, `setup7` or `built` (REGEDIT and XCOPY32); files of the old layout |

</details>

`readability` comes from references to `sub_<hex>` per function body: under 1 is named, 1 to 4 partly named, 4 and over raw.

Totals the TSV reproduces:

- 1,172 rows, with the states as in the table above.
- 3,353 C files, of which 1,608 compile.
- 203,904 store functions (83,773 verified).
- 620 modules with bodies, holding 30,649 function bodies (the audit's total of 33,215 includes 2,566 bodies of the vendored DOS
  source).
- 19 folders carry a `boot_set` mark for the 22 modules (all15 12, setup7 7), and 2 more are marked `built` (REGEDIT, XCOPY32).
  Three of the 15 MINI.CAB modules (KEYBOARD, MINIKBD, WIN87EM) carry no mark.

## Limits

- The 22 modules boot (2026-11-30, one run each; not rerun since the 16-bit gate changes of 2026-12-05 to 12-07); the other 1,150 are in the tree as older decompiler output (most not self-contained, mostly unnamed) and are
  not rebuilt or run as part of anything.
- Setup's seven programs have no C at all. 3,486 of the 22 modules' 8,727 functions (40%) are compiled code shipped as instructions.
- The "hand assembly" count (4,433) is a heuristic.
- The gate's pass or fail for a boot is read from pixels (the License page's grey, the desktop's colour), not from Setup's state.
- The latest Setup and install passes (2026-11-30) are one run each, not the two that the regression's rule asks for.
- Not run for this page: any regression, any driver rebuild, any tree C.

The full record, as of 3.0.0: [WIN95_AUDIT.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_AUDIT.md),
[WIN95_COMPLETION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_COMPLETION.md),
[WIN95_TRACK1.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_TRACK1.md).
