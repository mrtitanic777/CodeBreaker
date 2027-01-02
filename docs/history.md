[Documentation](README.md) / History

# History

How CodeBreaker got to its present shape, the lessons that still apply, and where older records are kept. For what is true today read
the other pages; for each release's changes read the [changelog](../CHANGELOG.md).

## Releases

| Version | Date | In short |
|---|---|---|
| 1.0.0 | 2026-11-14 | One native C++20 program, 75 commands: 16- and 32-bit Windows, drivers, DOS, Xbox 360, XNA, Java, 8- and 16-bit consoles |
| 2.0.0 | 2026-11-18 | The Windows 11 app and conversion pipeline; no Python in the program; more console lanes |
| 2.1.0 | 2026-11-19 | Nine verbs in place of 78 commands (old names still work) |
| 3.0.0 | 2026-11-28 | Different output (16-bit C in period spellings, classes as files, one C# writer, one file pair per Java class), built-in x86asm |
| 3.1.0 | 2026-12-10 | `capture` for self-decrypting programs, Xbox 360 NAND tool, Windows 1.01 rebuilt |
| 4.0.0 | 2026-12-23 | Rebuilt as layers and components; CodeBreaker's own solver instead of Z3; runs on Windows XP |
| 4.0.1 | 2026-12-26 | One kernel that does the work (`Core.dll`); starts in a third of the time; crash and Windows XP fixes |
| 4.0.2 | 2026-12-30 | One Windows download for XP to 11, without the source code; a Linux download; Xbox 360 games are compiled as they are converted; works with 256 MB of memory; a Swift compiler; a log of every run |
| 4.0.3 | 2026-12-31 | The download's 1,700 loose files are built into the program; many fixes in 16- and 32-bit C; names in the C of 32-bit programs; Xbox 360 games are built much faster and have a settings panel |
| 4.1.0 | 2027-01-01 | One file to download instead of a folder, for Windows and for Linux; what is converted goes onto the desktop; Rust comes back as Rust; many fixes in 16- and 32-bit C and in Windows 95 drivers |

3.0.0 was refreshed: on 2026-11-29 the history was rewritten to remove a product key and attribution lines (every commit id changed,
so ids in older records do not match), and on 2026-11-30 earlier downloads were withdrawn because they held a private signing key.

## Before C++ (2026-08-07 to 2026-10)

CodeBreaker began on 2026-08-07 as a Python reverse-engineering workbench and in five weeks (404 commits) grew 32-bit PE, 16-bit NE
and VxD lanes, a behavioural check in the Unicorn emulator, and a sorting of functions by origin. On 2026-09-11 the history was
restarted from a clean snapshot, and the bulk data (corpus, ISO, SDK and DDK trees, VMs, period toolchains) left the repository
([not in the repository](development/not-in-repo.md)).

The **core premise** was set here: source that reads like authored code, builds with a maintainable toolchain and behaves like the
original, checked by running it. A byte-for-byte copy is easy and proves nothing. The first proof (2026-09) rebuilt Windows 95's
`lz32.dll` and `lzexpand.dll`, built OpenWatcom v2 from source, and assembled and linked 222 of 222 reconstructed VxD drivers with
it ([Windows 95](windows95/README.md)).

## Projects merged or absorbed (2026-10)

CodeBreakerV2 (the first of that name, a layered rebuild) became the main line; J2CTool became the Java transpiler; a NASM fork with
a MASM mode became x86asm; XexTool-RE became the Xbox 360 XEX reader; RetroMCP-Java was retired on 2026-11-20 once CodeBreaker could
prepare a Minecraft version itself (its MIT licence files stay beside that code); the Microsoft C 4.0, 5.0 and 6.0a projects brought
the period compilers' work (not Microsoft's disks or runtime sources).

On 2026-10-22 and 23 the 29 folders of an older `Projects/` workspace were absorbed, taking lessons and built tools, not applications.
From XboxTranspiler came format readers and crypto (kept as written with its BSD-3 licence); recompiled titles became the
[Xbox 360 lane](xbox360/README.md); an XNA game became the XNA lane; a clean-room decompile of `xam` became the `ppc-calls` passes.
Third-party code (IDA plugins, an XUI tool, the rexglue SDK) was never absorbed. The Ghidra application was removed on 2026-10-22;
its decompiler core stays, vendored and changed ([the fork](design/decompiler-fork.md)). XenonRecomp was retired on 2026-12-06 for the
p-code translator; no title has been run since that retirement ([games](xbox360/games.md)).

A folder deleted as "replaced" on 2026-10-23 was reached by another repository through a junction, with no remote; it was restored
from the Recycle Bin. **Check what links to a folder before deleting it.**

## From Python to C++ (2026-10-31 to 2026-11-18)

The program was 552 Python files, about 169,000 lines. It moved to C++ in four steps:

1. **Translate.** A porting engine written in C++ turned Python modules into C++ over a layer imitating Python. A module counted as
   ported when real inputs gave the same output. Ports slower than Python were treated as bugs and fixed in the runtime.
2. **Rewrite as idiomatic C++** (from 2026-11-11): keep the algorithms, drop the imitation; correctness is what CodeBreaker does
   (decompile, build and judge results, files written).
3. **Delete the Python** (2026-11-13/14) in nine batches, each module only when its C++ tests passed, judge results agreed, every
   caller ran through `codebreaker.exe` and the Windows 95 all-15 boot still passed.
4. **The window** (2.0.0) replaced the terminal interface, the last Python in the program. Python remains only in helper scripts,
   translator test inputs and two SDK samples.

The last full Python is in git history (`git log --diff-filter=D -- codebreaker/port/pre_ansi.py` finds the first deletion).

### The Python front end

The translator still reads Python (`subsystems/Language.Python`) and writes C++17 from it. It was built for this port:

- **Types come from inference over the whole package** (most functions had no annotations): parameter types from every call site, a
  dict used only with constant keys becomes a struct, and every integer carries an interval, so C++'s `int64_t` must be shown to
  hold what Python's `int` would.
- **Refuse rather than guess.** A function becomes C++ that reads as hand-written, or stays Python with a named reason
  (`lower.hpp` lists them). Never "any", never a variant.
- **Python's model is kept where a program would notice:** lists, dicts and objects are references, text is code points, integer
  division and modulo take the divisor's sign (`config/translate/runtime/cpp17/py.hpp`).

## From `src/` to components (2026-12-17 to 2026-12-24)

Up to 3.1.0 the code was one `src/` folder of about two million lines. It was moved, not rewritten:

- **2026-12-17:** `src/` as of commit be0b3fbcf became the components' code.
- **2026-12-17 and 18:** every folder became components with `include/`, `src/` and `tests/`; formats were split by family, the
  decompiler by processor family, translation into L2 and the languages. Drivers became DLLs.
- **2026-12-22:** every component came under [the rules](../RULES.md), as linked libraries or binaries; there is one program.
- **2026-12-23:** the rebuild (made in a repository also called CodeBreakerV2) was joined back into CodeBreaker, with lowercase
  top folders and the build in `cmake/`.

Today's build is `Build.cmd`. [`cmake/Map.json`](../cmake/Map.json) says which old folder went to which component. So an old path in
a commit or comment is found through it: `src/decompile/origin.cpp` is `subsystems/Decompiler/src/origin.cpp`, because `decompile` is
`subsystems/Decompiler`. The components are listed in [INDEX.md](../INDEX.md); how they fit is in
[architecture](design/architecture.md).

An earlier tidy (2026-11-13 to 22) moved data tables out of the Python package into what is now `config/`, put the build in `build/`,
and retired the `state/` folder in the checkout (its knowledge is text in `config/knowledge`).

## Lessons that last

- **Measure the judge before trusting it.** The first verifier passed broken functions and its numbers were dropped. `teeth` breaks
  passed functions and counts the catches: on 13 modules on 2026-10-27 a verified verdict caught 800 of 1,005 (80%); later judge
  changes moved this.
- **Prove a deletion, do not assume it.** The conditions for deleting Python caught a wrong estimate twice.
- **Keep data out of code.** Moving the data first made later deletions safe.
- **When carrying old state, compare; never guess.** Delete a one-time migration tool when no release needs it.
- **A slower port is a bug.**
- **Take lessons and tools, not whole applications.** What something better replaced is deleted.
- **Keep secrets out of history.** One key cost a rewrite of every commit id and withdrawn downloads.

## Older records

Removed from the tree; readable at these tags. Paths and numbers are of their day.

- At [v3.0.0, docs/history](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/history): the history before the snapshot
  (13 branches, one line per commit), the `Projects/` absorption audit, the Python retirement plan and batch records, the Python
  front end, Python-against-C++ timings, the `migrate-state` record, a platform status of 2026-10 (superseded by
  [tested software](guides/tested-software.md)).
- At [v3.0.0, docs/java](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/java): 13 notes on the Xbox 360 layer for
  converted Java games, condensed in [Java games on Xbox 360](xbox360/java-ports.md).
- At [v3.0.0, docs/history/x86asm-generators](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/history/x86asm-generators):
  the scripts that made x86asm's tables; the generated files point there.
- At [v4.0.0, docs/windows95/premise-proof](https://github.com/mrtitanic777/CodeBreaker/tree/v4.0.0/docs/windows95/premise-proof):
  the 2026-09 experiment's code and notes.
