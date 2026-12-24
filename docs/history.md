[Documentation](README.md) / History

# History

How CodeBreaker got to where it is, as a dated story, and where the older records are kept. For what is true today, read the other
pages; for what changed in each release, read the [changelog](../CHANGELOG.md).

## At a glance

| Period | What happened |
|---|---|
| 2026-08-07 to 2026-09-11 | A Python workbench grew for five weeks (404 commits); the history was then restarted from a clean snapshot |
| 2026-10 | Other projects were merged or absorbed; the Ghidra application was removed on 2026-10-22 (its decompiler core stayed) |
| 2026-10-31 to 2026-11-18 | The program moved from Python to C++; the last Python left the program with 2.0.0 |
| 2026-11-13 to 2026-11-22 | The tree took its present layout (`src/`, `config/`, `build/`) and the `state/` folder was retired |
| 2026-12 | The docs were rewritten (12-02); the Xbox 360 runtime came back into the tree (12-04); XenonRecomp was retired for the p-code translator (12-06) |
| Releases | 1.0.0 (2026-11-14), 2.0.0 (2026-11-18; its tag and release page are dated 2026-11-24), 2.1.0 (2026-11-19) and 3.0.0 (2026-11-28; published 2026-11-29, rebuilt 2026-11-30); only 3.0.0's downloads remain |

**Jump to:** [Before the snapshot](#before-the-snapshot-2026-08-07-to-2026-09-11) ·
[Merged projects](#projects-that-were-merged-or-absorbed-2026-10) · [Python to C++](#from-python-to-c-2026-10-31-to-2026-11-18) ·
[The tree](#the-tree-the-data-and-the-state-folder-2026-11-13-to-2026-11-22) · [Releases](#releases) ·
[Lessons](#lessons-that-last) · [Older records](#older-records)

## Before the snapshot (2026-08-07 to 2026-09-11)

CodeBreaker began on 2026-08-07 as a Python "deterministic reverse-engineering workbench". In five weeks and 404 commits it grew
into a reconstruction toolkit.

- **About 58 engines in 13 waves:** 32-bit PE, 16-bit NE and VxD driver lanes.
- **A behavioural stack** that runs original and rebuilt code in the Unicorn emulator.
- **A cascade** that sorts each function by its origin.
- **An installable `codebreaker/` Python package** and a PyInstaller-built `CodeBreaker.exe`.

On 2026-09-11 the repository's history was started again from a clean snapshot. The old graph (from the retired history, kept in the v3.0.0 tag: 13 branches, one tag `v0.1.0`, 2,370
files changed, 333,528 lines added) was retired; one line per commit is kept in a text file.

The same day the bulk data (the corpus, the oracle ISO, the reference SDK and DDK trees, VMs and period toolchains) left the tool,
so the repository holds code and small data only. [What isn't in the repository](development/not-in-repo.md) lists what lives
outside today.

### The core premise

The core premise was set in this period. The goal is source that reads like authored code, builds with a maintainable toolchain and
behaves like the original, checked by running it. A byte-for-byte copy is easy and proves nothing.

The experiment of 2026-09-13 to 2026-09-21 took one Windows 95 pair (`lz32.dll` and its 16-bit codec `lzexpand.dll`) through the
pipeline, built OpenWatcom v2 from source, and showed 222 of 222 reconstructed VxD drivers assembling and linking with the
from-source `wasm` and `wlink`. Where that work went is in [Windows 95](windows95/README.md) and [drivers](windows95/vxd.md).

## Projects that were merged or absorbed (2026-10)

Histories merged with their commits kept:

| Date | Project | What it became |
|---|---|---|
| 2026-10-13 | CodeBreakerV2 | The rebuilt, layered tool (the decompiler, tests and tools). It became the main line; the older code stayed only where it was still being ported. |
| 2026-10-18 | J2CTool | The Java transpiler: [`src/java`](guides/java.md). |
| 2026-10-21 | NASM fork (MASM mode) | The base of x86asm, the built-in assembler. The separate NASM was removed ([compiler tools](design/compiler-tools.md)). |
| 2026-10-21 | XexTool-RE | The Xbox 360 XEX reader. |
| 2026-10-21 | RetroMCP-Java (an MCPHackers fork) | Retired on 2026-11-20: CodeBreaker prepares a Minecraft version itself, with the MIT licence files kept beside that code. |
| 2026-12-23 | CodeBreakerV2 (the second of the name) | CodeBreaker 4: the code of `src/` moved into layers and components since 2026-12-17 ([the move](MIGRATION.md)). Its tree replaced the old one. |
| 2026-10-21 | Microsoft C 4.0, 5.0 and 6.0a projects | The period compilers' work (Microsoft's disks and runtime sources were left out). |

On 2026-10-22 and 2026-10-23 the 29 folders of an older `Projects/` workspace were absorbed. The aim was to keep each project's
lessons and the tools it really built, not to copy the applications. Almost all of it was Xbox 360 work.

- **XboxTranspiler, a sibling toolkit from the same lineage.** Format readers went to `src/formats/xbox`, the PowerPC pieces to the
  PowerPC lane.
  - Its crypto code is kept as written, with its BSD-3 licence, in `src/formats/xbox/crypto`.
  - Its matching-decompilation engine was dropped.
  - The rest was absorbed in full on 2026-10-23 and the project moved beside the repository.
- **Recompiled titles and their shared runtime.** They became the [Xbox 360 recompile lane](xbox360/README.md). The older ports were
  deleted once the recompile replaced them. On 2026-11-30 the runtime was separated from CodeBreaker and left the 3.0.0 download.
  On 2026-12-04 a new runtime came back into the tree (`src/xbox360/runtime`). XenonRecomp was retired on 2026-12-06; the p-code
  translator is the only recompiler. Its output matches XenonRecomp's function for function on the Dashboard's modules, but no
  game or the Dashboard has been run from it yet. Games that ran (2026-11-18) used XenonRecomp. Details:
  [runtime](xbox360/runtime.md) and [games](xbox360/games.md).
- **XNA game (Arcadecraft).** It became the `xna` lane (`src/xna`).
- **xam, a clean-room decompile of a system file.** Its inference passes became `ppc-calls`. The decompiled corpus stays outside as
  a reference target.
- **XDK toolchain studies** (compiler, linker, packaging, audio, shader, disc). Kept as converted projects outside the repository.
- **Security toolkit, forward compiler, research OS.** Not reconstruction. Moved beside the repository; only the crypto was absorbed.
- **Third-party code** (Ghidra, IDA plugins, an XUI tool, the rexglue SDK). Never absorbed.
  - The Ghidra application was removed on 2026-10-22. CodeBreaker still builds Ghidra's decompiler core, vendored as source and
    changed by CodeBreaker ([the fork](design/decompiler-fork.md)).
  - The rexglue parts were removed on 2026-11-30.

A mistake from this period is worth remembering. On 2026-10-23 a folder was deleted as "replaced". Another repository reached it
through a junction (a folder link), and that repository had no remote. The same day the folder came back from a Recycle Bin archive
and was merged into the other repository. Check what links to a folder before deleting it.

## From Python to C++ (2026-10-31 to 2026-11-18)

At the 2026-11-13 plan the program was 552 Python files and about 169,000 lines under `codebreaker/`, with 144 test files. It moved
to C++ in four steps.

1. **Translate (2026-10-31 to 2026-11-10).** A porting engine written in C++ turned Python modules into typed C++ over a layer that
   imitated Python (`py::str`, `py::list` ...). It used whole-package type inference that proves integer ranges.
   - A module counted as ported when real inputs gave the same output on both sides.
   - On 2026-11-10, 65 ports were timed: 43 faster, 8 about the same and 14 slower than Python, median about 1.5 times faster
     (single numbers are rough, +-20 to 40%).
   - The slower ones were treated as bugs and fixed in the runtime (the allocator, the regular-expression engine). See
     [speed](development/speed.md).
2. **Rewrite as idiomatic C++ (from 2026-11-11).** The ports were an imitation of Python.
   - Decided 2026-11-11: write the C++ as if the Python had never existed, keep the algorithms, drop the imitation layer.
   - Correctness is judged by what CodeBreaker does (the decompile, build and judge results, the files it writes), not by Python's
     incidental output.
   - 547 commits are dated that day.
3. **Retire the Python (2026-11-13 and 2026-11-14), in nine batches.** A module was deleted only when all of these held:
   - its C++ was committed and its tests passed as C++;
   - the judge results agreed with the Python's;
   - every caller ran through `codebreaker.exe`;
   - the all-15 Windows 95 boot still passed.

   Every Python test case was mapped to a native test or marked not needed. The first batch removed 49 modules (18,639 lines); the
   last removed 144 modules (40,115 lines) and left the five-file terminal interface. The translated Python runtime (`pyengine`) was
   deleted on 2026-11-14, and 1.0.0 was released the same day.
4. **The last Python (2026-11-18).** 2.0.0 replaced the terminal interface with the Windows app, so no Python was left in the
   program. Python now appears only in:
   - helper scripts (`tools/sdk`, `tools/x86asm-generators`, generators of test files);
   - programs the translator reads as test input;
   - two SDK samples: one that calls CodeBreaker from Python, and one Python file for the translator to translate;
   - the Windows 95 `premise-proof` folder.

The last full Python is in git history. The first deletion commit is `git log --diff-filter=D -- codebreaker/port/pre_ansi.py`; its
parent still has everything.

### The Python front end

The translator still reads Python (`src/translate/frontends/python`) and, with the C++17 back end, writes it as C++17. It was built
for this port, and the rules came from it.

- **Types come from inference over the whole package.** Only 499 of 7,438 functions had annotations. The front end runs each
  function on types instead of values, until no fact changes.
  - Parameter types come from every call site.
  - A dict used only with constant keys becomes a struct.
  - Every integer carries an interval, because C++'s `int64_t` must be shown to hold what Python's `int` would.
- **Refuse rather than guess.** A function either becomes C++ that reads as if written by hand, or it stays Python with a named
  reason (untyped, conflict, int-range, dynamic, stdlib, extern, syntax, unresolved, calls-refused: `lower.hpp` has the list).
  Never "any" and never a variant.
- **Python's model is kept where a program would notice it.** Lists, dicts and objects are references; text is code points; integer
  division and modulo take the divisor's sign. The runtime header `py.hpp` carries these rules.

The full description, as of 3.0.0: [PYTHON_FRONTEND.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/PYTHON_FRONTEND.md).

## The tree, the data and the state folder (2026-11-13 to 2026-11-22)

- **2026-11-13:** the 190 data files (tables, API maps, toolchain profiles, runtimes) moved out of `codebreaker/` into `data/`, so the
  Python could be deleted without breaking what the C++ reads.
- **2026-11-14:** tests moved to one place, test material was left out of source archives and the package, and the experiments moved
  into `docs/history`.
- **2026-11-20:** `data/` became `config/`, `native/cb` became `src/`, the build goes to `build/` in the checkout, and local test inputs
  live in `test-inputs/`. The `state/` folder was retired: the knowledge it held is text in `config/knowledge`, and the index is made
  again in `build/`.

### `migrate-state` (2026-11-12 to 2026-11-22)

One command carried the Python program's judged results and knowledge base into the native stores.

- It filed an old verdict under the new key only when the verifier settings agreed on everything both sides recorded.
- It never guessed by position or date, never deleted an old file and could run twice.
- It was removed on 2026-11-22: no release had written the data it carried.

## Releases

Releases are listed in the [changelog](../CHANGELOG.md). Tags exist for 1.0.0, 2.0.0 and 3.0.0.

| Version | Date | In short |
|---|---|---|
| 1.0.0 | 2026-11-14 | The first release: one native C++20 program, 75 commands. 16- and 32-bit Windows, drivers, DOS, Xbox 360, XNA, Java and the 8-bit and 16-bit consoles. |
| 2.0.0 | 2026-11-18 | The Windows 11 app and the conversion pipeline behind it. No Python at all. Many console lanes (PlayStation, Nintendo 64, Switch and more). |
| 2.1.0 | 2026-11-19 | Nine verbs (`convert`, `inspect`, `extract`, `build`, `check`, `compare`, `corpus`, `lookup`, `xbox`) in place of 78 commands; the older names still work. |
| 3.0.0 | 2026-11-28 | A major release: commands write different output, x86asm is built in, and several older engines are gone. |

What 3.0.0's different output is:

- 16-bit C in the period's spellings.
- A 32-bit program's classes as their own files.
- C# from one writer.
- One file pair per Java class.
- Console programs from one writer.

3.0.0 was refreshed twice:

- **2026-11-29:** the history was rewritten to remove a product key and AI attribution lines from old commits, so every commit id
  changed, and old clones need a fresh clone.
- **2026-11-30:** the earlier downloads were withdrawn because they held a private signing key. The Xbox 360 devkit key left
  CodeBreaker, and the Xbox 360 runtime left the download.

The only downloads are 3.0.0's. Because ids changed, the commit ids named in the older records do not match today's history.

## Lessons that last

- **Measure the judge before trusting it.** The first verifier later turned out to pass broken functions, and its numbers were
  dropped. The `teeth` check breaks functions the judge passed and counts the breaks it catches.
  - Measured 2026-10-27 on 13 modules, a verified verdict caught 800 of 1,005 breaks (80%).
  - Later work on the judge changed these numbers; they are a dated record.
- **Prove a deletion, do not assume it.** The five conditions of the Python retirement (code committed, its tests pass, results
  agree, callers moved, the boot still passes) and checks by hand caught a wrong estimate of what was deletable twice (batch 2).
- **Keep data out of code.** Moving the data files first made the later deletions safe.
- **When carrying old state, compare; never guess.** And delete a one-time tool when no release still needs it.
- **A slower port is a bug.** Speed is a requirement. The slow ports were fixed in the runtime, not excused.
- **Take lessons and tools, not whole applications.** Third-party code stays out. Decided 2026-10-23: what something better has
  replaced is deleted.
- **Check links before deleting a folder** (the 2026-10-23 incident above).
- **Keep secrets out of history.** A key in an old commit cost a rewrite of every id and a withdrawn download.

## Older records

Two folders below moved, as their entries say, and the rest were removed from the current tree. Everything is still in the `v3.0.0`
tag, so nothing was lost. The numbers in them are dated and the paths are the ones of their day (`native/cb` is `src`, `data` is
`config`, `codebreaker/` is gone).

- **[PRE_SNAPSHOT_HISTORY.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/PRE_SNAPSHOT_HISTORY.md) and
  [PRE_SNAPSHOT_COMMITLOG.txt](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/PRE_SNAPSHOT_COMMITLOG.txt).**
  The retired history of 2026-08-07 to 2026-09-11: its scale, its 13 branches, and one line for each of its 404 commits.
- **[PROJECTS_ABSORPTION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/PROJECTS_ABSORPTION.md).** The plan
  and the folder-by-folder audit for absorbing `Projects/` (2026-10-22 and 2026-10-23).
- **[PYTHON_RETIREMENT.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/PYTHON_RETIREMENT.md).** The plan of
  2026-11-13: what depended on the Python, the order of deletion, the gate that replaced the Python suites.
- **[python-port/](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/history/python-port).** The batch records: which
  module was reached by what and deleted when, the maps from each Python test to its native test, and the scripts that computed them.
- **[PYTHON_FRONTEND.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/PYTHON_FRONTEND.md).** How the Python
  front end finds types and what it refuses (summarised above).
- **[TYPED_CPP_SPEED.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/TYPED_CPP_SPEED.md).** The running
  record of Python against C++ timings during the port.
- **[STATE_MIGRATION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/STATE_MIGRATION.md).** `migrate-state`:
  what was carried, what was left and why, and the proof on a copy of the real state. The command is gone.
- **[STATUS.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/STATUS.md).** A verification snapshot of
  2026-10-24 to 2026-10-30 (a sample of every platform, a wider 32-bit sample, the milestone regression). Superseded by
  [tested software](guides/tested-software.md).
- **[premise-proof/](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/history/premise-proof).** The experiment of
  2026-09: building OpenWatcom from source, the Win16 smoke test, the `lz32`/`lzexpand` pair and the wasm VxD port. Its code and
  notes are kept, unchanged, in
  [windows95/premise-proof](https://github.com/mrtitanic777/CodeBreaker/tree/master/docs/windows95/premise-proof).
- **[x86asm-generators/](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/history/x86asm-generators).** The scripts that
  made x86asm's tables once. Removed from the tree on 2026-12-08; the generated files point at this tag.
- **[Java platform notes](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/java).** The 13 dated notes on the Xbox 360
  platform layer for converted Java games, and the older Java README. Condensed in
  [Java games on Xbox 360](xbox360/java-ports.md).
