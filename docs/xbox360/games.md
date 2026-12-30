[Documentation](../README.md) / [Xbox 360](README.md) / Games

# Recompiling an Xbox 360 game

This turns a whole Xbox 360 game into C++ that builds into a Windows program. The output keeps the original's behaviour at the
level of registers and memory and is not meant to be read.

Give the window the game's `.xex`, package or disc image, or use `convert`: the game is converted and then compiled, and you are told
whether there is a program to start.

```powershell
codebreaker convert "C:\Games\PAC-MAN CE\default.xex"
```

- The first game also builds the shared runtime, once for all games with the same register settings. A large game can take 40 minutes.
- Cancel while it is compiled and only the compile stops. The project is kept, and its `Build-<name>.bat` goes on from there.
- Without Visual Studio or clang-cl the game is still converted, and you are told what to install. `reports/build.log` has all the
  compiler said.

`recompile-project` does the same for a folder, builds only when asked, and can check the result:

```powershell
codebreaker recompile-project "C:\Games\PAC-MAN CE" --check
```

> [!WARNING]
> **If you downloaded 4.0.0 before it was replaced on 2026-12-24, download it again:** that first one converts a game but cannot build it.

## What you need

- **The title's files**, from a game you own.
- **To build:** Visual Studio with clang-cl, CMake and Ninja (the setting `visual_studio` names the folder). The generated code
  needs Clang.
- **The runtime** ([Runtime](runtime.md)), which comes with CodeBreaker. The setting `xbox360_runtime` can name another (the
  folder with `x360.cmake`). If it is wrong, the title is still converted, and `--build` and `--check` say what is missing.

## The command

```text
codebreaker recompile-project <title> [-o <folder>] [--name N] [--title-files <dir>] [--build] [--check [seconds]]
                              [--runtime x360]
```

`<title>` is a `.xex`, a LIVE or CON package, a disc image, a Games-on-Demand folder, a folder of its files, or a folder holding
one of those. CodeBreaker takes the volume with `default.xex` at its top and unpacks its files into the project's `assets/` once.

| Option | What it does |
|---|---|
| `-o <folder>` | Where to write the project. Default: a [project folder](../development/not-in-repo.md#where-results-go) |
| `--name N` | The project's name |
| `--title-files <dir>` | A folder of the title's files to copy into `assets/` |
| `--build` | Builds the program, four compiles at a time (`Build-<name>.bat` by hand uses `CB_BUILD_JOBS`; it says whether the game was built, and waits for a key unless `NOPAUSE` is set) |
| `--check [seconds]` | Builds, then runs headless for that long (default 60) |
| `--runtime x360` | The only runtime, and the default |

`--check` reports the frames presented, the unimplemented imports the title called (with counts) and what stopped it, and names
the log. The command exits 1 when the conversion or the build fails, when the title stopped, or when it presented no frame. Missing
imports alone do not fail it, so read the report too. (Up to 4.0.0 it exited 0 whatever the run did.)

The project holds `CMakeLists.txt`, `Build-<name>.bat`, `Play-<name>.bat`, `src/ppc/` (the translated functions),
`src/modules/<key>/` (one per further PowerPC module), `assets/` and `reports/`.

Every `.xex` and DLL of PowerPC code in the title's folder is translated, not only `default.xex`. A module that fails is left out
and named in `reports/modules.txt`; resource-only stubs and .NET images are skipped.

Related commands:

- `codebreaker recompile <image or .xex> --all [-o FOLDER]` writes the same program for one image; `--at ADDR [--size N]` writes
  one function. `--check` compiles the output with clang-cl. `--runtime FOLDER` writes the runtime's three headers.
- `codebreaker xenon-recompile <config.toml>` runs the recompiler on a configuration in XenonRecomp's TOML form
  ([Recompiler](recompiler.md#configurations-for-xenon-recompile)). `codebreaker xbox config` writes one for a `.xex`.

## Lessons from real titles

These are about the translator and the analysis; each is handled today.

**Finding the functions** is the hard part: a function that is missed is an indirect call that lands nowhere.

- Some functions are reached only through an address the code builds (C runtime callbacks), and leaf functions can start right
  after a `blr` (Direct3D's device setters). Exports are roots too: a module can have leaf exports that nothing calls and no
  `.pdata` lists. An executable section is code even without the code flag.
- Switch-table labels taken for function starts split functions. An inline jump table ends at the first case after it, not at
  its lowest case: a case can jump back before the table.
- An all-zero `.pdata` entry is not a function, and a zero word between functions is padding (two titles had 450,000 one-word
  "functions").
- A piece split off a function must still run into what follows it, as it does on the console.

**Getting the instructions right:**

- `setjmp` and `longjmp` must be the host's, or `longjmp` returns into a caller with registers it never restored.
- A function that never returns (`bl` to `longjmp`, then padding) looks like a callee that changed `r31`.
- In X-form loads and stores, `rA` = 0 means a literal zero, not `r0`.
- CR, CTR and XER live in the context: a piece entered by a branch reads what its caller set.
- Word divides write the whole 64-bit register, and a zero divisor gives 0 instead of faulting the host.
- A branch to an unknown address goes through the indirect-call table. It must not be dropped.

**Imports, files and launching:**

- The C runtime calls some imports through pointers (`TlsGetValue` hands back `KeTlsGetValue`), so import stubs belong in the
  indirect-call table.
- `assets/` must hold what is on the disc and nothing else: loose files from an earlier port can send a title down a developer path.
- An XEX import-name table can have stray bytes in its padding; it is read at 4-byte-aligned offsets.
- A title that relaunches itself before showing a frame must not loop forever.

**When two translations disagree,** swap function bodies between them in bulk and bisect. A fault that survives swapping every
matching function is at a function boundary, not an instruction.

## How titles run

**2026-11-18, the last sweep of every title, on XenonRecomp's output** (retired 2026-12-06) and the runtime of that date. Each was
checked with `recompile-project <path> --check 120`. "Ran" means the headless check, not a person playing. Of 54 entries, 3 could
not be recompiled. **47 of the 51 others ran 120 s with no stop, and 36 of those presented all 6,600 frames.**

| Result | Titles (frames presented in 120 s) |
|---|---|
| 6,600, no stop (36) | Geometry Wars Evolved, Feeding Frenzy, UNO, Street Fighter II' HF, LUMINES LIVE!, Assault Heroes, PAC-MAN, 3D Ultra Minigolf, TMNT 1989, Super Street Fighter II Turbo HD, Vigilante 8 Arcade, Castle Crashers, Bejeweled 3, Minecraft, Hexic HD, Marble Blast Ultra, the EA disc title 45410806, Bomberman LIVE, DIG DUG, Ecco the Dolphin, GALAGA, MS.PAC-MAN, Centipede & Millipede, PAC-MAN CE, PAC-MAN CE DX, NEW RALLY-X, REAL STEEL, Rock Band Blitz, SpongeBob UnderPants!, Tempest, TRON, Trials HD, UNO RUSH, Zuma, Modern Warfare 3, Defender |
| 5,400 to 6,000, no stop | WALL-E Demo (5,400), Doritos Crash Course (6,000), Top Spin 2 Wimbledon Demo (6,000) |
| Fewer, no stop | Forza Motorsport 4 (4,800, intro video plays), Monopoly PLUS (4,800), Happy Wars (3,000), Cloning Clyde (3,000), Catherine Demo (3,000), Joy Ride Turbo (2,700; more after a later fix checked by hand), Small Arms (2,400), Left 4 Dead 2 Demo (2,400, engine DLLs load and the intro movie plays) |
| Stopped | Heavy Weapon (5), Terraria (0), PAC-MAN MUSEUM (0), the Games-on-Demand title 423607D1 (0) |

The four stops:

- **Heavy Weapon:** a loader thread waits for audio that never decodes (a WMA Pro frame with its channel-transform bit set), so
  an object it should make is null. A runtime gap.
- **Terraria:** the .NET Compact Framework compiles managed code to PowerPC at run time. A static recompiler cannot see that code.
- **PAC-MAN MUSEUM:** an indirect call from 0x821BFDBC to 0x821BED60, where no translated function starts. A function-discovery
  gap, not known to be fixed.
- **423607D1:** stops at a content-package open the runtime cannot serve.

Seen playing:

- **Tetris Splash** (2026-10-22, the first pipeline): splash, menus and a Marathon game with sound.
- **Up:** from the legal screen through the first biplane level at 60 frames a second (2026-11-28: 29,618 functions, 461 switch
  tables).
- **Pacific Rim** (2026-12-24, headless, on today's output): 21,023 functions, 264 switch tables, no instruction left out; built
  in 111 seconds with the runtime already built; 2,400 frames in 60 seconds, no stop and no unimplemented import.
- **MS.PAC-MAN** (2026-12-29, headless, on today's output): 8,802 functions, 129 switch tables, no instruction left out; `convert` took 3 min 14 s on a busy PC to
  the finished program, the runtime already built, and its first picture came 3.4 s after it was started. Played with scripted buttons, from the logo and the menu into a game: Ms. Pac-Man moves, eats
  and scores, the ghosts chase, and a life is lost. 4,200 frames at 59 to 60 a second, no stop. (Before that day's fixes it stopped when a game was started.)
- **Minecraft: Story Mode, Season One, Episode 1** (2026-12-30, headless, on today's output): 42,376 functions. With scripted buttons it goes through the logos and the menu into the
  episode, whose opening plays: 2,700 frames in 98 seconds, about 30 a second in the episode, no stop and no sound frame that does not decode. A later run of 280 seconds reached the
  first dialogue, whose voice lines played at their own speed. Unpacked, converted and built from the package in 2 min 28 s. (Before that day's fixes the
  sound got stuck and the episode stayed black.)
- **Minecraft Xbox 360 Edition** ran 35,400 frames in 600 s with no stop (2026-11-15, XenonRecomp's output). It idles at its menu.

Minecraft and Up also presented 6,600 frames headless on the p-code translator on 2026-11-28, before its output changed.

## Limits

- No title has been played for long by a person on the p-code translator's output. Since 2026-12-06 only Pacific Rim,
  MS.PAC-MAN and Minecraft: Story Mode have been run.
- Games that generate code at run time cannot be translated ahead of time.
- Building a large title is slow (40 minutes was seen; Happy Wars took 15). A title compiles its shaders on the first run and
  reads the cache later.
- How far a title gets depends mostly on the runtime's gaps ([Runtime](runtime.md#22-gaps)).

The older record, as of 3.0.0: [RECOMPILE_STATUS.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/RECOMPILE_STATUS.md).
