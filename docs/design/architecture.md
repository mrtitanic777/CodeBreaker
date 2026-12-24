[Documentation](../README.md) / Design

# Architecture

How CodeBreaker is put together today: one program, the path a binary takes through it, what it keeps, how it avoids doing the same work
twice, and how it decides a reconstruction is right. Last checked against the code on 2026-12-08, before it moved to this repository; paths brought up to date on 2026-12-21; numbers carry their own dates.

## At a glance

| Question | Answer |
|---|---|
| What is it? | One native C++20 program, `codebreaker.exe`: the window, the command line and an MCP server. The decompiler core runs beside it as `decompiler.exe` and `pcodecheck.exe`. |
| What path does a binary take? | Unpack, identify, decompile, write source, build, judge. |
| How is a result judged? | The original and the rebuild run side by side in an emulator, and their behaviour is compared. For the 8- and 16-bit consoles the comparison is of fixed starting states and of the whole image, so a pass there often means the same bytes. |
| What does it keep? | A program database per binary, a function store, a cache and a knowledge base, all under a state folder. |
| What is the biggest open limit? | The engine's lane steps are built and tested but not on the command path. |

**Jump to:** [The whole system](#the-whole-system) · [The path](#the-path-reconstruct-then-prove) · [Where the code lives](#where-the-code-lives) · [What is kept](#what-is-kept-and-where) · [Caching](#caching-and-incremental-work) · [The judge](#the-judge-and-its-verdicts) · [Testing](#testing) · [Limits](#limits-and-open-problems)

## The whole system

CodeBreaker is one native C++20 program, `codebreaker.exe`, with the decompiler core's own programs beside it. With no command it opens the window; with a command it is the command line.
The same commands are offered to AI assistants through an MCP server (`codebreaker mcp`). Everything under the command line is
one code base, built by one CMake tree. There is no Python in the program.

![System map](../images/architecture/01-system-map.svg)

Every platform plugs into the same path: open the file, recognise what is in it, decompile, write source in the program's original
language, build it again, and run the original and the rebuild side by side. A new platform is mostly data (a descriptor plus the
pieces that read, run and write it), not new branches in every stage.

Three ideas run through the design:

1. **Reconstruct, then prove.** A function counts only when its source compiles and behaves like the original in an emulator. Matching
   bytes is a signal, never the goal. See [the judge](#the-judge-and-its-verdicts).
2. **One form in the middle.** Code is held as a typed tree, L2, between the decompiler and every writer. See
   [the decompiler and L2](#the-decompiler-and-l2).
3. **Never do the same work twice.** Results are kept under a name made from everything they depend on, so a repeat run reuses them.
   See [caching](#caching-and-incremental-work).

## The path: reconstruct, then prove

![How a binary becomes source](../images/architecture/02-reconstruction-flow.svg)

| Stage | What happens | Code |
|---|---|---|
| Unpack | Open containers (discs, packages, cabinets, packers) and read the executable's format. | `drivers/Formats` |
| Identify | Find the processor, OS, SDK and compiler; recognise runtime-library code by signature instead of rebuilding it; name what is known. | `subsystems/Symbols`, `subsystems/Analysis`, `subsystems/Symbols.Naming` |
| Decompile | Turn machine code into the typed tree, L2, with types, structures and far pointers. | `subsystems/Decompiler`, `subsystems/Language` |
| Write source | Write each function in the language it was written in: C where it was compiled, assembly where it was hand-written. | `subsystems/Source`, `subsystems/Port`, `subsystems/Verify.Exact` |
| Build | Compile and link the source again, per function or as a whole module. | `subsystems/Build`, `subsystems/Toolchain` |
| Judge | Run the original and the rebuild on the same inputs and compare them. | `subsystems/Emulator`, `subsystems/Compare`, `subsystems/Verify` |

Around the path: `subsystems/Verify.Coverage` scores it, `subsystems/Invert`, `subsystems/Verify.Exact` and `subsystems/Verify/src/authored` move a function's body toward the source
the original authors wrote, and `kernel/Core.Store` keeps every function with its verdict. The path is the same for every kind of program.
What differs between kinds is one lane each (see [platforms and lanes](#platforms-and-lanes)).

A hand-written assembly function stays assembly. Telling the two apart is the job of the origin analysis (`subsystems/Decompiler/src/origin`): the
functions written in assembly are kept as assembly, and the rest come back as C. Output in other languages (C++, Java, C#, ...) is the
translator's work: [the translator](translator.md).

## Where the code lives

The code is in components under `kernel/`, `drivers/`, `subsystems/`, `sdk/` and `shells/` ([INDEX.md](../../INDEX.md) lists them), and each
belongs to an area. Each area is one static library (`cb_<area>`); a few engines inside an area (`cb_x86cc`, `cb_x86link`) are libraries of their own. All of them link into `codebreaker.exe` and into the
test program `cb_tests`, which runs every `*_test.cpp` file. Each folder is documented by its headers: every `.hpp` starts with a
comment that says what it is for and shows a use.

Areas are layered, lowest first. An `#include` that points up is a failing test (`app.layers`, `shells/CodeBreaker.App/tests/app/layers_test.cpp`), and
`tools/Scripts/src/sdk/layer_baseline.txt`, the list of permitted exceptions, is empty today.

| Layer | Areas | What they are |
|---|---|---|
| 0 | `core`, `base` | Bytes, files, JSON, regular expressions, processes, threads, settings, the cache. |
| 1 | `formats`, `platforms`, `l2`, `symbols`, `store`, `knowledge`, `jobs`, `toolchain` | File-format readers; platform descriptors; the typed tree (`cb_l2`, with its C and C++17 back ends; it sits in `subsystems/Language/` but is its own library so the decompiler can write into it); data tables; the function store; the knowledge base; worker processes; compiler drivers. |
| 2 | `decompile`, `emulate`, `analyze`, `invert`, `exact`, `coverage`, `compare` | The decompiler's host and decoders; the emulators; analyses; compiler models; the byte-exact ledger; scoring; comparing builds. |
| 3 | `translate`, `source`, `build`, `naming`, `dotnet`, `java`, `xna`, `recompile`, `port`, `verify` | L2 and its back ends; the source writers; the build drivers (assembler, compiler, linker); the judge and its lanes; the language and platform lanes. |
| 4 | `engine` | The program database, the incremental engine and the lane registry. |
| 5 | `app`, `ui`, `sdk` | The command table, the window, the service and MCP server, and the C library (`include/cb`, `sdk/CodeBreaker.Sdk`). |

The layer 1 drivers are those for OpenWatcom and the period compilers. Layer 2's analyses work over a decoded image.

Other places:

| Folder | Holds |
|---|---|
| `include/cb` | The public C header of the SDK. See [the SDK](../sdk/README.md). |
| `config/` | Tables people write: symbols, knowledge, platform descriptions, translation rules and runtimes. Read as data. |
| `tools/tests/` | The gate's command cases and goldens (`tools/tests/exe_gate`), the regression cases (`tools/tests/regress`), SDK and translator data. |
| `tools/Scripts/src/` | Build, gate and release scripts ([what each does](../../tools/Scripts/README.md)); `Build.cmd` at the root is the build. |
| `build/` | The build output: `codebreaker.exe`, the programs it starts, and the generated knowledge index. |
| `toolchains/` | The compilers, assemblers and linkers a lane uses. |
| `thirdparty/Bundled` | Vendored libraries (SQLite, zlib, nlohmann JSON) and the Unicorn library. |

The C++ rules for writing code in these areas are in [the C++ guide](../development/cpp-guide.md).

## The program and its processes

![One program, one service](../images/architecture/05-program-and-service.svg)

### One command table

`shells/CodeBreaker.App/include/app/commands_catalog.inc` lists every command by name (98 on 2026-12-08). `codebreaker --help` shows the nine verbs and the
commands that stay as they are; the older commands the verbs took over still run, but are hidden. Nothing is found by scanning folders. The window, the command line and the MCP server all reach the same
commands.

### The window

`codebreaker` with no command opens the Windows app (`shells/CodeBreaker.App/src/app/window_*.cpp`, drawn with Direct2D, or with GDI+ where Windows has none). `codebreaker app
--screenshot FILE.png` draws it to a file. The gate does this for every state and both themes.

### The service

`codebreaker serve` is one long-running process per state folder. It answers HTTP and JSON on 127.0.0.1 only, at a port fixed for
the state folder (the setting `service_port`, else a number from 20000 to 39999 worked out from the folder's path).

Each start makes a new token; every request must carry it in `X-CodeBreaker-Token`. The record, token and log are in
`<state>/service/`. The wire has three calls: `GET /ping`, `POST /call` and `POST /stop`.

- It stops by itself after `service_idle_minutes` (default 20) with no call and no job.
- It also stops when the program or `settings.json` changed after it started, because its answers would be the old code's. A client
  that finds a stale service starts a fresh one.
- A client that cannot reach it answers in process. Nothing needs the service to work. `CB_SERVICE=0` forces in-process answers and
  `CB_SERVICE=1` forces the service.

The MCP server asks the service when it is there; the service also runs the long jobs (`decompile`, `measure`, `reach --judge`, ...)
as child processes below normal priority, each with an owner so a client stops only its own. The MCP server has 34 tools: 30 that
read, 2 that run and stop jobs and 2 that write names and proposals. See [MCP](../guides/mcp.md).

### Threads and worker processes

Threads are the default way to run things side by side (`core/parallel`). The number is `CB_JOBS`, else the `workers` setting, else
the processors minus two. With `low_load` on, or `CB_LOW_LOAD`, it is held to four.

Work that runs an emulator goes to worker processes instead (`kernel/Core.Jobs/src/workers.cpp`): Unicorn and the tracer keep state per process,
and a guest that crashes the host should take only its own process with it.

A worker is the same program started as `codebreaker.exe --cb-worker <kind>`; each runs in a Job Object so a timeout ends exactly
it and what it started. The gate's shares, the judge's items and a module build run this way.

## What is kept, and where

Everything a run makes goes in a **state folder**. Each target is a work folder, and its state folder is its `codebreaker/` subfolder
(the setting `state` overrides it; with no work folder the program uses `work/state` in the checkout). Nothing is hard-coded to one
target.

| What | Where | Notes |
|---|---|---|
| Program databases | `<state>/db/<sha-256>.sqlite` | One SQLite file per binary: facts, and the function tables below. Held under a cap (4 GiB by default); the databases opened longest ago go first. |
| The function store | `<state>/functions.sqlite` | The index over all modules: which modules, which profiles, a summary of each. The per-module tables are in the program database. |
| The cache | `<state>/cache` and the shared build cache | Results kept by what they were made from. See [caching](#caching-and-incremental-work). |
| The knowledge base | `build/knowledge.v2.sqlite`, made from `config/` | What is known about each platform. See below. |
| Service files | `<state>/service/` | Record, token and log of the running service. |
| Converted programs | the work folder's `converted/` (setting `converted`) | What `convert` writes. |

### The function store

Four words name what it holds:

- A **function** is one address of one module.
- A **candidate** is what one engine (a decompiler version, a hand edit) made of it.
- A **verdict** is what the judge said of a candidate under one **profile**, the set of settings the judgement depends on.
- A **variant** is a rebuilt candidate whose bytes were compared with the original's.

Because the tables live in the binary's program database, the verdicts, the window, the MCP server and the scoreboard all read
one place.

### The knowledge base

One SQLite file keyed by platform: prototypes, argument sizes, library signatures, structure layouts, ordinal
names, driver services, API models, and the name store. A piece of knowledge says where it came from:

| Origin | Meaning |
|---|---|
| authored | Loaded from a text file in `config/`; the rows are a copy, made again when the file changes. |
| derived | Worked out from inputs outside the checkout (the compiler's headers); made again when their stamp changes. |
| learned | Found once by a step, such as the bytes of arguments an export removes, and kept. |
| given | Decided by a person, such as a function named. Kept as text in `config/knowledge/kept`, and never dropped. |

The name store keys a name by the digest of a function's body, so a name given once is known in every module that contains that body.
See [naming](../guides/naming.md).

## Facts and steps: the engine

`subsystems/Engine` is a small incremental-computation library. It is the design CodeBreaker was built around, and its rules are worth
knowing even where a command does not yet use all of it.

A **fact** is anything known about a binary: a function's C, its compiled object, its verdict. It is stored as (kind, key, value),
with the step that made it, that step's version, and the hash of every fact it was made from.

A **step** makes one kind of fact. Its version is a digest of its own code and of what it depends on (tools, settings). A step
records what it actually reads while it runs, so a fact depends on what its step asked for, not on a promise.

A fact is current when its step's version is today's and every input is current with the hash it had. This is decided once per run,
from the bottom up. Stale facts asked for together are made side by side on threads.

A fact made again with the same hash leaves everything made from it current (early cutoff). A comment added to a function's C makes
its object again, finds the same bytes, and nothing after that changes.

What a step reads of the knowledge base is recorded too, so a changed prototype makes stale exactly the facts that read it.

`codebreaker inspect FILE --facts` shows a binary's facts, their sizes and what made them.

> [!NOTE]
> The engine's lane steps (`engine/lanes.cpp`, `engine/win16.cpp`: profile, decompile, build, verdict per function) are built and tested,
> but no command runs them yet. Today `measure`, `convert` and the window judge through the reconstructor
> (`verify/reconstruct.cpp`), which reuses work through the function store and the cache. Wiring the steps in is open; see
> [limits](#limits-and-open-problems).

## Caching and incremental work

Three mechanisms keep a repeat run cheap. They are independent.

1. **The function store.** A function already judged for the code it was built from is not built or run again. The store keeps each
   function's *built signature*: its compiled code and what it reaches.
   - A comment added to the C changes nothing a judge sees, so nothing is judged again.
   - A changed profile (a different judge version or setting) judges again.
2. **The cache** (`kernel/Core.Base/src/cache.cpp`). Each result is filed under a hash of everything it depends on: the tool (its bytes), its
   options and its input. It is looked up before the tool starts, so nothing is ever stale: a different input is a different name.
   - Kinds are kept in SQLite files per *generation* of the code that makes them; when a kind is first used, the files of other
     generations go.
   - All caches of one scope are held under a cap (`cache_max_gb`, and `build_cache_max_gb` for the build cache shared by every
     checkout). Past it, the entries used longest ago go first.
   - `codebreaker cache` shows, prunes and clears it.
3. **The knowledge reads.** A step that read a piece of knowledge records it, so one changed piece remakes only what read it.

The shared build cache keys a compiler's or assembler's output by the bytes of the tools and files that went in, never by a path or a
date. A cached object is rewritten for the folder it is used in, so the linked result is identical to a fresh build.

Decompiling a module again is not cached across a change of knowledge: the decompile depends on the knowledge base (names and
prototypes propagate), so a safe key would need the knowledge base's own version. A warm re-run of an unchanged module therefore
still spends a second or two decompiling. [Speed](../development/speed.md) has the numbers.

## Platforms and lanes

![Platforms and lanes](../images/architecture/06-platforms-and-lanes.svg)

A **platform** is what a program was made for. Its descriptor (`drivers/Formats.Platforms`) is data in five records:

| Record | Says |
|---|---|
| loader | The container, how to open it, its entry points, exports and imports. |
| cpu | The processor's SLEIGH language, word size and byte order, the decoder, the registers. |
| convention | The calling convention: argument order and size, results, what the callee pops and preserves. |
| emulator | What runs its code beside the original, and how one export is called. |
| compiler | The language its functions come back as, its toolchain, flags and library. |

A **lane** is what reconstructs and judges one kind of module: four calls (profile, prepare, build, judge) behind
`verify/lanes/kind.hpp`. The lanes are 32-bit Windows (`pe`), 16-bit Windows (`ne`), drivers (`le`), DOS, PowerPC (Xbox 360), Java, and
a growing list of consoles and home computers.

A console or computer registers itself in one file (`engine/machine_<name>.cpp` calls `register_lane`), and
`engine/lane_list.cpp` names each lane once. The platform registry, `info`'s detection, `reach`'s file extensions and the
machine-lane table all read that registry, so a new machine adds one file and one line.

[Adding a platform](../development/adding-a-platform.md) walks through it, and [platforms](../guides/platforms.md) says what is
supported and how far.

## The decompiler and L2

![Inside the decompiler](../images/architecture/04-decompiler.svg)

The decompiler is a separate program, `decompiler.exe`, built beside `codebreaker.exe` from a fork of Ghidra's decompiler core in
`subsystems/Decompiler/src/decompile/engine`. C# comes from CodeBreaker's C++ port of ILSpy and Java from its C++ port of Fernflower. It reads each processor from a SLEIGH specification and turns machine code into p-code, one intermediate code
for every CPU.

`codebreaker.exe` hosts it: the loaders (`subsystems/Decompiler/src/describe*`) describe each file (PE, NE, LE, MZ, XEX), the host feeds the
program its description, and it passes each function's L2 document back.

L2 is the typed tree every writer reads. The decompiler's passes (calling conventions and far pointers, loops, structures, globals,
SDK argument types, names from the store) are tree passes. The C writer is one back end on it (`subsystems/Language.L2/src/backends/c`); the
assembly writers and the translator's other back ends are others.

Names are placeholders unless something names them: members are `f_<offset>`, virtual functions `vf<slot>` and functions `sub_<address>`, unless a
symbol, an import or a signature gives a name.

No pass parses C text back. For one module, `decompile/c_text` assembles what the module needs (its exports, segment plan and
facts) around the C the back end writes. Details: [the decompiler](decompiler.md), [where its core came from](decompiler-fork.md)
and [L2](l2.md).

The decompiler's p-code has a second user: the judge. The same specification that lifts code for the decompiler gives the judge the
meaning of each instruction (`pcodecheck.exe`, [below](#the-judge-and-its-verdicts)).

## The judge and its verdicts

![The judge](../images/architecture/03-the-judge.svg)

The judge runs the original function and the rebuilt one under the same emulator, from the same state, with the same arguments, and
compares them event by event.

Every platform's emulator hands back one run record (`subsystems/Emulator/include/emulate/run.hpp`): how it ended, the result registers, the memory written
(with what was there before), the calls out with their arguments, device accesses, how far the stack moved, the registers that must
be preserved, the path taken and the step count.

What is compared: every call out (target and arguments), the return value and flags, the memory written byte for byte, the stack and
callee-saved registers, and faults with where they happen. Unicorn runs 32-bit and 16-bit Windows, drivers and DOS. The p-code emulator runs every other
CPU (PowerPC, ARM, AArch64, MIPS, SuperH and the 8- and 16-bit machines); a few cores keep an adapter for what SLEIGH lacks (the
SH-4's FPU, the RSP's vector unit, DMA).

### Where the inputs come from

Fixed and random inputs are the start. Then a path explorer (`subsystems/Verify/src/concolic.cpp`) follows each run of the original with a symbolic
shadow: the p-code of every instruction is evaluated over the inputs, and each condition a path went by is turned and asked of
CodeBreaker's own solver (`subsystems/Emulator/src/bit_solver.cpp`). The answer is an input that takes the other side. One input is kept per new path and run on both sides.

When every condition of every path found was turned or proved impossible, the verdict says `paths-all`: all paths of the original
were reached and matched, for the inputs the explorer may set. This says nothing about values a path does not branch on.

Where the solver gives up or a run is cut off, the explorer says so and the paths found are a sample. A simpler guessing explorer
(`verify/guided.cpp`) fills in what the solver cannot.

### Verdicts


One vocabulary (`kernel/Core.Store/include/store/verdicts.hpp`), in three parts:

| Part | Words |
|---|---|
| What a judge says of a pair | equivalent, consistent (alike only in failing), divergent, inconclusive, no-compile, no-source |
| What a verdict amounts to | verified, weak, identified (a runtime library function, linked not written), unverified, not-judged, no-compile, no-source |
| A byte comparison | identical, same size, different, no original extent, no-compile |

A match is made *weak* by a limit: only failing alike, under half the original's instructions ran, a run cut off at the step limit,
inputs that could not be run on one side, too many writes or calls to compare, a stand-in for a callee, an API compared by name only,
or only some of a class's methods run (Java). Older spellings in a stored file are read as today's words.

### The judge is tested too

`codebreaker teeth <module>` breaks functions the judge passed, on purpose (a constant one higher, a
comparison turned round, a store left out) and checks that it notices. A broken function that is still passed is a hole in the judge
or in the inputs.

## Testing

![How CodeBreaker is tested](../images/architecture/10-testing.svg)

`tools\Scripts\src\gate.cmd` is the gate before a push. It builds incrementally, then in one parallel run (8 jobs, `CB_GATE_JOBS`) runs the
unit tests and the command cases that the change can reach, then the window's screenshot step and the SDK samples. `--full` runs
everything, for milestones.

| Layer | What |
|---|---|
| Unit tests | `cb_tests`: every `*_test.cpp`, in 8 shards. All 7,475 passed in the last full gate of the 3.0.0 tree (2026-11-30); the count has grown since. |
| Command cases | `tools/tests/exe_gate/cases.txt`: 265 cases (2026-12-08) that run `codebreaker.exe` as a user would and compare output with reviewed goldens. |
| Window and SDK | The window drawn in every state and both themes; the SDK installed, its samples built and run against their goldens. |
| Milestone regression | `codebreaker regress all15 / setup / install / slow`: see below. |

Goldens change only after their diff is reviewed. A run passes when its only failures are the ones in
`tools/tests/exe_gate/known_failures.txt`, each with a reason.

The **milestone regression** is the hard proof. `regress all15` rebuilds the 15 MINI.CAB modules of Windows 95 from source and boots
them to Setup's License page; `setup` runs the Setup chain; `install` carries Setup to the desktop; `slow`
runs `recompile-project --check` on three Xbox 360 titles. It was last recorded passing on 2026-11-28, before the p-code translator became the only recompiler; it has not been recorded since. See [Windows 95](../windows95/README.md).

## Decisions still in force

| Decision | Why |
|---|---|
| **One program database per binary, in SQLite.** | One file is easy to delete, copy and inspect; no server. |
| **L2 is the only form of code between the decompiler and the writers.** | Every pass is a tree pass; no pass re-reads printed C; a new language is one back end. |
| **One lane interface.** A platform fills the same records and registers one lane. | The judge, the store and the window work with any platform unchanged. |
| **A judge that explores paths.** | Sampling finds what it is lucky to find; a solver finds the inputs that reach each path. |
| **One knowledge base keyed by platform.** | Anything learned once is known everywhere; authored knowledge stays text a person can read and review. |
| **C++ wherever it can be.** Decided 2026-10-30. | Speed is a requirement, and the code that computes should be one language. The window, command line and MCP server are C++ too. |
| **One engine per role** (decompiler, disassembler, assembler, compiler, linker). | No second copy to drift. See [engines](engines.md). |
| **Layers point one way**, checked by a test. | The code base stays readable and usable as a library. |
| **Speed is a product requirement.** | A slow rebuild or test is a bug. See [speed](../development/speed.md). |
| **Each target is a work folder.** | No path to one target is written into the program. |

## Limits and open problems

- **The engine's lane steps are not on the command path.** Incremental reuse comes from the function store and the cache. Running
  the whole reconstruction as steps (so a change to a prototype remakes only what read it, across decompile, build and judge) is
  built and tested but not wired.
- **The decompile of an unchanged module is not cached across knowledge changes.** A safe key needs the knowledge base's version.
- **How a fact made by a period compiler on the DOS executive is keyed** (the kit's files' hashes) is undecided.
- **How the service and other work on one machine share the processors** is open. The `low_load` setting holds work to four.
- **The path explorer covers x86 (16- and 32-bit, drivers) and PowerPC.** The 8- and 16-bit machines are judged from fixed states
  and whole-image comparison, where there is no input to solve for.
- **A `paths-all` verdict is not a proof of equivalence.** It covers the inputs the explorer may set, with pointers held where the
  inputs put them. A function whose loop count comes from an input has more paths than any budget, so its paths are a sample.
- **Linking a 32-bit segment into a 16-bit Windows module.** The segment is written into the 16-bit code class, each instruction as
  bytes with its 32-bit spelling beside it, because the linker keeps a class's 16- and 32-bit segments apart; the
  link file's `use32` on that segment sets the 2000h flag that Windows' loader reads.
- **Writing such segments as `use32` source** would need the linker's ordering and its Windows writer extended
  (`subsystems/Build/src/asm16.cpp`).

The full record, as of 3.0.0: [ARCHITECTURE.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/ARCHITECTURE.md) and
[NATIVE.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/NATIVE.md).
