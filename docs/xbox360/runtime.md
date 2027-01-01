[Documentation](../README.md) / [Xbox 360](README.md) / Runtime

# The Xbox 360 runtime

A converted game is not emulated: its PowerPC code became C++ ahead of time and runs as an ordinary Windows program. The runtime
answers what the game used to ask the console for, in the kernel (`xboxkrnl.exe`) and system software (`xam.xex`), plus the
graphics chip, sound, controllers, storage and Xbox LIVE. It is high-level emulation: each export is written again by hand from
what it is known to do. It lives in `subsystems/Xbox360/src/xbox360/runtime`, ships with CodeBreaker, and is built into each game
by `x360.cmake`. It is not part of `codebreaker.exe`. Its README lists its source folders and environment switches.

> [!WARNING]
> **If you downloaded 4.0.0 before it was replaced on 2026-12-24, download it again:** that first one converts a game but cannot build it.
> The results on this page are older than that, except where dated.

## 1. The runtime contract

A runtime is a folder, named by the setting `xbox360_runtime` (unset: CodeBreaker's own). The contract is what any runtime must
provide so that CodeBreaker's projects build and run on it. The current version is **3** (`x360project::kRuntimeContract`).

```text
default.xex
  -> codebreaker recompile-project
       src/ppc/ppc_*.cpp       the game's code as C++
       src/module_info.cpp     the game's image and tables, for the runtime
       CMakeLists.txt          include(<runtime>/x360.cmake); x360_title(...)
  -> Build-<name>.bat          clang-cl and Ninja
  -> build/<name>.exe assets\  runs; log in assets\<name>.log
```

The project is written by `subsystems/Recompile/src/x360project.cpp`.

### 1.1 Build interface

| Item | What it must be |
|---|---|
| File | `<runtime>/x360.cmake` |
| Set before `include` | `X360_RUNTIME_DIR` (the runtime's folder) and `X360_CODEBREAKER` (CodeBreaker's folder, for SIMDe and the export names in `config/knowledge/xbox360/ordinals.json`) |
| Function | `x360_title(<target> <library dir> <module_info.cpp>)` |
| `<library dir>` | `src/ppc/`: `ppc_*.cpp`, `ppc_config.h`, `ppc_context.h`, `ppc_func_mapping.cpp` |
| Extra modules | `src/modules/<key>/ppc/` and `src/modules/<key>/module_info.cpp`; their fixed symbols carry the suffix `_<key>` |
| Output | `build/<target>.exe`, taking the game's folder (`assets\`) as its one argument |
| Compiler | Clang (clang-cl): the generated code uses its builtins. This is an exception to "builds with any modern compiler" |
| Version | `set(X360_CONTRACT <n>)`; none means 1. The generated `CMakeLists.txt` and `recompile-project --build`/`--check` stop with a message on another version |

### 1.2 Code interface

| Item | What it must be |
|---|---|
| `modules.h` | `modules::RecompiledModule` with exactly these fields in this order: `name`, `imageBase`, `imageSize`, `codeBase`, `codeSize`, `mappings`, `saveGprLr14`, `path`, `extras` (`module_info.cpp` uses aggregate initialisation) |
| `g_titleModule` | The game, which CodeBreaker's runtime is told of by `title_start.cpp`. Extra modules are `g_module_<key>`, listed in `extras` |
| Register settings | The game's `PPC_CONFIG_*` lines change only its own code: `PPCContext` has every register, so its layout is the same for every game |
| Indirect calls | `ppc_lookup.h`, force-included, defines `PPC_LOOKUP_FUNC`: one call table for all modules |
| Waiting loops | The console's `db16cyc` in a loop that polls is `PPC_SPIN_HINT`, also in `ppc_lookup.h`: after 30 microseconds the thread sleeps until the GPU gets further, 1 ms at most |
| Imports | `__imp__<Name>` with the signature `void(PPCContext& ctx, uint8_t* base)`; arguments in `r3`..`r10` and `f1`.., result in `r3`, as on PowerPC |
| Names | From the ordinal table (859 `xboxkrnl.exe`, 1,393 `xam.xex`); an unnamed ordinal is `__imp__<lib>_Ordinal_<n>` |
| Unimplemented imports | Must still link: stubs that report the call (`tools/gen_import_stubs.cmake`) |
| Guest memory | The game's 32-bit big-endian address space, reached from `base`. The runtime reads no XEX (2.5) |

### 1.3 Run interface

`--check` runs the program with `CB_HEADLESS=1`, `CB_WATCHDOG=20` and `CB_CONTINUE_UNIMPLEMENTED=1` and reads the log:

| Line | Meaning |
|---|---|
| `GPU: frame <n>` | A frame was presented (the largest `n` is the count) |
| `UNIMPLEMENTED IMPORT <Name>` | The game called an import the runtime does not have |
| `FATAL: <message>` | The run stopped, and why |
| `no frame presented for <s> s after frame <m>` | The watchdog fired |

### 1.4 What a runtime stands in for

CodeBreaker's runtime writes about 800 of the 2,252 named exports; the rest are reporting stubs.

| Part | What the game expects | Here |
|---|---|---|
| Kernel | Threads, waits, APCs and DPCs, timers, virtual and physical memory, files and devices, module loading, `XeCrypt*`, video mode, printf, exceptions | `src/kernel/xboxkrnl_*.cpp`, `thread.cpp`, `objects.cpp`, `exceptions.cpp` |
| XAM | Users and sign-in, profiles, achievements, content and saves, system UI, notifications, input, networking, LIVE | `src/kernel/xam_*.cpp` |
| GPU (Xenos) | MMIO registers at `0x7FC80000`, a PM4 ring buffer, shader microcode, EDRAM targets and resolves, tiled textures, swaps | `src/gpu/`: Direct3D 12, microcode to HLSL |
| Audio | XMA contexts decoded "in hardware", XAudio's render driver | `src/audio/`: XMA (WMA Pro) decoder, WASAPI |
| Input | XInput-shaped state and vibration | `src/input.cpp` (XInput, keyboard and mouse), `system/pads` |
| Storage | `game:`, the hard drive, saves as STFS packages, profiles | `src/vfs.cpp`, `src/kernel/stfs_mount.cpp`, `profile_*.cpp`, `system/stfs` |
| Network and LIVE | Sockets, system link, LIVE services | `src/kernel/xam_net.cpp` and others over `system/live`, a client of a server that is not part of CodeBreaker |
| System UI | The Guide, message boxes, keyboard, sign-in | `system/xui` and `system/guide`, drawing the XUI assets of your own system update |

### 1.5 Outside the contract

The contract is the boundary CodeBreaker checks, not the runtime's inner design: it says what must be answered, not how. A
runtime may run games under another host, use other environment switches or draw with another graphics API.

## 2. The engine

### 2.1 Building and layering

The runtime is one DLL for every game, `Xbox360.dll`, which a game's build puts beside its program. A download has it ready-made
(`prebuilt/<march>/`, by `tools/Scripts/src/xbox360_dll.cmd`), so a game's build compiles only the game and its `mods/`. In a checkout the
first game's build makes it in `build/x360-runtime/runtime-<key>` (`X360_BUILD_ROOT`), once per compiler, CPU level and folder.
`X360_MARCH` is `haswell` by default; `x86-64-v2` is for older processors. The program states its game to the DLL before `main`
(`title_start.cpp`: `modules::SetTitle`), and the DLL exports what `X360_API` marks: the kernel and XAM imports, `mods.h` and the log. CodeBreaker's own code never includes the runtime (`component.json` keeps the folder apart).

### 2.2 Gaps

A GPU case a game uses that is not implemented is logged once (`GPU: not implemented, left out: ...`) and left out: that draw,
resolve, PM4 packet or overlay, a shader that does not translate, a sampler or blend setting (the nearest defined one), or a
front-buffer format (shown as `k_8_8_8_8`). `CB_GPU_STRICT=1` stops there instead. Other gaps stop the run with a message.

| Area | Gap |
|---|---|
| Kernel and XAM | About 1,450 named exports are stubs. Most games need a few dozen; `--check` prints each one |
| Textures | Implemented: 2D `k_8`, `k_8_8`, `k_8_8_8_8`, `k_16_16`, packed 16-bit, DXT, `k_24_8`, float formats. Others (such as `k_2_10_10_10`, `k_10_11_11`, newer block formats) sample a magenta placeholder |
| Resolves | 3D destinations, formats below or above 32 bits a pixel, float packs, some endian modes |
| Present | Front-buffer formats other than `k_8_8_8_8` and `k_2_10_10_10` |
| Draws | Some primitive types and tessellation modes, some vertex textures, a few PM4 packets |
| Audio | Uncommon system-UI sound formats; XMA edge cases only checked locally against the SDK's decoder. Some games' WMA Pro streams do not decode |
| Input | Kinect, chatpad, guitars and other peripherals are reported absent |
| LIVE | Offline unless you name a server (`liveServer` in `console_settings.ini`); no server ships |
| System UI | Needs your system update for its XUI assets. A plain fallback UI is not written |

Lessons behind it: games that stopped a port have so far mostly stopped in the runtime, not in the translated code (GPU
lifetimes and formats, the console's video scaler, thread priority keeping XAudio2's mixer off a freed voice, page-boundary
rounding).

The window's own settings are in a panel: F2, or BACK and START held together for half a second. It has vsync, smoother edges for an enlarged picture (`upscaler`), pictures between the game's
frames (`frame_generation`, made only when the monitor shows about twice as many as the game), a bar with the frame
rate (F3) and full screen (F11), and saves each change in `console_settings.ini`. `vblank_rate` in that file gives the game more
vertical blanks than a console's 60 a second (a number, or `display`: twice the monitor's rate); some games then run faster than 60
frames a second, others too fast. `render_path = host` draws with the graphics card's own depth test and blending wherever they fit:
faster in games that use the 24-bit depth buffer a lot, with small differences possible.

**Shaders ahead of time.** The pixel shaders in the game's program are compiled in the background when it starts. `CB_BUILD_SHADERS=1` compiles
those of all the game's files instead of running it, and goes on where it stopped; a file or folder instead of `1` is searched too, so a
tool that unpacks a game's archives can hand over the shaders it finds. Vertex shaders are not covered: the game's Direct3D rewrites them
when it loads them, so what a file holds is not what is drawn. They are compiled at their first use and kept.

**Your own commands and changes.** Every `.cpp` file in a `mods` folder beside the project's `src` is built into the game:

```cpp
#include "mods.h"
static const bool added = mods::AddCommand("read", "read <address>: a word of memory",
    [](mods::Call& call, const std::vector<std::string>& words) {
        return std::to_string(call.Read32(std::stoul(words.at(1), nullptr, 16)));
    });
```

The key left of 1 then opens a prompt; `help` lists the commands. `mods::AddFrameHandler` runs something every frame, `call.Function` calls one
of the game's functions, and `PPC_FUNC(sub_82091234)` replaces one (the original stays as `__imp__sub_82091234`). Commands run on
the thread that shows the game's pictures, until a mod calls `mods::Run(ctx)` from a better place, such as the game loop.

### 2.3 Running with nothing of Microsoft's

The aim is to need only your game. Status:

| Once read from Microsoft's files | Now |
|---|---|
| Tables from `xam.xex` | Clean-room tables in `tables/` (3.3). The `xam.xex` module image is optional |
| XUI scenes, skins and fonts from a system update | Still needed for the system UI |
| Console keyvault for signing saves | Optional, your own, read in place. Without it saves are written unsigned |

Without the `xam.xex` module image there is no LIVE schema (so LIVE stays off), no default pictures (`XamGetDefaultImage`
fails), no `xam.xex` resource sections, and strings sort in code-point order. This has not been proven on a real game.

### 2.5 No XEX at run time

A converted game is one native program. CodeBreaker reads the XEX when it converts the game and compiles what the runtime needs
into the executable, so the runtime has no XEX parsing, decryption or decompression. Beside the program the game needs only its
own media in `assets\`. The recompiler's input is still the game as it comes.

| What the runtime needs | Where it comes from |
|---|---|
| Decoded image (code, data, resources) | `image.bin`, compiled in with Clang's `#embed` |
| Base, size, entry point, stack size, title ID, TLS | `xex::Image` fields in `module_info.cpp` (`src/xex.h`) |
| Imports and exports | Tables written into `module_info.cpp` |
| The XEX header the guest reads in memory | `header.bin`, compiled in and copied to guest memory, never parsed |
| Other modules of the title | Their own `module_info.cpp`, `image.bin` and `header.bin` |
| `xam.xex` and `huduiskin.xex` data (optional) | A module image (`.x3m`) you write from your own system update: `codebreaker xbox image` |

### 2.6 Tests

None of these run in CodeBreaker's normal gate. The kernel and GPU checks run inside a built game.

| Test | Needs |
|---|---|
| Kernel objects, waits, timers, memory (`CB_KERNEL_TEST=2`) | A built game |
| Shader translator, output merger, resolves, textures (`CB_SHADER_TEST=1` or `2`; the exit code counts failures) | A built game and a Direct3D 12 device |
| Contract test: a small made-up title converted, built and run headless (`recompile.x360.a_made_up_title_builds_and_runs_against_the_runtime`) | clang-cl, `CB_SLOW_TESTS=1` |
| Module-image loader (`test/xex_image_test`) | Built by its own CMake file |
| Clean-room tables against your SDK (`subsystems/Xbox360/tests/sdk_tables_test.cpp`) | An installed SDK (`XEDK`) |

`CB_REPLAY_TRACE` draws a GPU trace recorded by a Xenia-based renderer, to compare renderers frame by frame (see the runtime's
README).

### 2.7 The platform layer

The runtime asks the host for things through one header, `src/platform/platform.h`, in plain C++ types. Windows
(`src/platform/win32/`) is the only implementation; another host would implement the same functions. It covers the program and
time, guest memory and fault handling, threads, random bytes, files and volumes, controllers and sound output, sockets, and the
window (with `PresentPixels` for a CPU frame). Hashes, ciphers and RSA are the runtime's own plain C++ (`src/crypto/`), not the
system's.

Windows-only on purpose: the profiler and watchpoint tools, image decoding for the system UI (WIC), and the window handoff in
`system/transition`. Direct3D 12 is the only renderer; another host would need a software Xenos renderer.

## 3. The XDK converter

`codebreaker xbox sdk-import [--sdk DIR] [-o DIR] [--force]` reads **your** installed Xbox 360 SDK (the setting `xbox360_sdk`,
`%XEDK%` or the usual install folder) and writes facts to your state folder, by default `<state>/xbox360/sdk-<version>/`. It
copies no header, library or tool, and its output never goes into the checkout or a release.

### 3.1 What it writes

`manifest.json` (SDK version, counts, a fingerprint of the files read), `exports.json` (module, ordinal, name),
`constants.json` and `structs.json` (size, alignment, field offsets as the console lays them out). On SDK 21256 it read 2,388
ordinals of 3 modules, about 12,500 constants and 1,570 structures (2026-12-05). It does nothing when the SDK has not changed.

### 3.2 Not yet read

Export prototypes, the Xenos enums, and reference cases produced by running the SDK's own tools (texture layouts, `xma2encode`,
`xui2bin`).

### 3.3 Clean-room tables

`runtime/tables/` holds what the runtime needs without an SDK, as plain headers:

| Table | Source |
|---|---|
| Export names by ordinal (`config/knowledge/xbox360/ordinals.json`) | Community lists (free60, xkelib, Xenia, XEXLoaderWV): names only |
| `layouts.h` (14 structures shared with titles and XAM) and `constants.h` (52 constants) | Observed in games' and XAM's code, cross-checked with Xenia |
| `locale.h` (languages, countries), `uri.h` (`XamLaunchURI` schemes) | Re-derived from the console's behaviour and written as facts |

With an SDK installed, `sdk_tables_test.cpp` compares them with it. On SDK 21256 every constant and layout agreed, and 1,717 of
1,783 ordinal names; the others are later renames or the libraries' C names, so that check allows under 5%.

| Kind of data | In the repository | From your machine |
|---|---|---|
| Runtime code, ordinal names, clean-room tables | Yes | |
| SDK headers, libraries, tools, documentation | Never | Read in place by `sdk-import` |
| Long-published public keys | Yes | Keyvault, flash and CPU key: optional |
| `xam.xex`, system update | Never | Optional |
| The game | Never | Required |

## 4. Planned: native services and libraries

Nothing here is built, apart from `codebreaker xbox match`, which names the XDK library functions a program was linked with.
The idea is to shrink the hardware imitation instead of filling it one crash at a time:

1. **System services** (profiles, saves, achievements, Guide, keyboard, XUI, LIVE) from one native C++ copy shared with a
   separate runtime, with the guest-facing functions kept thin so services never see guest pointers.
2. **Microsoft's libraries** (Direct3D, XAudio2) replaced by native code: match the XDK's `.lib` bodies against the title's
   functions, and define `sub_X` strongly over the recompiled one. Signatures would come from your own XDK and never ship.

Limits already known: much of Xbox 360 Direct3D is inlined into games, so the GPU imitation stays needed beside any native path,
and each XDK version has to be covered separately.
