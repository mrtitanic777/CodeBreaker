[Documentation](../README.md) / [Xbox 360](README.md) / Runtime

# Xbox 360 runtime engine

> [!NOTE]
> State on 2026-12-08: the runtime is in `subsystems/Xbox360/src/xbox360/runtime` (contract version 3), in the repository and the download. Phases 1 to
> 4 are done (2026-12-04 and 2026-12-05). Phases 5 to 7 are open. The licence audit behind it is not in the repository, and it
> classified files from their header comments only (no history shows who wrote what). Many files name what they followed; 200 of
> 267 do not. Authorship before 2026-12-04 is not recorded.

CodeBreaker turns an Xbox 360 game into a C++ project. To *run*, that project needs a runtime: the code that stands in for
the console's kernel, its system software (XAM), its graphics chip, its sound chip, its controllers, its storage and Xbox
LIVE. It ships in CodeBreaker (`subsystems/Xbox360/src/xbox360/runtime`, 2.1) and in the download.

This page says how everyone can run a game, with no Microsoft material shipped. It has three parts:

1. **The runtime contract.** What any runtime must provide so that CodeBreaker's projects build and run on it. Written down,
   versioned, and checked, so that more than one runtime can plug in.
2. **The engine.** A full runtime shipped inside CodeBreaker, built from a cleaned runtime.
3. **The XDK converter.** A command that reads the user's own Xbox 360 SDK and makes, on the user's machine only, the
   Microsoft-owned facts the runtime needs. Clean-room tables cover users without the SDK.

## At a glance

| Question | Answer |
|---|---|
| What works today | `recompile-project` writes a game's C++ project, and `--build` builds it against `subsystems/Xbox360/src/xbox360/runtime` |
| What this adds | A written contract, a runtime in `subsystems/Xbox360/src/xbox360/runtime`, and `codebreaker xbox sdk-import` |
| Where Microsoft material comes from | Only the user's own files: their SDK, their console's files, their game. Never the repo or a release |
| What the audit found | No copied SDK headers. 2 files hold Microsoft key bytes. 1 sentence quotes the SDK docs. 3 third-party files with known licences |
| Decided (2026-12-04) | The full runtime ships in CodeBreaker. The LIVE server is not in CodeBreaker; only its client is |

**Jump to:** [How a game runs](#how-a-game-runs-today) · [The contract](#1-the-runtime-contract) · [The engine](#2-the-engine) ·
[The converter](#3-the-xdk-converter) · [Where each fact comes from](#where-each-fact-comes-from) · [Phases](#phases) ·
[Decided](#decided)

## How a game runs today

A recompiled game is not emulated. Its PowerPC code became C++ ahead of time, so it runs as an ordinary Windows program. What
it cannot do by itself is anything it used to ask the console for: "make a thread", "open a file", "draw this", "is a
controller plugged in?". On the console those are calls into two system programs, the kernel (`xboxkrnl.exe`) and XAM
(`xam.xex`). The game calls them by number: each import is a library name and an ordinal, such as `xam.xex #530`.

The runtime answers those calls. It is HLE ("high-level emulation"): it does not run Microsoft's kernel, it writes each
export again, by hand, from what the export is known to do.

```text
your game (default.xex)
  -> codebreaker recompile-project            CodeBreaker: the p-code translator
       Converted/<name>/src/ppc_*.cpp          the game's code as C++
       Converted/<name>/src/module_info.cpp    describes the game's image to the runtime
       Converted/<name>/CMakeLists.txt         include(${xbox360_runtime}/x360.cmake); x360_title(...)
  -> Build-<name>.bat                          clang-cl + Ninja
       links the game's C++ with the runtime   kernel + XAM + GPU + audio + input + storage + LIVE
  -> build/<name>.exe assets\                  plays; log in assets\<name>.log
```

The code that writes the project is `subsystems/Recompile/src/x360project.cpp` (`scaffold`, `cmake_source`, `module_info_source`,
`build`, `check`), driven by `subsystems/Recompile/src/project.cpp` (the `recompile-project` command) and set up by
`subsystems/Recompile/src/command.cpp` (it reads the setting `xbox360_runtime`).

## 1. The runtime contract

A runtime is a folder. The setting `xbox360_runtime` names it. Everything below is what that folder must provide. It is
derived from what CodeBreaker writes today and from what the first runtime does with it, so that runtime met contract
version 1 as it stands.

### 1.1 The build interface: `x360.cmake`

| Item | What it must be |
|---|---|
| File | `<runtime>/x360.cmake`. Its absence is what `x360project::runtime_problem` reports today |
| Inputs set before `include` | `X360_RUNTIME_DIR` (the runtime's folder) and `X360_CODEBREAKER` (CodeBreaker's checkout: the runtime reads SIMDe from its `thirdparty/Bundled/simde`, and may read the XEX reader and `config/knowledge/xbox360/ordinals.json` from it). `ppc_context.h` is the runtime's own `ppc_shared/ppc_context.h` (in CodeBreaker, `subsystems/Xbox360/src/xbox360/runtime/ppc_shared`) |
| Function | `x360_title(<target> <library dir> <module_info.cpp>)` |
| `<library dir>` | `src/ppc/` with the translator's `ppc_*.cpp`, `ppc_config.h`, `ppc_context.h` and `ppc_func_mapping.cpp` |
| Extra modules | `src/modules/<key>/ppc/` (same files) and `src/modules/<key>/module_info.cpp`, one per extra PowerPC module the game ships (`HostLoader.dll`, `tier0_360.dll`). Their fixed symbols carry the suffix `_<key>` |
| Output | `build/<target>.exe`, a Windows program that takes the game's folder (`assets\`) as its one argument |
| Compiler | Clang (clang-cl). The generated code uses Clang builtins. This is the one place CodeBreaker's "any modern compiler" rule does not reach today |
| Version | `set(X360_CONTRACT <n>)` in `x360.cmake`; a runtime that states none is version 1. The generated `CMakeLists.txt` checks it after the `include`, and `recompile-project --build`/`--check` check it before they start (`x360project::runtime_problem`); both stop with a clear message on another version. CodeBreaker's version is `x360project::kRuntimeContract` |

### 1.2 The code interface

| Item | What it must be |
|---|---|
| `modules.h` | Declares `modules::RecompiledModule` with exactly these fields in this order: `name`, `imageBase`, `imageSize`, `codeBase`, `codeSize`, `mappings`, `saveGprLr14`, `path`, `extras`. `module_info.cpp` fills it as aggregate initialisation, so the order is part of the contract |
| `g_titleModule` | The runtime finds the game through this symbol. Extra modules are `g_module_<key>`, listed in the game's `extras` |
| Register settings | The runtime is compiled with the game's `PPC_CONFIG_*` lines (they change the layout of `PPCContext`). `x360.cmake` copies them from the game's `ppc_config.h` |
| Indirect calls | `ppc_lookup.h`, force-included, defines `PPC_LOOKUP_FUNC`: one call table for every module in the process |
| Imports | For every import of every module, a function `__imp__<Name>` with the translator's signature `void(PPCContext& ctx, uint8_t* base)`. Arguments arrive in `ctx.r3`..`r10` (`f1`.. for floats), the result goes in `ctx.r3`, exactly as the PowerPC calling convention has it |
| Names | Taken from the ordinal table (`config/knowledge/xbox360/ordinals.json`: 859 `xboxkrnl.exe` and 1,393 `xam.xex` names). An ordinal with no name is `__imp__<lib>_Ordinal_<n>` |
| Unimplemented imports | Must still link: the runtime generates a stub that reports the call (`tools/gen_import_stubs.cmake`) |
| Guest memory | The game's 32-bit address space, big-endian, reached from `base`. Version 1: the game's image is loaded from `assets\default.xex` at run time and must match `imageBase`/`imageSize`. Version 2 reads no XEX (2.5) |

### 1.3 The run interface (what `--check` reads)

`recompile-project --check` runs the program with `CB_HEADLESS=1`, `CB_WATCHDOG=20` and `CB_CONTINUE_UNIMPLEMENTED=1` and
reads `assets\<name>.log` (`x360project::read_log`). A runtime must write these lines:

| Line | Meaning |
|---|---|
| `GPU: frame <n>` | A frame was presented (the largest `n` is the count) |
| `UNIMPLEMENTED IMPORT <Name>` | The game called an import the runtime does not have |
| `FATAL: <message>` | The run stopped, and why |
| `no frame presented for <s> s after frame <m>` | The watchdog fired |

### 1.4 What a runtime has to stand in for

The contract says *what* must be answered, not *how*. Every runtime needs these parts. The last column is what CodeBreaker's runtime has
today (800 of the 2,252 named exports are written; the rest are reporting stubs).

| Part | What the game expects | CodeBreaker's runtime |
|---|---|---|
| Kernel (`xboxkrnl`) | Threads, waits, events, APCs and DPCs, timers, memory (virtual and physical), files and devices, XEX and module loading, crypto (`XeCrypt*`), video mode (`Vd*`), printf family, exceptions | `kernel/xboxkrnl_*.cpp`, `thread.cpp`, `objects.cpp`, `exceptions.cpp` |
| XAM | Users, sign-in, profiles and settings, achievements, content packages and saves, the system UI calls (`XamShow*UI`), notifications, input, networking (`NetDll_*`, `XNet*`), LIVE (sessions, stats, matchmaking, storage, voice, parties) | `kernel/xam_*.cpp` |
| GPU (Xenos) | Registers through MMIO at `0x7FC80000`, a PM4 ring buffer, shader microcode, EDRAM render targets and resolves, tiled textures, swaps | `gpu/`: Direct3D 12, microcode to HLSL, EDRAM output merger |
| Audio | XMA contexts in guest memory decoded by "hardware", XAudio's render driver, host output | `audio/`: APU, XMA (WMA Pro) decoder, WASAPI output |
| Input | XInput-shaped state per user, vibration | `input.cpp`: XInput, keyboard and mouse; `runtime/pads`: other controllers |
| Storage | `game:` (the game's folder), the hard drive, save content as STFS packages, profiles | `vfs.cpp`, `kernel/stfs_mount.cpp`, `kernel/profile_*.cpp`, `runtime/stfs` |
| Networking / LIVE | Sockets, the system link, LIVE services | `kernel/xam_net.cpp` etc. over `runtime/live`, a client of a LIVE server that is not part of CodeBreaker |
| System UI | The Guide, message boxes, the keyboard, sign-in | `runtime/xui` and `runtime/guide`, drawing the XUI assets of the user's own system update |

### 1.5 What stays outside the contract

The contract is the boundary CodeBreaker checks, not the runtime's inner design. A runtime may run games under a different
host (the owner's also builds `<target>.title.dll` for the Native Dashboard's process); it may use other switches (`CB_*`
environment variables); it may implement the GPU on another API. None of that is CodeBreaker's business.

## 2. The engine

### 2.1 Where it lives

`subsystems/Xbox360/src/xbox360/runtime/`, inside the one Xbox 360 home that [the engine page](README.md) (design point 1) already plans:

```text
subsystems/Xbox360/src/xbox360/runtime/                 the runtime a converted game links (as it is today)
  x360.cmake                           the contract (version 3): x360_title(), the shared runtime build
  runtime_lib/                         the runtime as one static library, built once per register settings and compiler
  src/                                 kernel/ (xboxkrnl, XAM), gpu/ (Xenos on D3D12), audio/ (XMA), input, memory, modules,
                                       xex.cpp (the module-image loader), main.cpp (the title host)
  ppc_shared/                          the indirect-call table every recompiled module shares
  system/                              xui/ guide/ (the system UI, assets from the user's system update), live/ (the client
                                       only), stfs/, pads/, transition/
  tools/Scripts/src/                               gen_import_stubs.cmake, gen_ordinal_names.cmake (cmake -P: no Python)
  test/                                xex_image_test (the module-image reader against the xex engine's basefile)
```

Its build output goes to `build/x360-runtime/runtime-<key>` in CodeBreaker's checkout (`X360_BUILD_ROOT`), never into the
source tree.

**How it fits the layering.** The runtime is not part of `codebreaker.exe`. It is a library built into each game by
`x360.cmake`, with clang-cl, in the game's own build. So:

- In `app/layers_test.cpp`, `xbox360/runtime` gets its own row at the top, beside `app`, `ui` and `sdk` (like the L2
  special case in `area_of`, a path rule maps `xbox360/runtime/` to the area `runtime`). Nothing in CodeBreaker may include
  it. It may include down: `formats/xbox` (STFS, XDBF, XUR, XZP), `formats/xex` and `core`.
- In `src/CMakeLists.txt` the runtime's sources are not part of any CodeBreaker library. Only its unit tests that need no game
  (kernel objects, the shader translator, the XMA decoder, STFS, XUR) join the
  normal test build, behind the same Clang check.
- The setting `xbox360_runtime` stays. Unset, CodeBreaker uses `subsystems/Xbox360/src/xbox360/runtime` in its checkout
  (`x360project::choose_runtime`). Pointing it elsewhere (another runtime) keeps working: that is what the contract
  is for.

### 2.2 History: how the runtime was prepared

The engine started on 2026-12-04 as a cleaned copy of a runtime kept outside CodeBreaker (271 files, 122,148 lines). It was
decided that day that it goes public, whole. The clean-up list of that time:

| Clean-up | Files | Why |
|---|---|---|
| Reword one XDK documentation sentence | `kernel/xam_avatar.cpp` | Verbatim SDK text |
| Key bytes: keep, listed in [XEX files](xex.md) beside the XEX AES keys under the long-public-keys rule | `kernel/xboxkrnl_crypt.cpp` (PIRS public key), `kernel/profile_store.cpp` (Account keys) | Microsoft key material (decided: keep) |
| Add Xenia and Nexia360 (BSD-3) to `NOTICE` | the 56 class-B files | Behaviour and layouts read from them |
| Keep the FFmpeg-derived codebooks as their own file with their notice and `COPYING.LGPL-2.1` | `audio/wmapro_tables.inc` | LGPL-2.1+ (decided: keep; the user builds the game from source, which meets the LGPL's relinking terms) |
| Use CodeBreaker's one `nlohmann/json` | `live/third_party/nlohmann` | One copy of each library |
| Read the SDK path from `xbox360_sdk`, not a fixed path | `xui/xui_tests.cpp` | Independent work folders |
| Python tools become C++ | `gen_import_stubs.py`, `gen_ordinal_names.py`, live and STFS test scripts | Python is retired in CodeBreaker |
| One STFS reader | `runtime/stfs` vs `formats/xbox/stfs` | One engine per job; check every caller first (the runtime's also mounts and writes) |
| One XEX reader | the runtime already uses `formats/xex` | — |
| Leave every server behind | The older Python LIVE server and the current one | The LIVE server is not in CodeBreaker, always (Decided, 3) |
| The runtime's README names `system/`, which is now `../runtime` | README | Out of date |
| Similarity check of class-B files against a Xenia Canary checkout | GPU and kernel | No history exists to prove provenance |

### 2.3 Gaps against a complete runtime

What CodeBreaker's runtime does not do yet, from its own "not implemented" reports, its README and the stub list. A GPU case a
game uses is logged once with specifics (`GPU: not implemented, left out: ...`) and left out: that draw, resolve, PM4 packet or
overlay, a shader that does not translate (its draws), a sampler or blend setting (the nearest defined one), a front buffer it
cannot read (shown as the usual `k_8_8_8_8` one). `CB_GPU_STRICT=1` stops the run there instead, for development. The other
gaps still stop the run with specifics, so a game says what it needs.

| Area | Gap |
|---|---|
| Kernel / XAM | About 1,450 named exports are stubs. Most games need a few dozen of them; the list grows game by game (`--check` prints each one) |
| GPU: textures | Implemented: 2D `k_8`, `k_8_8`, `k_8_8_8_8`, `k_16_16`, packed 16-bit, DXT, `k_24_8`, the float formats. Missing: every other format (for example the `k_2_10_10_10` and `k_10_11_11` families and the newer block formats); anything else is logged with its name and samples a 1x1 magenta placeholder |
| GPU: resolves | 3D destinations, formats below or above 32 bits a pixel, float packs, some endian modes |
| GPU: present | Front-buffer formats other than `k_8_8_8_8` and `k_2_10_10_10` |
| GPU: draws | Some primitive types and tessellation modes, memexport, vertex textures in some cases, a few PM4 packets |
| Audio | Formats of the system UI's sounds other than the common ones; XMA edge cases only checked against the SDK's decoder locally |
| Input | Kinect (NUI), the chatpad, guitars and other peripherals reported as absent |
| LIVE | Online play needs a server; no server ships, so a build is offline unless the user names a server in `console_settings.ini` (`liveServer`, empty by default in public builds) |
| System UI | Needs the user's system update for its XUI assets; with none, a plain fallback UI is still to be written |
| Without user files | Done 2026-12-05 for the tables: the language, country, country-feature and URI tables are clean-room (`runtime/tables/`), and the module image of `xam.xex` is optional. What still comes only from it: the Xbox LIVE schema (none: LIVE stays off), the default pictures (`XamGetDefaultImage` fails as for a missing one), the `xam.xex` resource sections and the Unicode sort weights (code-point order without them) |

### 2.4 Running with nothing of Microsoft's

The runtime must start with only the user's game. What it reads from Microsoft's files today becomes optional:

| Today | With the engine |
|---|---|
| Tables read out of the user's `xam.xex` (`kernel::XamImage`) | Clean-room tables in `runtime/tables/` (done 2026-12-05: `locale.h`, `uri.h`), checked against the SDK converter's output where it has them. The runtime reads no XEX, the system's included (2.5). `kernel::XamImage` is optional: without the module image it is empty and each user falls back (2.3) |
| XUI scenes, skins and fonts from the user's system update | A small own fallback UI (message box, keyboard, sign-in) drawn with own assets |
| Console keyvault for signing CON saves | Unchanged: optional, user's own, read in place. Without it, saves are written unsigned, as today |
| Account keys, PIRS key | Kept in the source (decided) |

### 2.5 No XEX at run time: the game is part of the exe (contract version 3)

Decided by the owner on 2026-12-04: a recompiled game is a real native program, one exe. It has no XEX loader and never reads
an XEX file, the game's or the console's, and it needs no file beside it but the game's own media. Every game is recompiled.
CodeBreaker reads the game's XEX once, when it converts the game, and writes everything the runtime needs from it into the
project's source, so it is compiled into the exe:

How it is done: each module's `module_info.cpp` (the title's in `src/`, each other module's in `src/modules/<key>/`) carries
its image as a `xex::Image` (the runtime's `subsystems/Xbox360/src/xbox360/runtime/src/xex.h`): the fields and the import and export tables written out as C++, and
the decoded image and the XEX header compiled in from `image.bin` and `header.bin` beside it with `#embed` (Clang). The runtime
only copies the image into guest memory (`subsystems/Xbox360/src/xbox360/runtime/src/xex.cpp`). No XEX parsing, decryption or decompression is
left in the runtime.

| What the runtime read from `default.xex` | Where it comes from in version 3 |
|---|---|
| The decoded image (code bytes, data, resources) | `image.bin`, compiled into the exe |
| Image base and size, entry point, default stack size, title ID, TLS | The `xex::Image` fields in `module_info.cpp` |
| Import records (library, ordinal, slot, thunk) | Merged by (library, ordinal) at conversion, written out as a table |
| The export table (modules that export) | Read at conversion, written out as a table |
| The XEX header the guest reads in memory (its loader entry's `XexHeaderBase`, `RtlImageXexHeaderField`, `XexGetModuleSection`, the resources) | `header.bin`, compiled in; the runtime copies it into guest memory as before, never parses it |
| The title's other modules (`HostLoader.dll`, ...) | Each one's own `module_info.cpp`, `image.bin` and `header.bin`, linked into the same exe |
| The user's `xam.xex` and `huduiskin.xex` data | Module image files (`.x3m`, `drivers/Formats.Xbox/include/formats/x360_module_image.hpp`) the user writes from their own system update (`codebreaker x360-image`), optional: XAM's tables are clean-room (2.4); only its blobs (schema, resources, sort weights) still come from there |

The exe finds the game's files in `assets\` (no XEX there). Version 2 (a few hours on 2026-12-04) put the module images in
files beside the program instead; version 3 compiles them in. This changed the code interface (1.2), so CodeBreaker writes
version-3 projects, the runtime in `subsystems/Xbox360/src/xbox360/runtime` states `set(X360_CONTRACT 3)`, and a runtime for another version is
refused with a clear message.

The recompiler's *input* stays the game as it comes (its XEX, package or disc). The tests make a small XEX of their own for that
input, so they need no game and no Microsoft file; no program a user runs ever reads it.

### 2.6 Tests

| Test | Needs | Runs in |
|---|---|---|
| Kernel objects, waits, timers, memory (`kernel_tests`) | nothing | the normal gate |
| Shader translator, output merger, resolves, textures (`CB_SHADER_TEST=1/2`) | a D3D12 GPU (WARP in CI) | the gate on Windows |
| Texture layouts against the SDK's XG library | the user's SDK (converter output) | local only, skipped with a message |
| XMA against the SDK's own decoder | the user's SDK | local only |
| XUR / XUI against the SDK's `xui2bin` | the user's SDK | local only |
| STFS read, write, sign (made-up key) | nothing | the gate |
| LIVE client against the server | A server the owner builds locally | The owner's machine only, never CI (no server ships) |
| Contract test: a made-up title (`formats/xex_test_image.hpp`: a PowerPC program and its XEX written byte by byte, no Microsoft code) converted by `recompile-project`, built against the runtime and run headless: it calls its kernel import and its main thread returns 42 (`recompile.x360.a_made_up_title_builds_and_runs_against_the_runtime`) | the runtime, clang-cl | the slow tests (`CB_SLOW_TESTS=1`); the gate once the runtime is in CodeBreaker |
| Real games (Minecraft, Up, PAC-MAN): frames in 60 s, no new unimplemented imports | The owner's games | The owner's machine, at milestones |

### 2.7 The platform layer (toward NexiaOS)

A game's exe asks the system it runs on for things through one header, `subsystems/Xbox360/src/xbox360/runtime/src/platform/platform.h`: plain
C++ types, no system ones. Windows is its first implementation (`subsystems/Xbox360/src/xbox360/runtime/src/platform/win32/`); another host (NexiaOS first, Linux
after it) implements the same functions and the kernel, XAM, the GPU and the rest do not change. It follows the Native
dashboard's plan (`Dashboard/Native/docs/nexiaos_backend.md`, stage 2: `core/platform/platform.h`), which the runtime's NexiaOS
port shares: Native already draws on the CPU (its software `mini11`) and plays its sound through one mixed stream, which is
what a NexiaOS host offers first.

What is behind it, slice by slice:

| Slice | What | State |
|---|---|---|
| 1 | The program (its path, the fatal box, the console, environment, priority, ending the process), time (ticks, the counter, FILETIME, the time zone, the 24-hour clock, the 1 ms timer), guest memory (the 4 GiB space, the three physical windows and the call table as one reservation of regions; commit, protect, query), faults (one handler type for access violations, guard pages, single steps; the host stack of a fatal report), threads (start, suspend, resume, join, priority), random bytes | Done 2026-12-04: `memory.cpp`, `write_tracking.cpp`, `audio/mmio_trap.cpp`, `main.cpp`, `log.cpp`, the kernel's threads, timers, time stamp bundle and time zone settings |
| 2 | Files and volumes: open, read and write at an offset, size, times and attributes, delete on close, rename, stat; disk space, a volume's root, label and serial, the machine's storage volumes (USB or not) | Done 2026-12-04: `kernel/xboxkrnl_io.cpp`, `storage.cpp`, `stfs_mount.cpp`, `xam_content.cpp` |
| 3 | Hashing and ciphers in plain C++, as Native did: no BCrypt. `subsystems/Xbox360/src/xbox360/runtime/src/crypto/crypto.h`: SHA-1, MD5, HMAC-SHA1 and HMAC-MD5, AES (128, 192, 256), DES and 3DES, RSA's modular exponentiation (Montgomery); checked against FIPS / RFC vectors and, on random inputs, against Windows' own | Done 2026-12-05: `kernel/xboxkrnl_crypt.cpp`, `xboxkrnl_crypt_ciphers.cpp`, `xboxkrnl_system.cpp`, `profile_store.cpp`, `console_keyvault.cpp`, `game_import.cpp`, `xam_net.cpp` (random bytes come from the platform) |
| 4 | Controllers and sound out, as Native's `platform::ReadPad` / `StartAudio`: a pad read with the Guide button and rumble (XInput on Windows, empty slots asked twice a second), and one float stream the platform's thread pulls at 48 kHz in the device's speaker layout (WASAPI on Windows); the 5.1 queue, its fold-down onto the device's speakers and the clock steering stay the runtime's | Done 2026-12-05: `input.cpp`, `audio/host_output.cpp`. The keyboard-and-mouse controller moved with the window (slice 6) |
| 5 | The network: the console side's sockets (`kernel/xam_net.cpp`, `xboxkrnl_nic.cpp`) through `platform::net`, Native's API. The LIVE client (`system/live`) is the PC's own service code and keeps its own sockets, as in Native | Done 2026-12-05: `platform::net` (the primary adapter, name lookup, TCP / UDP sockets, select, a ping; host byte order, Winsock's error and option numbers) in `platform/win32/net_win32.cpp`; `kernel/xam_net.cpp`, `xboxkrnl_nic.cpp` (the router: DNS servers from the primary adapter, ICMP echo through `Ping`), `xam_titleserver_core.cpp`, `input_mirror.cpp` |
| 6 | The window and the picture: a window, its keys, and a present of a CPU frame; Direct3D 12 stays the Windows GPU backend, and a NexiaOS host draws with a software Xenos renderer first (the far end, as Native's software `mini11` was for its dashboards) | Done 2026-12-05 for the window: `platform::window` (open, child of a host's window, events for keys with Windows' key numbers, characters, mouse buttons, the wheel, raw motion, resize, paint, close; full screen, mouse capture, wake, `PresentPixels` for a CPU frame) in `platform/win32/window_win32.cpp`; `gpu/presenter.cpp` keeps only Direct3D 12 (the swap chain on `NativeHandle`), `input.cpp` takes events. The software Xenos renderer is still to come |
| — | Stay Windows-only, on purpose: the debugging tools (`kernel/profiler.cpp` samples threads, `kernel/watchpoint.cpp` sets debug registers), the system UI's WIC image decoding until slice 6 brings a decoder of its own, and the Native-dashboard window handoff (`system/transition`) | — |

The build picks one host's files (`runtime_lib/CMakeLists.txt`: `src/platform/win32/` only on Windows). The test of each slice
is the same as for any runtime change: the made-up title and the owner's games run as before.

## 3. The XDK converter

### 3.1 What it is

A command, `codebreaker xbox sdk-import` (`x360-sdk-import`, `subsystems/Recompile/src/sdk_import.cpp`; done 2026-12-05), that reads
the Xbox 360 SDK the user installed (`--sdk`, else the existing setting `xbox360_sdk`, found by
`config/tools/xbox360_sdk.json` through `%XEDK%` or `Program Files\Microsoft Xbox 360 SDK`) and writes generated tables into
the user's state folder (not the checkout, not a release): `<state>/xbox360/sdk-<version>/` (`--out` for another place).

It writes four files: `manifest.json` (the SDK version, the counts, the fingerprint), `exports.json` (module, ordinal, name),
`constants.json` (name, value) and `structs.json` (name, size, alignment, field offsets). Its readers are its own: a COFF
archive reader for the import libraries (only the import-by-number members), and a small C preprocessor and declaration
reader for the headers, with the console compiler's macros (`_XBOX`, `_M_PPCBE`, no `__cplusplus`), `#pragma pack`, MSVC
bit-field units and unions; a record it cannot size is left out. On the reference SDK 21256 it reads 2,388 ordinals of 3
modules, about 12,500 constants and 1,570 structures in under two seconds; with nothing changed it does not read again.

Rules:

- It reads; it never copies a header, a library or a tool into CodeBreaker. Its output holds facts in CodeBreaker's own
  format, never Microsoft's text.
- Its output carries the SDK version (21256 for the reference SDK) and a hash of the files it read, so a rebuild knows when
  to run again (cache on real inputs).
- With no SDK, it says so and stops; everything else keeps working on the clean-room tables.

Done so far of 3.2: the export ordinals, the structure layouts and the constants. The prototypes, the Xenos enums, and the
reference cases run through the SDK's tools are still to come.

### 3.2 What it generates, and from where

| Output | Read from (in the user's SDK) | Used by |
|---|---|---|
| Export names and ordinals of `xboxkrnl.exe` | `lib\xbox\xboxkrnl.lib` (an import library: each `__imp_<Name>` with its ordinal) | Import stubs, the ordinal table check |
| Export names and ordinals of `xam.xex` | `lib\xbox\xapilib.lib` and the other import libraries that carry `__imp_Xam*`, `__imp_NetDll_*` | Same |
| Prototypes of the public exports (argument count, types, which are pointers, wide or narrow strings) | `include\xbox\xbox.h`, `xam.h`, `xonline.h`, `xparty.h`, `xhv2.h`, `xmp.h`, `xbdm.h` | The import tracer (`CB_TRACE_IMPORTS` prints arguments by type), stub generation, decompiler names |
| Structure sizes and field offsets (`XCONTENT_DATA`, `XUSER_PROFILE_SETTING`, `XOVERLAPPED`, `XINPUT_STATE`, `XNADDR`, `XSESSION_INFO`, ...) | The same headers, laid out for the console's ABI (big-endian, 4-byte pointers) | A test that every offset the runtime hard-codes matches |
| Constants (error codes, `XN_SYS_*` notifications, `XPROFILE_*` setting IDs, content types, `XC_*` config values) | The same headers | Same check; readable names in logs |
| Xenos enums and formats (`GPUTEXTUREFORMAT_*`, `GPUSURFACEFORMAT`, `D3DFMT_*` encodings, primitive types, register indices) | `include\xbox\d3d9gpu.h`, `d3d9types.h`, `d3d9.h` | GPU logs and the texture-format check |
| Texture layout cases | `lib\win32` XG library, driven by a small generator built with the user's toolchain | The texture-layout test (`tools/xdk_texture_ref`, on the author's machine; not in the repository) |
| XMA reference files | The SDK's `xma2encode.exe` on made-up audio | The XMA decoder test |
| XUI reference scenes | The SDK's `xui2bin` and its `xuimedia` samples and `skin_default` | The XUR reader and writer test |

PC-side SDK tools are only *run* at build or test time on the user's machine; they are never redistributed and never needed
to play.

### 3.3 Clean-room tables (no SDK)

`subsystems/Xbox360/src/xbox360/runtime/tables/` holds the facts a runtime needs, each with where it came from:

| Table | Source | Licence |
|---|---|---|
| Export names by ordinal | `config/knowledge/xbox360/ordinals.json` (community: free60, xkelib, Xenia, XEXLoaderWV) | facts |
| Structure offsets and sizes | Observed in games' and XAM's own code (the runtime's comments already say where), cross-checked with Xenia | facts, BSD-3 cross-check |
| Constants (error codes, notifications, setting IDs) | Observed in titles; Xenia's tables | facts, BSD-3 cross-check |
| Xenos registers, formats, microcode fields | The runtime's own hardware notes, Xenia, freedreno (the Adreno family) | facts, BSD-3/MIT cross-check |
| Tables the runtime read from `xam.xex` today | Re-derived and written as facts: `locale.h` (languages, countries, country features), `uri.h` (XamLaunchURI's schemes) | facts |

Done 2026-12-05: `locale.h`, `uri.h`, `layouts.h` (the sizes and offsets of the 14 structures the runtime shares with titles
and XAM) and `constants.h` (the 52 SDK constants the runtime names). Each header is plain data with no dependency, so the
runtime and CodeBreaker's tests both include it.

Where an SDK is installed (`XEDK` set), `subsystems/Recompile/tests/sdk_tables_test.cpp` compares the clean-room entries with what the
converter reads from it, in place: every constant, every size and offset in `layouts.h`, and every ordinal name of the
knowledge base the SDK also has. A difference is a bug in the table, and the SDK's value wins on the user's machine. On SDK
21256 every constant and layout agrees; of the ordinal names, 1,717 of 1,783 agree and the other 66 are renames of later
system updates or the import libraries' C names (`sprintf` for `RtlSprintf`), so that check allows under 5%.

## Where each fact comes from

| Kind of data | In the repo / release | Generated on the user's machine | From the user's own files |
|---|---|---|---|
| Runtime code | Yes (the owner's, cleaned; class A/B) | | |
| Export names and ordinals | Clean-room table | From the SDK's import libraries | |
| Prototypes, struct layouts, constants | Clean-room facts | From the SDK's headers | |
| Xenos formats and registers | Clean-room facts | From `d3d9gpu.h` | |
| SDK headers, libraries, tools, docs | **Never** | Read and run in place | |
| Microsoft key bytes | The two long-public keys (decided) | | Keyvault, flash + CPU key (optional) |
| `xam.xex`, system update (XUI assets) | **Never** | | Optional, read in place |
| The game | **Never** | | Required |
| `Shared\references\` (copied SDK material) | **Never**, not even read | | |

## Phases

| # | Phase | Proof | Needs |
|---:|---|---|---|
| 1 | This design and the licence audit | The owner's review | — |
| 2 | Contract version 1 in CodeBreaker: `X360_CONTRACT` checked by the generated `CMakeLists.txt`, the contract test on a synthetic title against the runtime of that date | The gate; Minecraft and Up build unchanged | Done 2026-12-04: the version check (`x360project::stated_contract`, `runtime_problem`, the generated `CMakeLists.txt`); the made-up title passes against the owner's private runtime; PAC-MAN Championship Edition converts (6,548 functions), builds and runs on it unchanged |
| 3 | The converter (`codebreaker xbox sdk-import`) and the clean-room tables | Tables equal on the reference SDK 21256; the runtime's hard-coded offsets checked | Done 2026-12-05: the converter (ordinals, constants, layouts); `runtime/tables/` (`locale.h`, `uri.h`, `layouts.h`, `constants.h`) with the SDK comparison test; `xam.xex`'s module image optional. Still to come: prototypes, Xenos enums, the tool-driven reference cases (3.2) |
| 4 | Clean-up of the runtime (2.2), the move into `subsystems/Xbox360/src/xbox360/runtime`, then contract version 3: no XEX at run time, the game compiled into the exe (2.5) | All of 2.6; Minecraft, Up, PAC-MAN frames as before | Moved 2026-12-04 (without the old Python LIVE server, its Python tests and the duplicate nlohmann/json; the build's Python scripts ported to CMake); contract version 3: each module's image compiled into the exe, the runtime reads no XEX |
| 5 | Running with nothing of Microsoft's (2.4) | The synthetic title and one real game with no `xam.xex` and no system update | — |
| 6 | The gaps (2.3), game by game | Each new game's `--check` with no unimplemented import it calls in its first minutes | — |
| 7 | The LIVE client in public builds: off unless a server is named; it speaks the protocol of a server that is not part of CodeBreaker | The live client tests against the private server on the owner's machine | The server never ships |

Each phase lands on its own and is never slower. The Dashboard keeps building from its own copy until the owner moves it onto
CodeBreaker's (the Native Dashboard uses `Shared\runtime` directly).

## Decided

The owner, 2026-12-04:

1. **Publishing the runtime: yes.** The cleaned runtime goes public in CodeBreaker under CodeBreaker's own licence, with the
   third-party notices of the audit.
2. **The whole runtime, not part of it.** CodeBreaker should take a game to a playable program in one go, so every part
   ships, the dashboard parts included.
3. **The LIVE server is not in CodeBreaker, always.** It never ships. The LIVE client ships, off by default; its tests run only
   on the owner's machine.
4. **No XEX at run time.** Ports are native x86 programs with no XEX support; every game is recompiled (2.5).

Left to this design's judgement (the owner left these to it):

5. **Key bytes: kept.** The PIRS public key and the Account keys are long public, like the XEX AES keys CodeBreaker already
   keeps ([the engine page](README.md), "Decided"). They are listed with those keys. No private signing key ships.
6. **The FFmpeg codebooks: kept under LGPL-2.1+**, as a file of their own with their notice and licence text. Every user builds
   the game from source, which meets the LGPL's relinking terms. Replacing them is optional later work, not a blocker.
7. **Clang only: accepted for the runtime** for now. The translators' output uses Clang builtins; removing that is the
   translators' work ([Recompiler](recompiler.md)), not the runtime's.
8. **This page lives at `docs/xbox360/runtime.md`** (moved there when phase 2 started), linked from the engine page, so the
   Xbox 360 pages are in one folder.
