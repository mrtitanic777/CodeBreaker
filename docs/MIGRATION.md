# How CodeBreaker's `src/` moved here

The first repository, [CodeBreaker](https://github.com/mrtitanic777/CodeBreaker), kept two million lines in one `src/` folder. They were
reused, not written again: the code moved as it was, then took the shape of [the design](DESIGN.md). This page is the record. The full
plan, its steps and the scripts that did it are in this repository's history (up to 5912e73c).

- **2026-12-17, the cutover.** `src/` as of CodeBreaker's commit be0b3fbcf became this repository's code, and the old `src/` was retired.
- **2026-12-17 and 18, the shape.** Every folder became components with `include/`, `src/` and `tests/`; formats were split by family, the
  decompiler by processor family, and translation into L2 and the languages.
- **Since 2026-12-18** there is one build, `Build.cmd`.

`Migration/` holds what the build still uses:

| File | What it is |
|---|---|
| `Build.cmake`, `Components.cmake` | The build of the moved components: libraries, engines and `cb_tests`; the program is `Shells/CodeBreaker`. Edited by hand now |
| `Map.json` | Which old folder went to which component |
| `Measure.py` | Runs the tests in shards, and measures builds and tests |

An old path in a commit or a comment, such as `src/decompile/origin.cpp`, is found through the map: `decompile` is
`Subsystems/Decompiler`, so it is `Subsystems/Decompiler/src/origin.cpp`.

A component marked `linked` in its `component.json` meets the rules for a part of the program. One still marked `migrated` in its `component.json` has not been brought under every rule ([RULES.md](../RULES.md), "Migrated
components"). [INDEX.md](../INDEX.md) lists them.

## Where the restructure ended (2026-12-18)

The restructure is done; feature work resumes, starting with speed. What it left:

- **Layout.** No double nesting; zero upward includes (measured); formats split per family, the decompiler per CPU
  family, translation into L2 and the languages.
- **Drivers are the DLLs, and Core is how a program reaches a file.** Five format drivers load beside the program:
  `Formats.Windows.dll` (PE, NE), `Formats.Xbox.dll` (XEX), `Formats.Consoles.dll` (about 40 consoles' programs) serve
  images; `Formats.Media.dll` (disc, disk and Xbox container images) and `Formats.Archives.dll` (cabinets, zips) serve
  volumes (`CbDriver.h` version 3). `CodeBreaker.exe` opens, lists, extracts and disassembles through them.
- **Processors and languages are subsystems, not drivers.** CodeBreaker has one disassembler (the Source subsystem's
  processor table: SLEIGH descriptions, and x86's own reader) and one translator (L2); drivers and subsystems never
  depend on each other, so programs reach both through the library SDK (`cb/disasm.h`, `cb/translate.h`, `cb/l2.h`),
  a layer above them.
- **The engine keeps calling the format readers in-process.** Routing its ~200 reader calls through Core's C interface
  would lose what Core's records do not carry (forwarded exports; LE, W3 and DOS images) and copy every byte it reads,
  against the speed the next stage is for. Core's interface grows when a public caller (the SDK, a shell) needs more,
  never to route the engine through it.
