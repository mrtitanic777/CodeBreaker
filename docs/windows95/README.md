[Documentation](../README.md) / Windows 95

# Windows 95

Windows 95 is CodeBreaker's largest real-world test: modules are rebuilt from recovered source, put back into Windows 95 and booted.
This page says what has been proven, how to repeat it, what stays assembly, how drivers are handled, and what is left.
The traps met on the way are in [the lessons](lessons.md). One file, the encryption provider, is only accepted
signed: [how that check works and what was done](signed-encryption.md).

![The Windows 95 proof](../images/architecture/09-windows95-proof.svg)

## At a glance

| Question | Answer |
|---|---|
| Do the 15 modules of Setup's mini-Windows work rebuilt? | Yes: `regress all15 --runs 2` passed on 4.0.0 (2026-12-24) |
| Does a whole install work with rebuilt files? | Yes: with 471 rebuilt programs and libraries, Setup to the desktop (2026-12-29, one run); 49 of 50 programs behave as with Microsoft's files ([details](#a-whole-install-2026-12-29)) |
| How much of the 146 16-bit files is C? | 18,026 of 28,746 functions (63%, 2026-12-29). The build runs each beside the original's code and keeps the assembly where they differ |
| How much of the 15 is C? | 1,023 of 3,798 functions (27%); USER.EXE 758, GDI.EXE 158 (2026-12-24) |
| Is the rest hand-written? | No. It mixes hand-written assembly with compiled functions whose C is not trusted yet |
| What about the source tree? | About 1,150 modules are there as older decompiler output; the rebuilt files are not made from it |
| Drivers? | 222 re-assemble byte for byte; 13 have booted rebuilt ([Drivers](#drivers)) |

## The aim

Every function of every rebuilt module comes back as source in the language it was written in: C where it was compiled, assembly
where it was written by hand. The source must be readable and modifiable, build with OpenWatcom (C) and a MASM-compatible assembler,
and behave like the original. It does not have to match byte for byte. Hand-written assembly stays assembly.

The standard for the C is the hand-curated source of two modules, `lzexpand` and `lz32`. The curated files are never overwritten.

## What has been proven

Rebuilt modules replace the originals on Windows 95's own Setup CD or disk, and Windows 95 is booted in QEMU. Each run uses a fresh
CD and a fresh copy of the prepared disk.

| Gate | What is rebuilt | Pass means | Last recorded result |
|---|---|---|---|
| `regress all15` | the 15 modules of Setup's MINI.CAB | Setup's License Agreement page shows | PASS 2026-12-24 on 4.0.0, two boots of two (45 min, of which building took 43) |
| `regress setup` | the 15 and Setup's seven 16-bit programs | the same | PASS 2026-11-30 (a release check). 2026-12-16 also passed. Not run on 4.0.0 |
| `regress install` | all 22: the wizard, the copy, FIX95CPU's disk, the restart, Windows finishing setup | the desktop shows | PASS 2026-12-23 at 12:22 PM, one run, 12 min (recorded in that day's commit). Not run on 4.0.0 |
| `vxd boot` | 12 drivers and `VMM32.VXD` | the desktop | PASS 2026-10-28; not repeated since |

- The rule for a regression is two runs. Many results above are one run.
- The screen is judged from its pixels (the License page's grey, the desktop's colour), not from Setup's state.
- The `slow` tier of `regress` was not run on 4.0.0 either.

Beyond Setup's modules, using the installed system's own 16-bit files (commit records of 2026-12-23, no `regress` tier covers these):

- Windows 95's desktop, Start menu, Notepad and WINFILE work with 15 small 16-bit files rebuilt, together with a KRNL386 rebuilt from
  C and assembly (94 functions C, 1,093 assembly).
- The installed GDI runs with all its C. USER got further but not all the way.
- A function-by-function check of 25 modules' 16-bit files: 1,667 of 2,221 functions match as C. This is not a boot test.

The screenshots below are from 2026-11-14.

| Welcome | License | Wizard | Copying | Desktop |
|---|---|---|---|---|
| ![Setup's Welcome dialog](../images/win95-setup-welcome.png) | ![Setup's License page](../images/win95-setup-license.png) | ![Setup's wizard](../images/win95-setup-wizard.png) | ![Setup copying files](../images/win95-setup-copy.png) | ![The desktop](../images/win95-desktop.png) |

### A whole install, 2026-12-29

Setup ran from a CD with rebuilt files to the desktop in 21 minutes, in QEMU without Windows' hypervisor.

- **Rebuilt:** 471 different files, of 16 and 32 bits. That is what a base install has, without the drivers, `IO.SYS` and `COMMAND.COM`.
  Seven more are rebuilt but stay Microsoft's here, because they lie inside installers on the CD (`REGSVR32.EXE`, `RICHED20.DLL` and others).
- **Programs:** 50 were opened and closed afterwards. 49 cover the same part of the screen and end the same way as with Microsoft's files.
  `XCOPY32` differs: its window has another size.
- **Used, not only opened:** WordPad and Notepad (typing, saving, finding), the control panels, the Briefcase, setting up file sharing, adding a printer, and
  the [encryption provider](signed-encryption.md).
- **One run.** The rule for a regression is two.

Opening a program says little: a crash box is a window too. The test's pictures were looked at, and compared with Microsoft's.

### Exactly what is rebuilt

- **The 15 of MINI.CAB:** KRNL386.EXE, GDI.EXE, USER.EXE, KEYBOARD.DRV, VGA.DRV, SYSTEM.DRV, MINIKBD.DLL, MSMOUS31.DRV, NOMOUSE.DRV,
  LMOUSE31.DRV, SOUND.DRV, COMM.DRV, VER.DLL, LZEXPAND.DLL, WIN87EM.DLL.
- **Setup's seven 16-bit programs:** SUWIN.EXE, SETUPX.DLL, SYSDETMG.DLL, NETDI.DLL, SUEXPAND.DLL, W95INF16.DLL, SETUP.EXE.
  - By default `regress` builds SUEXPAND, W95INF16 and SETUP.EXE from C and the other four as all assembly. `--c NAME,...` builds more
    from C.
  - The four have also worked from C: SUWIN with 468 of its 473 functions installed Windows (2026-12-21, one run); SYSDETMG with 947
    functions in C passed Setup's hardware detection; and the 2026-12-23 work ran SETUPX and NETDI from C to the desktop. How many
    functions of each were C in the 12:22 PM run is not recorded.
- **Stand-ins** (a function replaced by one that returns 0): none in the 15.
- **Not rebuilt:** SUUTIL and W95INF32 (32-bit) and the WIN95_xx cabinets are the originals (checked 2026-10-20, not again).

## How to repeat it

```powershell
codebreaker regress all15 --runs 2     # per module: functions, C, assembly, gated; boots Setup to the License page
codebreaker regress setup              # the same with Setup's seven programs (--c NAME,... builds more from C)
codebreaker regress install            # Setup to the desktop on all 22
codebreaker build <module> --no-run    # one module: its report, module.l2.json, and <build folder>/source
codebreaker build <module> --check-source   # make the module from its source form alone and compare the image
codebreaker origin <module>            # which functions were written in assembly
codebreaker source-score <curated folder> <source form> --pairs   # the gap to curated C
codebreaker teeth <module>             # break functions the judge passed: does it notice?
```

`regress` needs QEMU, your own Windows 95 files and 30 GB free. It runs at most 3 machines at once (`--vms`, default 1).
`install` defaults to one run, the others to two. `CB_MACHINE_WINDOW=1` shows each machine in a window; click and type nothing there, for
the test does both.

Without Windows' hypervisor QEMU translates the instructions itself, and QEMU 11.1.0 has a fault there that ends Setup now and then with
"SUWIN caused an Illegal Instruction in module SYSDETMG.DLL at 0003:FB7A", while it analyzes the computer. A near call back past the start of
a 64 KB segment comes out at the segment's end, as on a real processor; when that call and the bytes before the segment lie in the same 4 KB
of memory, QEMU goes to those bytes instead. QEMU's own log showed it (2026-12-28: the call at 0003:0114 of our `SYSDETMG.DLL`). Nothing is
wrong with the file: run the install again. With `CB_INSTALL_DISK` set, the machine's memory at such a box is kept.

`<build folder>/module.l2.json` records every function: a C function, or a machine fragment with the reason it is not C.

A 16-bit module build writes `<build folder>/source`:

- one C file per function rebuilt from C (`s<segment>/<name>.c`);
- the other functions as assembly pieces in `asm/`, each with its reason;
- `data.c`, one `m.h`, the `.def`, the public header, the resources and the original's DOS stub;
- `m.lnk` and a `makefile` with no absolute path: for OpenWatcom's `wmake`, or for `codebreaker nmake` where CodeBreaker's own compiler built the module;
- `RECOVERY.md`: what is C, what is assembly and why, and where every name came from.

`--check-source` linked an image identical to the build's for all 15 MINI.CAB modules (2026-11-28). KRNL386's delivered file also
gets the build's three-byte length patch of the MZ header, a CodeBreaker step. Imports are called by their SDK names (`GlobalLock`,
not `KERNEL_18`). In the separate Windows95 source repository, 14 of the 15 are stored in this form and LZEXPAND as its curated C
(2026-11-28).

## Latest state

Each table has its own date. Totals are never added across dates.

### The 15 boot modules, 2026-12-24 (4.0.0)

From `regress all15`. "Assembly" is every function not built from C. "Gated" (part of assembly) is where the build's check found
the C behaving differently.

| Module | Functions | C | Assembly | Gated |
|---|---:|---:|---:|---:|
| KRNL386.EXE | 679 | 29 | 650 | 2 |
| GDI.EXE | 885 | 158 | 727 | 26 |
| USER.EXE | 1,613 | 758 | 855 | 30 |
| KEYBOARD.DRV | 37 | 4 | 33 | 1 |
| VGA.DRV | 197 | 6 | 191 | 1 |
| SYSTEM.DRV | 13 | 2 | 11 | 0 |
| MINIKBD.DLL | 2 | 0 | 2 | 0 |
| MSMOUS31.DRV | 61 | 2 | 59 | 2 |
| NOMOUSE.DRV | 4 | 0 | 4 | 0 |
| LMOUSE31.DRV | 70 | 5 | 65 | 1 |
| SOUND.DRV | 37 | 4 | 33 | 0 |
| COMM.DRV | 84 | 2 | 82 | 0 |
| VER.DLL | 31 | 23 | 8 | 3 |
| LZEXPAND.DLL | 46 | 30 | 16 | 3 |
| WIN87EM.DLL | 39 | 0 | 39 | 0 |
| **all15** | **3,798** | **1,023 (27%)** | **2,775** | **69** |

Some C counts are lower than on 2026-11-23 (LZEXPAND 32 to 30, VER 24 to 23, WIN87EM 2 to 0).

### Hand-written or kept: the last full split, 2026-11-23

The newest breakdown of the assembly, and the only one that includes Setup's programs.

| Set | Functions | C | Hand asm | Kept as asm |
|---|---:|---:|---:|---:|
| all15 | 3,771 | 808 (21%) | 2,651 (70%) | 306, plus 6 with no C compiled |
| setup7 (built as all assembly) | 4,956 | 0 | 1,782 (36%) | 3,174 (102 with no C compiled) |
| all 22 | 8,727 | 808 (9%) | 4,433 (51%) | 3,486 (40%) |

- **Hand asm** is what `origin` classes as written in assembly. **Kept** is compiled C shipped as instructions.
- Of the 808 C functions, 138 had a real name.
- By module in all15, hand asm: KRNL386 639 of 679, GDI 702 of 883, USER 814 of 1,613. Setup's: SUWIN 130 of 779, SETUPX 299 of
  1,466, SYSDETMG 331 of 1,170, NETDI 1,000 of 1,476.

### Why functions were kept (all15, 2026-11-23)

The classes still exist; the counts are from before the December work. What each means and how it was solved is in
[the lessons](lessons.md#what-makes-a-function-unsafe-in-c).

| Reason | Functions |
|---|---:|
| no room in a fixed-size segment (USER 78, GDI 12, KRNL386 10) | 104 |
| its return register, or a result register the callers read (AX, DX, ES, flags) | 50 |
| the gate's verdict: its C differs beside the original | 43 |
| reads a variable the C never sets (a register live in at entry) | 43 |
| calls a function that leaves DS changed | 20 |
| reads ES as entered | 19 |
| passes the caller's CS | 9 |
| other (flags return, contract) | 17 |
| the OpenWatcom compile of the C fails (counted apart) | 6 |

A function with two causes is counted under the first one printed.

### The rest of the source tree, 2026-11-27

The other modules live in the separate Windows95 repository. [modules.tsv](modules.tsv) has one row per module folder. It is a
snapshot from before the commit of 2026-11-28, so the 14 folders replaced then still read "shell".

| State | Modules | Meaning |
|---|---:|---|
| `vxd-asm` | 222 | ring 0 driver as driver-kit macro assembly, plus byte-exact per-segment assembly |
| `curated` | 2 | lz32 and lzexpand: `RECOVERY.md`, names, headers, `owbuild.json` |
| `raw-compiles` | 130 | function bodies; every `.c` compiles with OpenWatcom as it stands |
| `raw-no-compile` | 488 | function bodies; at least one file does not compile |
| `shell` | 303 | only a `.c` of globals and cross-reference comments |
| `vendored-original` | 21 | `msdos/`: MS-DOS source rebased to 7.10, not a reconstruction. Its origin and licence are not stated here |
| `no-source` | 6 | comm/ras, drivers/_root, print/HPVRES, shell/MORICONS, vmm32/_root, vnet/_root |
| **all** | **1,172** | 1,126 map to a corpus binary |

- 620 modules hold 30,649 function bodies in C, about a fifth of the 149,203 functions the store knows in them.
- 535 folders are in `unsorted/`: their component was never decided.
- The remaining `build.mk` files use Microsoft C flags with paths into a folder that no longer exists.
- With OpenWatcom's headers and no module include path, 518 of 2,092 C files with bodies compile (25%). The first errors are mostly
  the decompiler's undeclared temporaries (1,030 files), undeclared types (320) and wrong return types (102). Replace these files with
  the current engine's output rather than patching them.
- Older pipeline's ledgers (2026-11-20 and earlier): of 922 authored modules 917 link, with 4,519 stubs across 879 modules and an image
  a median 46% of the retail file's size. `modules.tsv` totals 4,325 stubs, fewer because it is joined by module name.

<details>
<summary>The columns of modules.tsv</summary>

| Column | Meaning |
|---|---|
| `component`, `module` | the folder |
| `corpus`, `fmt` | the binaries the folder holds and their format (PE, NE, LE, MZ) |
| `origin_lang`, `tree_lang` | what the original was written in; what the tree holds (C, asm, vendored, none) |
| `state` | as above |
| `readability` | from `sub_<hex>` references per body: under 1 `named`, 1 to 4 `partly-named`, 4 and over `raw`; also `shell`, `ddk-macro-asm`, `original`, `none` |
| `files`, `c_files`, `asm_files`, `loc` | file counts and lines |
| `bodies`, `statements`, `sub_refs`, `gotos`, `comments` | counted from the C |
| `db_lines`, `asm_code_lines`, `asm_labels` | counted from the assembly |
| `store_functions`, `v_verified`, `v_weak`, `v_unverified`, `v_nocompile`, `v_other` | the function store's verdicts |
| `compile_ok`, `compile_total`, `first_error` | the OpenWatcom sweep |
| `authored_build`, `authored_size_pct`, `authored_stubs`, `export_parity`, `exports_missing`, `behav_tested`, `behav_equiv` | the older authored layer's ledgers |
| `buildall` | the older build-all ledger |
| `placement_conf`, `curated`, `boot_set`, `legacy_files` | placement confidence; `yes` for lz32 and lzexpand; `all15`, `setup7` or `built`; files of the old layout |

</details>

### How well the engine's C behaves (2026-11-20 and 21)

Verdicts on the engine's candidates in the function store (in the Windows95 repository), 1,149 modules, not on the tree's committed C.

> [!WARNING]
> An older verifier passed 41% of bodies it should have rejected (found 2026-10-12), so "verified" numbers from before that are void.

| Verdict | Functions |
|---|---:|
| verified | 83,773 (41%) |
| weak | 50,409 |
| unverified | 47,441 |
| does not compile | 7,779 |
| not judged or no source | 14,502 |
| **total** | **203,904** |

Verified of judged in boot modules: USER 505 of 2,317, GDI 293 of 1,657, KRNL386 154 of 1,166, SETUPX 1,018 of 2,932, SUWIN 638 of
1,558, SYSDETMG 372 of 2,340, LZEXPAND 54 of 92, VER 30 of 62. No PE module has been compared export by export with its original,
and no tree C outside the 22 modules has been run.

## Which modules stay assembly, and why

| What | Why it is assembly |
|---|---|
| The 222 drivers | written in assembly with the driver kit's macros: the right language |
| MS-DOS source (21 modules) | the source as vendored in the Windows95 repository |
| The real-mode boot chain (IO.SYS, COMMAND.COM and others) | annotated assembly in the Windows95 repository's `design/recon/` |
| GDI's flat-thunk segments (36 and 38) | 32-bit assembly written by the thunk compiler |
| Functions `origin` calls hand-written | a guess from instruction shapes, not a recovered fact |
| Other compiled functions kept as instructions | the C is not trusted yet. This is work, not a decision |

`origin` judges "hand-written" from shapes such as an argument in CX, `JCXZ`, `IN`, or a function reading a register it never sets.
Two cautions:

- **The hand-assembly count is probably high** for modules unlikely to be mostly assembly (USER, GDI).
- **The assembly of a 16-bit function is readable only as far as it goes:** no names beyond the function's own, and `db` runs where
  the assembler would not reproduce an encoding.

## The curated standard and the measured gap

`codebreaker source-score` pairs each function of the curated C with the source form's function (by name, by address, else by order
in the segment) and counts what differs. The only boot module with curated C is LZEXPAND (lz32 is 32-bit and has no source form). Of
its 31 functions 20 pair; the curated source is of a fuller build whose segments 10 and 11 differ from MINI.CAB's.

Last measured 2026-11-29 (sum 1,637, down from 3,745):

| Kind | Gap | Why |
|---|---:|---|
| names | 929 | the binary gives no names; many globals are `g_<offset>` and functions `sub_<seg>_<off>` |
| expressions | 364 | |
| comments | 168 | the decompiler writes none |
| constants | 115 | |
| types | 36 | |
| files | 21 | one file per function against the curated groups |
| control | 4 | loops and returns match |

Known gaps: far addresses of globals written as `MK_FP(codebreaker_ds(), 0x27c)`, DWORD fields kept as two words, globals not named by
role. The decompiler does not yet type a 16-bit export's parameters from the SDK prototype (the source form only renames them);
doing so changes the code of every boot module, so it needs the gate and `regress all15`.

## Open work, ranked

The finish line: every function of every rebuilt module back as source in its original language, none gated, no stand-ins, and
`regress all15`, `setup` and `install` passing.

1. **Make Setup's programs C by default.** `regress` still builds SUWIN, SETUPX, SYSDETMG and NETDI as assembly. Needed: a recorded
   two-run `install` with them from C (`--c`). Method for faults: [lessons](lessons.md#finding-a-bug-that-only-the-vm-shows).
2. **The kept functions of the 15 boot modules.** Each class fixed once moves many functions. No room in fixed segments was the
   largest (a packing change). A register live in at entry is one the decompiler core does not model. The mouse drivers' `DISABLE` and
   `POWEREVENTPROC` are blocked by a gate artefact (it answers a call through a data-segment pointer with `INQUIRE`); run
   `codebreaker teeth` before relaxing the gate.
3. **Check the hand-assembly classification** against compiler idioms and SDK samples.
4. **Names, types and structure of the boot set's C** (the gaps above).
5. **Put the authored form of the other modules in the tree.** Make the C self-contained (declare or remove temporaries, include the
   SDK header the imports imply, one `m.h` per module), decide the `unsorted` components, and keep one recipe form.
6. **Prove more modules:** the installed system's 16-bit files, then KERNEL32, USER32, GDI32, SHELL32 and the drivers the boot loads.
7. **Drivers:** names, and booting more than 13 of 222.
8. **The edges:** Setup's remaining original files; the no-source folders, code-less resource DLLs, fonts and data files that have no
   place in the tree; a `RECOVERY.md` per module.

## Drivers

A VxD is a ring 0 driver. Windows 95's are LE files in `WINDOWS\SYSTEM` and `IOSUBSYS`, plus `VMM32.VXD`, a "W3" or "W4" bundle
that holds many drivers.

- All 222 re-assemble to the original bytes from their kit-macro source (903 of 903 objects), per the audit of 2026-11-27; not re-run
  since.
- 13 of them (12 drivers and VMM) were rebuilt and booted to the desktop on 2026-10-28. The other 209 never booted rebuilt.
- Routines are named `sub_<object>_<offset>` unless a symbol file named them, labels are `loc_`, and 9% of the code lines are `db`.
  Naming them from the VMM and driver service tables is open work (18,243 `sub_` routines).

`codebreaker vxd` lists the tools (code in `subsystems/Source/src/vxd/`):

| Tool | What it does |
|---|---|
| `idiom` | writes a driver as source in the kit's macro form (`Declare_Virtual_Device`, `Begin_Control_Dispatch`, `VMMcall`) |
| `tree` | the same, one file per segment, built back object by object |
| `masm`, `link` | assemble or link a driver's source with the period tools and compare with the original |
| `from-source`, `owbuild` | a loadable driver from the source; `owbuild` uses OpenWatcom's assembler and linker only |
| `finalize` | adds what Windows' loader needs and linkers leave out: fix-ups grouped as Microsoft's LINK groups them, the real-mode entry, flags, the version resource |
| `disassembly`, `corpus`, `loadable-corpus` | the code as a reader sees it; a whole folder through `masm` or `from-source` |
| `boot` | puts rebuilt drivers into a copy of an installed Windows 95 disk and boots it |

A loadable driver can also be written straight from the disassembly: `build_le` and `build_w3`
(`subsystems/Source/src/vxd/le_writer.cpp`), through the LE writer in `drivers/Formats.Windows/src/le.cpp`.

Format facts (notes of September 2026, not checked again):

- Assemble 32-bit VxDs with `IS_32` defined, or headers skip their service tables.
- A VxD LE has exactly one export, the DDB.
- Module flags are `0x28000` for a static driver and `0x38000` for a dynamic one. This cannot be told from the DDB's flags; take it
  from the retail file.

### Booting rebuilt drivers: `vxd boot`

```powershell
codebreaker vxd boot --drivers vtd,vpicd --vmm32            # rebuilt with build_le and build_w3
codebreaker vxd boot --drivers vtd,vpicd --vmm32 --retail   # the originals: the baseline
codebreaker vxd boot --drivers vtd,vpicd --vmm32 --bisect   # on a failure, find the drivers that fail
codebreaker vxd boot                                        # the disk as it is, with the boot log on
```

Other options: `--disk IMAGE`, `--wait SECONDS` (default 300), `--tag NAME`.

- **The disk** is a raw image with Windows 95 installed, from `--disk` or the setting `win95_installed_hd`. It is only read; each run
  copies it and deletes the copy (a killed run's copy is swept a day later).
- A driver the corpus keeps in `WINDOWS\SYSTEM` goes to `WINDOWS\SYSTEM\VMM32\`, where Windows loads it in place of the bundled copy.
  With `--vmm32`, the corpus `VMM32.VXD` holds VMM alone, so the installed bundle's other drivers are put there too.
- `MSDOS.SYS` in the copy gets `BootLog=1` and `AutoScan=0`.
- QEMU runs with no window (`CB_MACHINE_WINDOW=1` shows one), at below-normal priority, one machine.
- **PASS:** the desktop on screen. **FAIL:** a blue screen, a screen that stays black or in text ("Windows protection error"), a
  timeout, or QEMU exiting.
- The report says, from `BOOTLOG.TXT`, whether each named driver loaded. The last screen and log are kept per tag in
  `vxdboot/shots/` in the state folder.
- The disk a full install leaves already holds FIX95CPU's drivers in `VMM32`. Without them a fast host stops at "While initializing
  device IOS: Windows protection error" (a timing loop), so a run never replaces them.
- **Blind spots:** `DRVSPACX` (no DriveSpace volume) and `VDHCP` (no network) never load on this machine; the run passes and says so.

### Results, 2026-10-28

The 12 drivers: drvspacx, dosmgr, ifsmgr, shell, vdhcp, vdmad, vfat, vmpoll, vpicd, vtd, vtdapi, vxdldr.

| Run | Verdict |
|---|---|
| the disk as it is | PASS |
| `--retail`: the originals (VMM32 and 31 bundle drivers as files) | PASS, desktop at about 100 s |
| all 13 rebuilt, plus the 31 originals | PASS, desktop at 40 to 50 s; 42 drivers loaded from `VMM32\` |
| a VPICD with its pages filled with `int3` (does a broken driver fail?) | FAIL ("built with an old beta version of Windows DDK") |

Each rebuilt driver reached `INITCOMPLETESUCCESS` except the two never loaded. `LoadFailed = vshare` and
`INITCOMPLETEFAILED = SDVXD` appear in every run, the untouched disk's too.

## Limits

- The rebuilt drivers have not been booted since 2026-10-28, and `IO.SYS` and `COMMAND.COM` are Microsoft's in every run.
- Going online and a real web page in Internet Explorer have not been tried with the rebuilt files.
- The other 1,150 modules in the tree (most not self-contained, mostly unnamed) are not rebuilt or run as part of anything.
- The hand-assembly classification is a heuristic.

The full record as of 3.0.0: [WIN95_AUDIT.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_AUDIT.md),
[WIN95_COMPLETION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_COMPLETION.md),
[WIN95_TRACK1.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_TRACK1.md).
