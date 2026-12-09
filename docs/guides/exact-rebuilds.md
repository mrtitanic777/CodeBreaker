[Documentation](../README.md) / Guides

# Exact rebuilds

`codebreaker exact` rebuilds a compiled program byte for byte from its source. The source is reconstructed, and the compiler and
linker of the program's own time, run on it, make the original file again. Functions it cannot prove stay stand-ins (the original's
bytes), so a file can be identical and only partly source.

It is for one kind of work: DOS, XENIX and ISIS programs of the 1980s that were built by a compiler and linker that are now
hard to get and impossible to guess. It is not part of `convert`. Besides `codebreaker exact`, the `check` verb reaches it with
`codebreaker check --exact`.

## At a glance

| Question | Answer |
|---|---|
| What does it do? | Rebuilds a compiled program byte for byte from reconstructed source, using the compiler and linker of its own time |
| For which programs? | DOS, XENIX and ISIS programs of the 1980s; it is not part of `convert` |
| What if a function cannot be proven? | It stays a **stand-in**: the original's bytes in an object of their own, so the program still relinks |
| How far has it gone? | 23 programs relinked, 15 of them file-identical (measured 2026-10-16, not since). Identical files can contain stand-ins, so this is not a share of recovered source. The numbers need period kits and a research folder that are not in the repository |
| Biggest limit | The figures are from October 2026; the `names` and `readable` stages are the least complete |

## Why it exists

Fourteen programs were rebuilt this way by hand-written scripts, one set per project (Microsoft C 1.0x, 2.03, 3.00 and its six
programs, MASM 1.00 to 5.10, LINK 1.02 to 2.44, LIB 1.02 to 2.40). The same ideas were written two to six times. `exact` is
those ideas once, with what differs between toolchains moved into data (the toolchain profiles).

One rule runs through all of it: a stage never writes what it cannot prove. Everything it emits is compiled or linked by the
period tool and compared with the original's bytes. What it cannot settle stays a **stand-in**, the original's own bytes in an
object of their own. The program therefore always relinks, and the report says how much of it is source.

## Using it

```powershell
codebreaker exact --toolchains                          # the toolchain profiles there are
codebreaker exact PROJECT ledger                        # run one stage on a project folder
codebreaker exact --compile msc300:release FILE.c       # one file compiled, its functions listed
```

`PROJECT` is a folder with a `project.json`. The period compilers are not in the repository (see
[what isn't included](../development/not-in-repo.md)); each profile finds its tool's files through the `kits` entry of the
settings.

These are the profiles in this build:

| Profile | Tool | Proven on (as of 2026-10-16) |
|---|---|---|
| `msc300`, `msc30016`, `msc400` | Microsoft C 3.00, 3.00.16, 4.00 | MS C 3.00's six programs; MASM 4.00 319 of 331 functions |
| `msc500` | Microsoft C 5.0 | MASM 5.10: all 374 of its C files |
| `msc103`, `msc104`, `msc203` | Microsoft C 1.03, 1.04, 2.03 (Lattice lineage) | the compilers MC1, MC2, LC1, LC2: 970 of 970 |
| `xenixc` | the XENIX C compiler for the 8086 | LINK 2.40, 2.44 and LIB 2.20, 2.40: 543 of 543 |
| `plm86`, `asm86` | Intel PL/M-86 and ASM86 (ISIS-II) | LINK 1.02 to 2.01 and LIB 1.02: every procedure and assembler module |
| `masm100`, `masm510` | Macro Assembler 1.00 and 5.10 | the XENIX programs' assembler modules; MASM 5.10's own 24 of 24 |
| `mspascal` | Microsoft Pascal 1.10 pre-release to 3.11 | M.EXE 344 of 344, M86, MASM 1.10 and 3.00, C86, CREF 1.00 |

"Proven on" means functions that came out identical through the engine, with no hand edits, and agree with the hand-made answers.
For `mspascal` it agrees and is stricter: it found six procedures that the hand check had passed with a wrong constant.

## A project folder

| File | What it is |
|---|---|
| `project.json` | the original file (`image`), the toolchain profile and variant, default switches, where the data segment and the code segments are |
| `src/SYMBOLS` | the names of the program's places: `name`, `C`, `D` or `S` (code, data, segment) and an address; learnt from identical functions |
| `src/fADDR.c` | one function each, named by its address |
| `src/LEDGER` | per function: identical, differs, or stand-in |
| `src/MODULES`, `src/CRTLIB`, `src/BSS` | written by the stages: source files in link order, the library modules in image order, the variables with no value |

## The stages

The stages run in this order, and each is checked by the bytes.

1. **`carve`:** finds where each function starts and ends, from the profile's prologues, call targets and the control-flow graph.
2. **`library`:** finds library modules in the image by comparing relocation-masked bytes with the kit's `.LIB` files (the version
   may differ between releases). What does not match becomes a stand-in with the public names the references give it.
3. **`names`:** seeds `SYMBOLS` from the library and learns more from identical functions.
   - It ports source from sibling programs and earlier versions, and fits frame names to the profile's hash.
   - `seed` is a stage of its own: `seed --from` gives paired functions the sibling's source.
4. **`draft`:** writes a first draft of each function with the compiler's inverse model (`invert/early_c`).
   - It then searches meaning-preserving rewrites that the bytes decide: loop forms, case-group order, declaration order, statement
     grouping.
   - A stand-in when nothing fits.
5. **`repair`:** mends uniformly shifted immediates in the source, kept when the compiler proves them.
6. **`modules`:** groups functions into source files, using what-strings, the data each function touches and link order.
7. **`data`:** writes each file's initialized data from the image, placed by the profile's rules and typed by how the functions use
   it. Checked by compiling the file whole.
8. **`bss`:** pins the variables that have no value at their places, library holes and stdio buffers.
9. **`link`:** runs the period linker (under the emulator) and compares the whole file.
   - When it differs, it diagnoses the first divergence (code shift, data shift, BSS, header, relocation order, padding), so that it
     names the stage to fix.
10. **`readable`:** makes declarations agree and replaces address names with the names in `SYMBOLS`, ledger-proven.
11. **`ledger`, `identify`, `bench`:** the ledger of one-function sources against the program; the toolchain and switches that make
    the sources the program's; timing.

`codebreaker exact` with no arguments prints its usage, which lists only eight of these stages.

## What a toolchain profile holds

A profile (`config/exact/toolchains/*.json`) is the knowledge of one compiler, assembler or linker version, kept as data, with named
hooks where code is needed. It holds:

- **How to run it:** the kit's files, the emulator, the command lines, switch sets, patches by name.
- **How its functions look:** prologues, stack-check call, register variables, the local-frame name hash.
- **How it lays out data:** where literals go, variable order, alignment.
- **Its calling convention and symbol decoration.**
- **For linkers:** the library take order, the communal-placement hash, relocation table order, header quirks and padding rules.

The programs run in-process: a DOS executive, and emulators for XENIX-86 and ISIS-II.

## How it is proven

Each stage was built and validated on programs that had already been rebuilt by hand, whose answers were known. The engine, run
on the original file, must reproduce what the hand work found. Dated 2026-10-16, with no project-specific code:

- **library**: the hand-made library lists of MS C 3.00's six programs and of MASM 5.10.
- **carve**: all 1,078 hand-found function starts of the six C 3.00 programs.
- **link**: 23 programs relinked as by hand, 15 of them file-identical (MS C 3.00's six, MASM 5.10 packed, the four XENIX C
  programs, LINK 1.02, 1.10 and 2.00, MC1 and MC2 1.04) and 8 identical but for documented linker leftovers.
- **data**: blind drafts, 48 of 58 modules data-identical.
- **draft**: functions from no source, kept only when the compiler proves them: 29 of 127 for one program, 21 of 74 for another.
- **names --from**: blind on MS C 1.0x and 2.03, 455 functions named, all right.
- **A program never worked on:** LIB 3.00 (the MASM 3.0 diskette), from a one-line `project.json`: 43 of 113 functions identical,
  and the toolchain found to be MS C 3.00 with `-Gs`.

## Limits

- The figures above were measured in October 2026 and have not been measured again for this page.
- The tests that open the real projects need the research folder `Microsoft-Assemblers-Compilers/research` beside the checkout
  (or `CB_RESEARCH`), and the period kits. Without them they pass without running and say so.
- Still open: switch statements, structs, and long and floating arithmetic in the inverse model; rotated loops with `&&` tests and
  struct arrays; the `names` and `readable` stages are the least complete.
- The next step is to point the engine at programs nobody has rebuilt.
