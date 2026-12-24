[Documentation](../README.md) / Guides

# Exact rebuilds

`codebreaker exact` rebuilds a compiled program **byte for byte** from reconstructed source, using the compiler and linker of its own time.
It is for DOS, XENIX and ISIS programs of the 1980s built by tools that are hard to get and impossible to guess. It is not part of `convert`;
`codebreaker check --exact` also reaches it.

Nothing is written that cannot be proved: everything is compiled or linked by the period tool and compared with the original's bytes. What
cannot be settled stays a **stand-in**, the original bytes in an object of their own, so the program always relinks and the report says how
much is source. A file can therefore be identical and only partly source.

## Using it

```powershell
codebreaker exact --toolchains                          # the toolchain profiles
codebreaker exact PROJECT ledger                        # run one stage on a project folder
codebreaker exact --compile msc300:release FILE.c       # compile one file, list its functions
```

`PROJECT` is a folder with a `project.json`. The period compilers are not in the repository
([what isn't included](../development/not-in-repo.md)); each profile finds its files through the `kits` setting.

| Profile | Tool | Proven on (as of 2026-10-16) |
|---|---|---|
| `msc300`, `msc30016`, `msc400` | Microsoft C 3.00, 3.00.16, 4.00 | MS C 3.00's six programs; MASM 4.00 319 of 331 functions |
| `msc500` | Microsoft C 5.0 | MASM 5.10: all 374 C files |
| `msc103`, `msc104`, `msc203` | Microsoft C 1.03, 1.04, 2.03 (Lattice) | the compilers MC1, MC2, LC1, LC2: 970 of 970 |
| `xenixc` | XENIX C for the 8086 | LINK 2.40, 2.44 and LIB 2.20, 2.40: 543 of 543 |
| `plm86`, `asm86` | Intel PL/M-86, ASM86 (ISIS-II) | LINK 1.02 to 2.01 and LIB 1.02: every procedure and assembler module |
| `masm100`, `masm510` | Macro Assembler 1.00, 5.10 | the XENIX programs' assembler modules; MASM 5.10's 24 of 24 |
| `mspascal` | Microsoft Pascal 1.10 pre-release to 3.11 | M.EXE 344 of 344, M86, MASM 1.10 and 3.00, C86, CREF 1.00 (stricter than the hand check: it found six procedures passed with a wrong constant) |

"Proven on" means identical functions through the engine with no hand edits.

## A project folder

| File | What it is |
|---|---|
| `project.json` | the original (`image`), toolchain profile and variant, default switches, data and code segments |
| `src/SYMBOLS` | names of places (`name`, `C` code, `D` data or `S` segment, address), learnt from identical functions |
| `src/fADDR.c` | one function each, named by address |
| `src/LEDGER` | per function: identical, differs or stand-in |
| `src/MODULES`, `src/CRTLIB`, `src/BSS` | written by stages: source files in link order, library modules in image order, variables with no value |

## The stages

Run roughly in this order; each is checked by the bytes.

1. **`carve`:** function starts and ends, from prologues, call targets and the control-flow graph.
2. **`library`:** finds the kit's `.LIB` modules in the image by relocation-masked comparison (versions may differ); the rest becomes
   stand-ins with the public names the references give.
3. **`names`:** seeds `SYMBOLS` from the library and learns from identical functions, ports source from sibling programs and earlier
   versions, fits frame names to the profile's hash. `seed --from` gives paired functions a sibling's source.
4. **`draft`:** a first draft per function by the compiler's inverse model, then meaning-preserving rewrites the bytes decide (loop forms,
   case order, declaration order, statement grouping); a stand-in if nothing fits.
5. **`repair`:** mends uniformly shifted immediates, kept when the compiler proves them.
6. **`modules`:** groups functions into source files by what-strings, data touched and link order.
7. **`data`:** writes each file's initialised data, placed by the profile's rules and typed by use, checked by compiling the whole file.
8. **`bss`:** pins variables with no value, library holes and stdio buffers.
9. **`link`:** runs the period linker under the emulator and compares the whole file, diagnosing the first difference (code, data, BSS,
   header, relocation order, padding) so the stage to fix is named.
10. **`readable`:** makes declarations agree and replaces address names with `SYMBOLS`' names, ledger-proven.
11. **`ledger`, `identify`, `bench`:** the one-function sources against the program; the toolchain and switches that fit; timing.

The usage text (`codebreaker exact` with no arguments) lists only eight of these.

## What a toolchain profile holds

`config/exact/toolchains/*.json`, one per compiler, assembler or linker version, data with named hooks where code is needed: how to run it
(kit files, emulator, command lines, switch sets, patches); how its functions look (prologues, stack check, register variables, frame-name
hash); how it lays out data; its calling convention and symbol decoration; and for linkers the library take order, communal placement hash,
relocation order, header quirks and padding. The programs run in-process (a DOS executive, XENIX-86 and ISIS-II emulators).

## How it is proven

Each stage was validated on programs already rebuilt by hand (2026-10-16, no project-specific code):

- **library:** the hand-made library lists of MS C 3.00's six programs and MASM 5.10.
- **carve:** all 1,078 hand-found function starts of the six C 3.00 programs.
- **link:** 23 programs relinked as by hand, 15 file-identical (MS C 3.00's six, MASM 5.10 packed, the four XENIX C programs, LINK 1.02, 1.10
  and 2.00, MC1 and MC2 1.04) and 8 identical but for documented linker leftovers.
- **data:** blind drafts, 48 of 58 modules data-identical.
- **draft:** from no source, 29 of 127 functions for one program, 21 of 74 for another.
- **names --from:** blind on MS C 1.0x and 2.03, 455 functions named, all right.
- **A program never worked on** (LIB 3.00), from a one-line `project.json`: 43 of 113 functions identical; the toolchain found to be MS C
  3.00 with `-Gs`.

## Limits

- The figures are from October 2026 and have not been measured again.
- Tests that open the real projects need the research folder `Microsoft-Assemblers-Compilers/research` beside the checkout (or
  `CB_RESEARCH`) and the period kits; without them they are skipped.
- Still open: switches, structs, long and floating arithmetic in the inverse model; rotated loops with `&&` tests; struct arrays. `names` and
  `readable` are the least complete. Next: point the engine at programs nobody has rebuilt.
