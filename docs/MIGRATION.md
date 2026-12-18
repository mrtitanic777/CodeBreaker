# Moving CodeBreaker's `src/` into CodeBreakerV2

The old code is reused, not written again (decided 2026-12-17): two million lines that work and are tested move
as they are, and only what the new architecture needs is changed. Two stages:

1. **Moved as it is.** `Migration/Migrate.py` copies every folder of `src/` into its component (`Migration/Map.json`:
   `src/formats` to `Drivers/Formats/src/formats/`, `src/decompile` to `Subsystems/Decompiler/src/decompile/`, ...),
   keeping each file's path under the old `src/`, so no `#include` changes. `Migration/Build.cmake`, written from
   `src/CMakeLists.txt`, builds them as the old tree did: the same static libraries, flags, unity batches, engines and
   tests. Each such component is marked `migrated` in its `component.json` (RULES.md, "Migrated components"): the
   rules that would force a rewrite are relaxed for it. The script runs again at any time, so `src/` keeps moving
   until the day it is retired (`CB_MIGRATED`, on by default, builds the moved tree with the rest: `Build.cmd`).
2. **Brought under the rules, one component at a time.** A component loses its mark when it meets every rule:
   its misplaced headers moved to the layer they belong to (191 includes in 136 files point the wrong way today),
   its own binary with a C ABI at its edges, the naming rules, and the splits the map below makes (one driver per
   format, one decompiler per instruction set). The `migrated` marks are the list of what is left.

When stage 1 builds and its tests pass here, `src/` is retired: CodeBreakerV2 becomes where CodeBreaker is worked on.

## The cutover (2026-12-17)

Stage 1 is done. CodeBreaker's `src/` as of its commit be0b3fbcf is in this repository, in the components of
`Migration/Map.json`, and it is the code from now on: the old checkout's `src/` is retired, and all work on it happens
here. Since 2026-12-18 there is one build: `Build.cmd` builds everything, the moved tree too, into `build\msvc` (the moved
tree's programs in `build\msvc\Migrated\bin\Release`, its tests `cb_tests.exe` there, run in shards by
`python Migration\Measure.py test --shards 16`); `Build.cmd msvc Release <target>` builds one target. Measured before the cutover:
every test that passes in the old checkout passes here, except those whose files this machine keeps elsewhere.

`Migration/Migrate.py` stays for the record of how each old path was mapped; it is not run again. Files of
Microsoft's that tests read (`tests/kept_outside.txt`) stay out of git (`.gitignore`), and this machine's own
folders (`toolchains/`, `test-inputs/`, `keys/`, `Converted/`, `settings.json`) are kept at the root, ignored.

## The order of stage 2

Steps 0 to 3 were begun before the reuse decision, as new code; the moved `formats` replaces their drivers' insides.

| Step | Moves | Component(s) | Done when |
|---|---|---|---|
| 0 | the skeletons | `Platform.dll`, `Core.dll`, `CodeBreaker.lib`, `CodeBreaker.exe`, `RuleCheck` | built with MSVC, clang and GCC, checked, tested (2026-12-17) |
| 1 | the driver model | `Core.dll` | Core loads a driver through `CbPlatform_LoadModule`, calls its `DriverEntry`, routes `Probe`, `OpenImage`, `ListSections`, `ReadBytes`, `ListFunctions` and `Close`; `\Drivers\<name>` objects; a test driver in Core's tests (done 2026-12-17: `CbDriver.h`, `CbCore_LoadDriver` / `OpenImage` / ..., `CodeBreaker drivers` and `open`) |
| 2 | **NE** | `Formats.NE.dll` | `CodeBreaker open <file>` and `CodeBreaker namespace \Modules` show an NE module's segments, entry points and exports as `src/` reports them, on every NE file in `src/formats/testdata` and the Win95 corpus (started 2026-12-17: header, segments, entry table, both name tables; still to come: relocations, imports, resources, Windows 1.x boot images, the corpus comparison) |
| 3 | **PE** | `Formats.PE.dll` | the same for PE: sections, imports, exports, resources, the functions `pe_functions` finds (started 2026-12-17: PE32 and PE32+ headers, sections, exports without forwarders, the entry point; still to come: imports, resources, `pe_functions`, the corpus comparison) |
| 4 | **the x86 decompiler** | `Decompiler.x86.dll`, `Language.L2.dll`, `Language.C.dll` | a function of an NE or PE module decompiles to L2 as `\Modules\<name>\Functions\<VA>\Body`, and to C text the same as `src/` writes, on the decompile golden tests. It reads instructions with CB's own disassembler (the SLEIGH reader), not Capstone (before it, 2026-12-17: 14 x86 description fixes found against Capstone on 11 million instructions, and the reader's detail: operands, registers read and written, immediate and displacement offsets; still to come: `src/`'s Capstone users moved to the reader, then Capstone deleted) |
| 5+ | the rest, a lane at a time | see the map | each lane's own golden and behaviour tests pass from CodeBreakerV2 |

NE goes first because it is small and well tested: `src/formats/ne.cpp` is 668 lines with a 309-line test,
`src/platforms/win16.cpp` 58, and `src/decompile/describe_ne*.cpp` about 320 each. It exercises the whole driver
model without the size of PE. PE (`pe.cpp` 700 lines, `pe_functions.cpp` 557, `resources.cpp` 721) then proves the
model on the format most of the corpus uses. The x86 decompiler comes third, because it needs both drivers to read
its input, and it fixes the subsystem model (L2 in, language out) the other lanes follow.

What every step also carries: the Platform calls it needs (files, mapping, modules), the status codes it returns
(added once to `CbStatus.h`), the object types it owns (added once to `CbObjectTypes.h`), and the third-party code
it wraps (moved unmodified to `ThirdParty/`).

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

Steps 2 to 4 of the table below ended in that shape: `Formats.NE.dll` and `Formats.PE.dll` became
`Formats.Windows.dll`, and the x86 decompiler stays the Decompiler subsystem.

## The map

Where each `src/` folder goes. A folder that lists several components is split; "decided at its step" means its
parts are traced (by includes and callers) when that step starts, not guessed now.

| `src/` folder | Goes to | Notes |
|---|---|---|
| `core` | `Platform.dll`, `Core.dll` | the `_win` / `_posix` halves (dynlib, file_lock, crypto, env, cpu_time) are Platform; arena, bytes and errors are Core (errors become `CbStatus` codes); `cli` goes to the shell |
| `base` | `Core.dll`, `CodeBreaker.exe` | cache, config, settings and runs become Core objects (`\Settings`, `\Runs`); sqlite moves to `ThirdParty/sqlite`, wrapped by Core; `commands` and `host_tools` go to the shell |
| `store` | `Core.dll` | the function store, verdicts and bodies are the namespace kept on disk: `\Modules\<name>\Functions\<VA>\{Body,Verdict}` |
| `jobs` | `Core.dll` | the worker pool, as the kernel's work queue |
| `formats` | `Formats.<format>.dll` | one driver per format: `Formats.NE.dll`, `Formats.PE.dll`, `Formats.LE.dll`, `Formats.MZ.dll`, `Formats.Cab.dll`, and one per console image (`Formats.NES.dll`, ...); `deflate` is a library inside the driver that needs it, or `ThirdParty/zlib` |
| `platforms` | the matching `Formats.*.dll` | knowledge of a target machine travels with its format (`win16` with NE, `vxd` with LE); these are target platforms, not `Platform.dll`, which is the host |
| `decompile` | `Decompiler.<cpu>.dll`, `Language.C.dll`, `Language.Cpp.dll` | one decompiler per instruction set (x86, ARM, A64, MIPS, PowerPC, 68000, Z80, SM83, 65816, SH-2, V810, ...); `c_text*` and `cpp_text*` are the C and C++ writers; `describe_ne*` joins `Formats.NE.dll` |
| `translate` | `Language.L2.dll`, `Language.<language>.dll` | L2 itself (`ir*`) is `Language.L2.dll`; each backend becomes one language subsystem; the frontends join the decompiler or format that produces their input |
| `java` | `Formats.Class.dll`, `Decompiler.JVM.dll`, `Language.Java.dll` | class files and jars, bytecode to L2, Java and the ports' writers |
| `dotnet` | `Formats.CLI.dll`, `Decompiler.CIL.dll`, `Language.CSharp.dll` | metadata, IL to L2 (the ILSpy port), C# |
| `analyze` | `Analysis.dll` (subsystem) | call graph, classes, conventions, globals, strings, structures: facts about a module's objects |
| `symbols`, `naming`, `knowledge` | `Symbols.dll` (subsystem) | names, demangling, library and API knowledge, proposals |
| `emulate` | `Emulator.<cpu>.dll` (subsystems) | one per CPU, as the decompilers |
| `verify`, `coverage`, `compare`, `exact` | `Verify.dll`, `Compare.dll` (subsystems) | behavioural equivalence, coverage ledgers, version comparison; decided at its step |
| `invert`, `port`, `source`, `recompile` | language and build subsystems | decided at their step |
| `build`, `toolchain` | `Build.dll` and `Toolchain.<name>.dll` (subsystems) | MASM, OpenWatcom, MSC 6 and the disc and boot images |
| `engine` | split | the per-lane pipelines become subsystem registrations; the loop that drives them becomes Core's request routing |
| `sdk` | `CodeBreaker.lib` | the SDK's API moves behind `CodeBreaker.h` |
| `app`, `ui` | shells: `CodeBreaker.exe`, `CodeBreaker.Mcp.exe`, `CodeBreaker.Board.exe` | commands, the MCP and HTTP servers, the board; each a program over `CodeBreaker.lib` |
| `xbox360`, `xna` | `Formats.XEX.dll`, `Decompiler.PowerPC.dll`, and the Xbox 360 runtime | the runtime that recompiled programs link is not part of the system: its place is decided at its step |
| `third_party` | `ThirdParty/<name>/` | nlohmann, simde, sqlite, unicorn, zlib: unmodified (Capstone does not move: CB's own disassembler replaces it), with license and version, each wrapped by one component |

New subsystem names (`Analysis.dll`, `Symbols.dll`, `Verify.dll`, ...) are proposals; each is fixed when its step
starts and is then added to `DESIGN.md`.
