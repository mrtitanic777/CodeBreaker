[Documentation](../README.md) / Xbox 360

# Recompiling an Xbox 360 game

This page shows how to turn a whole Xbox 360 game into C++ that builds and runs on a PC, and how to check the result. It also
covers what real titles taught us about CodeBreaker's side of the work, and how each title tested so far ran.

## At a glance

| Question | Answer |
|---|---|
| What you run | `codebreaker recompile-project <title> --check` |
| What you get | A C++ project with a `Play-<name>.bat`. The code keeps the original's behaviour, and it is not meant to be read |
| What you need | The title's files, and a C++ toolchain (Visual Studio with clang-cl, CMake, Ninja). The runtime is CodeBreaker's own |
| How titles run | 47 of the 51 recompilable titles ran 120 s with no stop, and 36 of them presented all 6,600 frames (2026-11-18, XenonRecomp's output) |
| The biggest limits | No title has been run since the translator's output changed (2026-12-05, 2026-12-06). Games that generate code at run time cannot be translated |

**Jump to:** [What you need](#what-you-need) · [The command](#the-command) · [How it works, in short](#how-it-works-in-short) ·
[Checking the translation](#checking-the-translation) · [Lessons from real titles](#lessons-from-real-titles) ·
[How titles run](#how-titles-run) · [Limits](#limits)

## What this produces

CodeBreaker's main output is source you can read: functions decompiled, rebuilt and judged one by one. This lane makes something
else. It translates the whole program ahead of time into C++ that keeps the original's behaviour at the level of registers and
memory. The output is not meant to be read. Today it covers Xbox 360 titles only.

Convert a game with one command:

```powershell
codebreaker recompile-project "C:\Games\PAC-MAN CE" --check
```

When it's done, run `Play-<name>.bat` in the new project's folder.

Give the title as it comes. Any of these works:

- a `.xex`;
- a LIVE or CON package (Xbox LIVE Arcade titles, installs);
- a disc image;
- a Games-on-Demand folder;
- a folder of its files, or a folder holding any of those.

CodeBreaker finds the volume whose top holds `default.xex` (title updates and downloadable content beside it are left alone) and
unpacks the volume's files into the project's `assets/` once.

## What you need

- **The title's files**, from a game you own. Copies of games never enter the repository.
- **A C++ toolchain to build the result:** Visual Studio with its clang-cl, CMake and Ninja. The setting `visual_studio` names
  the Visual Studio folder.
  - `--build` and `--check` compile four files at a time.
  - `Build-<name>.bat`, run by hand, uses the variable `CB_BUILD_JOBS` when it is set.
- **The runtime.** It runs the translated program: the kernel and system services, the graphics chip on Direct3D 12, audio, input
  and files. It is `Subsystems/Xbox360/src/xbox360/runtime`, in the repository and the download, and `--build` and `--check` build against it.
  - The setting `xbox360_runtime` can name another runtime (the folder with `x360.cmake`).
  - If that folder is wrong, a title is still converted, and `--build` and `--check` say what is missing.
  - The runtime's own README (`Subsystems/Xbox360/src/xbox360/runtime/README.md`) lists its switches.
- **For the instruction tests only:** PowerPC binutils that know VMX128 (the setting `ppc_binutils`; default
  `toolchains/powerpc-binutils`).

## The command

The full form, with every option:

```text
codebreaker recompile-project <title> [-o <folder>] [--name N] [--title-files <dir>] [--build] [--check [seconds]]
                              [--runtime x360]
```

| Option | What it does |
|---|---|
| `-o <folder>` | Writes the project there. Default: a [project folder](../development/not-in-repo.md#where-results-go) |
| `--name N` | The project's name |
| `--title-files <dir>` | A folder of the title's files to copy into `assets/` |
| `--build` | Builds the program (needs the runtime) |
| `--check [seconds]` | Builds it, then runs it headless for the seconds given (default 60). It reports what it saw: see below |
| `--runtime x360` | The only runtime. It is the default |

`--check` reports the frames the title presented, the imports it called that the runtime does not implement, and what stopped it.
It is the triage for a title nobody has tuned. It exits 0 when the title built, presented frames for the whole run, called
no unimplemented import and did not stop.

The project holds:

- `CMakeLists.txt`, `Build-<name>.bat` and `Play-<name>.bat`;
- `src/ppc/` (the translated functions), and `src/modules/<key>/` for each further module the title ships;
- `assets/` (the title's files), and `reports/` (`recompile.log`, `build.log`, `modules.txt`, `pcode_written.txt` and
  `pcode_declined.txt`).

Every instruction is written by the p-code translator, the one recompiler ([Recompiler](recompiler.md)). `--translator` is gone:
`--translator pcode` is accepted and says pcode is the one translator, and any other value is refused.

Two related commands:

- **`codebreaker recompile <image or .xex> --all [-o FOLDER]`** writes the same translated program for one image, or
  `--at ADDR [--size N]` one function. It always uses the p-code translator.
  - `--check` compiles the output with clang-cl against the runtime's `ppc_context.h`.
  - `--runtime FOLDER` writes the runtime's three headers into a folder.
- **`codebreaker xenon-recompile <config.toml>`** runs the one recompiler on a configuration in XenonRecomp's TOML form
  (`recompile/title_config`) and brings its output folder up to date. The Dashboard's modules are built with it.
  - It writes relocatable code (`relocatable_code = true`), the register settings (`skip_lr`, `skip_msr`, `*_as_local`),
    mid-assembly hooks (`[[midasm_hook]]`), patch files (`patch_file_path`, kept at `patched_file_path` when named) and
    `invalid_instructions`. A key or table the form does not have is refused.
  - It prints "N functions; X files generated, Y changed, Z stale removed; W warning lines".
  - It writes the functions side by side, a translator per thread. Times are in [Recompiler](recompiler.md#step-4-the-new-translator-is-the-default).
  - It reads `--help` as a file name.

## How it works, in short

CodeBreaker's analysis finds the facts about a title, and the p-code translator writes the C++. Until 2026-12-06 XenonRecomp
translated and the analysis told it what it could not find alone. The p-code translator kept XenonRecomp's output form.

### The translator

- Each instruction becomes one C++ statement on a `PPCContext`.
- Guest memory is one flat big-endian 4 GB space.
- Every function takes the whole context, so any branch target can be a function and a branch to it a tail call.
- A `bctr` through a table becomes a `switch`.
- The runtime calls each function as `__imp__sub_X`, with a weak `sub_X` in front, so a host function named `sub_X` replaces it.
- `midasm_hook` tables in a title's configuration put host code at single instructions.

### CodeBreaker's analysis

- **Every function that `.pdata` leaves out, sized:** call targets, code addresses stored in data, addresses the code builds
  (`lis` plus `addi` or `ori`), and leaf functions that start right after another ends (`recompile/discover`).
- **Save and restore runs:** the register save and restore runs (`__savegprlr_14` to `__restvmx_64`, found by their code) and the
  C runtime's `setjmp` and `longjmp` (found by the jump buffer they use).
- **The switch tables:** `recompile/switches` walks back from every `bctr` and evaluates CTR symbolically.
- **Which registers are locals of each function.** The non-volatile ones stay in the context, because a compiler-generated
  `__finally` block is called with `bl` and reads its parent's `r30` and `r31`.

### Other modules and XEX files

- **Other modules.** `recompile-project` translates every PowerPC `.xex` and DLL in the title's folder, not only `default.xex`.
  - A module that carries code and `.pdata` gets its own configuration, switch tables and symbols suffixed with its key, and the
    runtime loads it by name.
  - A module that fails to translate is left out and reported in `reports/modules.txt`.
  - Resource-only stubs and .NET images are skipped.
- **XEX files.** The runtime reads any XEX (encrypted or not, basic or LZX) through CodeBreaker's one XEX reader.
  `codebreaker xex` rewrites any XEX into the unencrypted, basic-compressed form a recompile project keeps ([XEX files](xex.md)).

## Checking the translation

Three checks, from the smallest to the whole game.

- **Xenia's PowerPC instruction tests** (inputs and the results measured on the console, in
  `Subsystems/Recompile/src/ppc_tests`) run through the one translator. Each test is assembled with the PowerPC binutils, translated, built
  and run.
  - CodeBreaker's own tests sit beside them (`ppc_tests/own`: divides, `frsqrte`, `rldimi`, the Dashboard's VMX code).
  - On 2026-11-28: 162 test files, 0 mismatches through XenonRecomp and through the p-code translator (5,087 instructions
    written by p-code).
  - Eight tests were left out for XenonRecomp because it did not implement their instructions (`lvexx`, `mulhdu`, `rlwnm`,
    `subfme`, `td`, `tdi`, `tw`, `twi`). They are no longer left out by name: only `ppc_testing_native_thunks` and
    `seq_jumptable_constants` are. A test the translator cannot write is left out and named in the run's output.
  - The slow test (`recompile.x360.xenias_instruction_tests_through_the_one_recompiler`) runs them with `CB_SLOW_TESTS=1`.
- **The whole title.** `recompile-project <title> --check 120` is the real test: it builds the title and runs it for two
  minutes. The slow regression tier runs it for Minecraft and Up, and for Tetris when its package is configured.
- **When two translations disagree**, swap function bodies between them in bulk and bisect. A fault that survives swapping every
  matching function points at a boundary (where a function starts or ends), not at an instruction.
  - Narrowing which instruction kinds the p-code translator may write, by halving them, found the two faults Minecraft hit after
    the translator was first switched on.
  - They were a `divw` that divided zero, and `rldimi`'s mask read from guest memory. Each now has a test.

## Lessons from real titles

These are about the translator and the analysis, which is CodeBreaker's side. What the runtime had to learn is not listed here.

### Finding the functions

- **Finding every function is the hard part.** A function that is not found is an indirect call that lands nowhere.
  - Tetris needed functions reached only through an address the code builds (the C runtime's `FlsAlloc` stand-in and its
    callbacks), and leaf functions after a `blr` (Direct3D's device setters).
  - An export is a function root too: Forza 4's media module has leaf exports that no `.pdata` lists and nothing calls.
  - A section that is executable counts as code even without the code flag.
- **Switch tables split functions** when their labels are taken for starts: 126 cases fell "outside their function" until labels
  were excluded.
- **An inline jump table ends at the first case after it,** not at its lowest case. One of Up's cases jumps back before the
  table, which cut it to 2 of its 11 entries.
- **A `.pdata` entry that is all zeros is not a function,** and a zero word between functions is padding. Small Arms and Happy
  Wars had 450,000 one-word functions from this. Every title has fewer functions since (Minecraft 59,753 to 43,128).
- **A function split in two must still run into its second half.** Discovery declares functions inside others (a shared tail
  several functions branch to), and the piece before one falls through into it on the console.
  - XenonRecomp once ended such a piece without continuing. In Up, 191 functions stopped short, among them the shader compiler's
    register check, which then reported "register 16 already in use".
  - It now calls the next function.

### Getting the instructions right

- **`setjmp` and `longjmp` must be the host's.** As ordinary functions, `longjmp` returns, and its caller goes on with registers
  it never restored. In Tetris, `this` was null in Direct3D's device setup.
- **A function that never returns** (a `bl` to `longjmp`, then padding) shows up as a callee that returns with `r31` changed.
  The fault report's host stack, in which the translated functions are the frames, finds it.
- **A literal zero is not `r0`.** In X-form loads and stores, `rA` = 0 means the literal zero.
- **CR, CTR and XER live in the context,** for the same reason. A piece entered by a branch tests the flags or counts down the CTR
  its caller set, which as locals were lost. The runtime is built with the title's settings, and generating again with other
  settings re-reads them. The context layouts must agree.
- **Word divides write the whole register.** `divw` and `divwu` once wrote only the low word, which kept a stale high word for the
  64-bit shifts after them, and a divide by zero faulted the host. The quotient is zero-extended now and a zero divisor gives 0.
- **A branch to an unknown address** must not be dropped (XenonRecomp wrote a comment; a sound bank's size then came out one byte
  short). It goes through the indirect-call table.

### Imports, files and launching

- **Imports through pointers.** The C runtime calls `KeTlsGetValue` through a pointer that `TlsGetValue` hands back, so import
  stubs belong in the indirect-call table.
- **A game's own files only.** A folder of loose files an earlier port had unpacked sent a title down a developer path that ends
  in "File not found". The title's `assets/` holds what is on the disc and nothing else.
- **An XEX import-name table can have stray bytes in its padding** (Left 4 Dead 2's engine DLLs). The reader reads the table at
  its 4-byte-aligned offsets, as XenonRecomp's always did.
- **A relaunch loop must end.** A title that asks to go back to the dashboard before any frame, in a process that is itself a
  relaunch, no longer starts itself again without end (Terraria once started a hundred processes).

## How titles run

> [!WARNING]
> The 2026-11-18 sweep used XenonRecomp's output (retired 2026-12-06). Minecraft and Up ran headless on the p-code translator on
> 2026-11-28 (6,600 frames each). The output changed on 2026-12-05 and 2026-12-06 (0911fbabe, a96644494), and no title or the
> Dashboard has been run since. "Ran" means the headless check, not a person playing.

2026-11-18, the latest full run of every Xbox 360 title on the build machine that `recompile-project` accepted (54
entries; 3 are not recompilable (two have no `default.xex`, and one Games-on-Demand image cannot be read). Each was checked with
`recompile-project <path> --check 120`.

"Frames" is what the title presented in 120 s. The check's ceiling is about 6,600 to 7,200 frames (60 a second), so 6,600 is what a
title that ran the whole check shows. The results are those of the runtime of that date.

**47 of the 51 recompilable titles ran 120 s with no stop** in the sweep, and 36 of them presented all 6,600 frames. 4 stopped.
The sweep ran before Joy Ride Turbo's last fixes, which were checked by hand. The sweep before it, on 2026-11-15, had 40.

Three titles were also tried on their own:

- **Tetris Splash** was seen playing in October 2026 on the first pipeline: the XBLA splash, the title screen, the menus and a
  Marathon game with sound (2026-10-22). Its package is gone from the build machine, so it cannot be run again.
- **Up** was seen playing from the legal screen through the first biplane level at 60 frames a second, and recompiles with 29,618 functions
  and 461 switch tables (2026-11-28).
- **Minecraft Xbox 360 Edition** ran 35,400 frames in 600 s with no stop (2026-11-15, XenonRecomp's output). It idles at its menu without input.

The results are in four groups, 51 recompilable titles in all. A title in the first group ran the whole check.

<details>
<summary>Every title and its result, in four groups (sweep of 2026-11-18)</summary>

**6,600 frames, no stop** (36 titles)

| Title | Frames in 120 s |
|---|---:|
| Geometry Wars Evolved | 6,600 |
| Feeding Frenzy | 6,600 |
| UNO | 6,600 |
| Street Fighter II' HF | 6,600 |
| LUMINES LIVE! | 6,600 |
| Assault Heroes | 6,600 |
| PAC-MAN | 6,600 |
| 3D Ultra Minigolf | 6,600 |
| TMNT 1989 | 6,600 |
| Super Street Fighter II Turbo HD | 6,600 |
| Vigilante 8 Arcade | 6,600 |
| Castle Crashers | 6,600 |
| Bejeweled 3 | 6,600 |
| Minecraft | 6,600 |
| Hexic HD | 6,600 |
| Marble Blast Ultra | 6,600 |
| the EA disc title 45410806 | 6,600 |
| Bomberman LIVE | 6,600 |
| DIG DUG | 6,600 |
| Ecco the Dolphin | 6,600 |
| GALAGA | 6,600 |
| MS.PAC-MAN | 6,600 |
| Centipede & Millipede | 6,600 |
| PAC-MAN CE | 6,600 |
| PAC-MAN CE DX | 6,600 |
| NEW RALLY-X | 6,600 |
| REAL STEEL | 6,600 |
| Rock Band Blitz | 6,600 |
| SpongeBob UnderPants! | 6,600 |
| Tempest | 6,600 |
| TRON | 6,600 |
| Trials HD | 6,600 |
| UNO RUSH | 6,600 |
| Zuma | 6,600 |
| Modern Warfare 3 | 6,600 |
| Defender | 6,600 |

**5,400 to 6,000 frames, no stop**

| Title | Frames in 120 s |
|---|---:|
| WALL-E Demo | 5,400 |
| Doritos Crash Course | 6,000 |
| Top Spin 2 Wimbledon Demo | 6,000 |

**Runs, fewer frames, no stop**

| Title | Frames in 120 s | Note |
|---|---:|---|
| Forza Motorsport 4 | 4,800 | The intro video plays |
| Monopoly PLUS | 4,800 | — |
| Happy Wars | 3,000 | A 15-minute build |
| Cloning Clyde | 3,000 | — |
| Catherine Demo | 3,000 | — |
| Joy Ride Turbo | 2,700 | And more after its last fixes |
| Small Arms | 2,400 | — |
| Left 4 Dead 2 Demo | 2,400 | The engine DLLs load and the intro movie plays |

**Stops**

| Title | Frames in 120 s |
|---|---:|
| Heavy Weapon | 5 |
| Terraria | 0 |
| PAC-MAN MUSEUM | 0 |
| The Games-on-Demand title 423607D1 | 0 |

</details>

What stops the four:

- **Heavy Weapon** reads a null object that a loader thread should have made. That thread waits for audio that never decodes
  (a WMA Pro frame with its channel-transform bit set). It is a runtime gap, not a translation fault.
- **Terraria** cannot go further statically. The .NET Compact Framework compiles managed code to PowerPC at run time, and a
  recompiler never sees that code. Its other modules (`HostLoader.dll`, `RuntimeHost.xex`, `NetCFUserMode.dll`) do load and run.
- **PAC-MAN MUSEUM** makes an indirect call to 0x821BED60, where no translated function starts (the call is at 0x821BFDBC). It is
  open, and it is a function-discovery gap.
- **Title 423607D1** gets past its first stop (a thread-name exception) and then stops at a content-package open it cannot serve.

### Gaps that affect the translator

Most stops over the five rounds were the runtime's (kernel behaviour, graphics formats, audio). Those that touch the translation:

| Gap | Titles | State |
|---|---|---|
| A second recompiled module (`XexLoadImage` of another module) | Terraria, Left 4 Dead 2, Forza 4 | Fixed: every PowerPC module in the folder is translated and linked |
| `.pdata` with zero entries (450,000 empty functions, no link) | Small Arms, Happy Wars | Fixed in function discovery |
| A function the discovery misses (indirect call to nowhere) | PAC-MAN MUSEUM | Open |
| Code generated at run time (a JIT) | Terraria | Cannot be translated ahead of time |
| A stack-start difference for thread entries | UNO, WALL-E, Top Spin 2 | Fixed in the runtime |

## Limits

> [!WARNING]
> No title has been played for long on a controller on the p-code translation. A headless run does not press buttons, so
> "runs" means "runs the check", not "is fun". No title has been run since 2026-12-06.

- Games that generate code at run time cannot be translated ahead of time.
- Building a large title is slow: a 40-minute build was seen for the largest, and Happy Wars took 15 minutes after the empty-entry
  fix. The first run of a title compiles its shaders; later runs read the shader cache.
- The runtime's own gaps (some graphics formats, audio decoding for a few titles) decide how far some titles go. They are the
  runtime's to fix (`Subsystems/Xbox360/src/xbox360/runtime`).
- The numbers above are those of 2026-11-18 and were not measured again. Function counts are not listed: they change with
  every discovery fix (Minecraft: 43,128 in the latest run).

The full record, as of 3.0.0: [RECOMPILE_STATUS.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/RECOMPILE_STATUS.md).
