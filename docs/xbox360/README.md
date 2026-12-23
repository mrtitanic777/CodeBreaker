[Documentation](../README.md) / Xbox 360

# Xbox 360 engine

CodeBreaker's Xbox 360 support is XEX, STFS and disc tools, shader conversion, one recompiler, and a runtime that runs the
converted games. The plan is to bring the code into one engine. This page says what there is now, the one design, the steps in
order with their state, and what is decided and what is still open.

## At a glance

| Question | Answer |
|---|---|
| What works today | XEX, STFS and disc tools, shaders to HLSL, and a recompiler that turns a game into a C++ project |
| What is the plan | One engine in `Subsystems/Xbox360/src/xbox360` behind `xbox360::Title`, with one command group, `codebreaker xbox` |
| How far along | Steps 1, 3 and 7 are done (2026-11-30), and step 6 (2026-12-06). Steps 2 and 4 are not, and step 5 is partly done |
| What has been run | Minecraft and Up ran headless on the p-code translator on 2026-11-28 (6,600 frames each). Output changed on 2026-12-05 and 2026-12-06. No title and not the Dashboard has been run since |
| What a game needs to run | CodeBreaker's own runtime, `Subsystems/Xbox360/src/xbox360/runtime`, which is in the repository and the download. The setting `xbox360_runtime` can name another runtime |
| The biggest open item | The owner building and running the Dashboard on the one recompiler, and the speed of `xenon-recompile` |

**Jump to:** [What there is now](#what-there-is-now) · [The one design](#the-one-design) · [The steps](#the-steps) ·
[Decided and open](#decided-and-open) · [Status](#status) · [Research](#research)

The other pages of this folder go deeper: [Games](games.md) (recompiling a game), [Recompiler](recompiler.md) (the recompiler's
design and proofs), [Runtime](runtime.md) (the runtime contract and the runtime in CodeBreaker), [Native services](native-services.md) (the plan to run games on NativeDash's services and native libraries), [XEX files](xex.md) (executables), [STFS packages](stfs.md) (packages),
[NAND](nand.md) (NAND images and the PicoFlasher) and [Toolchain](toolchain.md) (how the console's compiler works, as the PowerPC lane
uses it).

## What there is now

Sizes are of git-tracked files on 2026-12-08. Lines leave out test files and test data. This picture shows how a game goes from
the console's files to a program that runs on a PC:

![Xbox 360 recompile flow](../images/architecture/07-xbox360-recompile.svg)

| Part | Where | Size | What it does |
|---|---|---|---|
| Executables (XEX) | See the note below the table | 6,900 lines | Reads, unpacks, converts, patches and signs |
| Packages, discs, drives, images, UI, media | `Drivers/Formats.Xbox/src/xbox` without `crypto` | 9,864 lines in 61 files | STFS, GoD, FATX, GDF, XUR, XZP, XPR, effects, Bink and more. Some also serve the original Xbox |
| Console cryptography | `Drivers/Formats.Xbox/src/xbox/crypto` | 9,007 lines in 74 files | Its own arithmetic and ciphers, beside the XEX engine's |
| The recompiler | `Subsystems/Recompile/src/*.cpp` and `*.hpp` | 10,918 lines in 38 files | Finds functions and switch tables, the p-code translator, the driver |
| What stays of XenonRecomp | `Subsystems/Xbox360/src/xbox360/runtime/ppc_shared`, `ThirdParty/Bundled/simde`, `Subsystems/Recompile/include/recompile/import_tables`, `Subsystems/Recompile/src/ppc_tests` | | `ppc_context.h`, SIMDe, Xenia's export tables and the instruction tests (see below) |
| Shaders | `Subsystems/Decompiler.PowerPC/src/xenos_hlsl*`, `xbox_effect*` | 2,238 lines in 6 files | Xenos microcode and effects to HLSL |
| The runtime | `Subsystems/Xbox360/src/xbox360/runtime` | 277 files | What a converted game runs on: kernel, XAM, GPU, audio, input, system UI. Built into each game by `x360.cmake`. In the repository since 2026-12-04 |
| The LIVE server | Not in CodeBreaker | | Only its client is (`Subsystems/Xbox360/src/xbox360/runtime/system/live`), and it is off unless a server is named |

The executables' code is `Drivers/Formats.Xbox/src/formats/xex` (a library of its own), `formats/xex.*`, `formats/xex_imports.*` and `build/xex_edit.*`.

CodeBreaker's Xbox 360 support is its own: an independent project, not a fork or front end of XenonRecomp or ReXGlue, and not
affiliated with or endorsed by either. The README's [Not XenonRecomp, not ReXGlue](../../README.md#not-xenonrecomp-not-rexglue)
says how it differs.

rexglue (a second runtime and its code generator) and CodeBreaker's older per-instruction translator were removed on 2026-11-30
(step 1).

The fork of XenonRecomp (hedge-dev's, under the MIT licence), XenonAnalyse and binutils' PowerPC decoder were retired on
2026-12-06 ([Recompiler](recompiler.md) says what moved where). The MIT notice stays beside `ppc_context.h` as
`Subsystems/Xbox360/src/xbox360/runtime/ppc_shared/LICENSE-XenonRecomp.md`, and it also covers the code ported from XenonRecomp (see
[Where the code comes from](#where-the-code-comes-from)).

### The same work done more than once

Each item is a place where the engine still has more than one piece of code for one job.

| Job | The pieces | Note |
|---|---|---|
| PowerPC instruction decoders | Capstone with `decompile/vmx128` (the analysis), and SLEIGH (the translator) | Binutils' left with XenonRecomp |
| Translators to C++ | The p-code translator | One since 2026-12-06 |
| Switch-table finders | `recompile/switches` | One since 2026-12-06 |
| XEX readers | `formats/xex/src` | XenonRecomp's XenonUtils are gone |
| LZX decoders | `formats/lzx` and `formats/xex/src/compress` | libmspack left with XenonRecomp |
| AES and SHA-1 | `formats/xex/src/crypto` and `formats/xbox/crypto` | XenonRecomp's copies are gone |
| STFS code | `formats/xbox/stfs` and the runtime's own | Check each caller before anything merges, because the runtime's also mounts and writes packages |

## The one design

The plan has one way in, `xbox360::Title`, which opens, unpacks and describes a file, package, disc or folder. Below it sit five
parts, and below those the shared core.

```text
file, package, disc or folder
  -> xbox360::Title          one way in: opens, unpacks and describes
       image                 XEX: read, unpack, imports, edit, pack, sign
       content               STFS, GoD, GDF, FATX, XDBF, NAND
       media                 XUR, XZP, XPR, textures, effects, shaders
       crypto                one set of ciphers and hashes; private signing keys only from the user's own files
       recompile             analysis, p-code, C++, project
  -> the shared core         SLEIGH, the decompiler, L2, the emulator, the judge
```

> [!NOTE]
> This is the plan. Today the code sits where the table above says, and `xbox360::Title` does not exist yet (step 4).

The design has five points:

1. **One home and one public interface.** The Xbox 360's own code moves to `Subsystems/Xbox360/src/xbox360`, with the parts above as subfolders.
   Other code includes only their public headers. A low layer never includes a high one. `app/layers_test.cpp` treats the parts by
   layer:
   - `image`, `content`, `media` and `crypto` count with formats.
   - The shader code counts with decompile.
   - `recompile` counts with translate.
2. **One command group:** `codebreaker xbox <verb>` for every Xbox 360 tool. The present names run the same code until their
   callers have moved, the Dashboard's scripts included. Then they go.
3. **What any platform uses stays shared.** This keeps one engine per job across CodeBreaker.
   - The SLEIGH PowerPC description, the decompiler, the p-code emulator, L2 and the judge stay in the core. `emulate/powerpc`
     and `decompile/ppc` also serve GameCube, Wii and PS3 code.
   - LZX also serves CAB and XNB files, so there is one decoder in `formats`.
   - The recompiler's generic parts (p-code to C++) stay where a second console can use them
     ([Recompiler](recompiler.md), step 7). Only the Xbox 360's facts, register table and project form move.
   - The original Xbox keeps its own formats. Readers both consoles use are shared, not copied.
4. **No Microsoft SDK material and no private signing keys.** The SDK stays on the user's machine (the setting `xbox360_sdk`).
   Private signing keys come from the user's own key files, and a missing one gives a clear message. Public keys, and the
   long-public AES keys that open XEX files, stay.
5. **The runtime is part of CodeBreaker, but not of `codebreaker.exe`.** It is `Subsystems/Xbox360/src/xbox360/runtime`, built into each converted
   game by `x360.cmake`. The setting `xbox360_runtime` can name another runtime (a folder with `x360.cmake`). If that folder is
   wrong, `recompile-project --build` and `--check` say what is missing. The LIVE server is not part of CodeBreaker.

## The steps

Each step lands on its own, is never slower, and keeps both lists of callers working: CodeBreaker's and the Dashboard's.
Nothing is deleted until its callers are checked. "The titles" are Minecraft and Up. Tetris's package is not on the build
machine, so every step is proven on those two.

| # | Step | State |
|---:|---|---|
| 1 | rexglue and the older translator retire | Done 2026-11-30 |
| 2 | One copy of each helper (LZX, AES, SHA-1, RSA) | Not done |
| 3 | No private signing keys in the source | Done 2026-11-30 |
| 4 | The engine's home: `Subsystems/Xbox360/src/xbox360` behind `xbox360::Title` | Not done |
| 5 | One command group, `codebreaker xbox` | Partly: eight tools are under it |
| 6 | The one translator becomes the default, and XenonRecomp retires | Done 2026-12-06 |
| 7 | The runtime's setting | Done 2026-11-30 |

Steps 1 to 5 do not depend on the Dashboard changing. Steps 1 and 2 remove the most, so they came first.

1. **rexglue and the older translator retire.** `--runtime rexglue`, the rexglue folder, the older translator and the project
   code only they used are gone. `recompile` runs the p-code translator.
   - **Proof:** the unit tests on the one translator, Xenia's instruction tests with 0 mismatches, and the titles' generated
     files byte-identical before and after.
2. **One copy of each helper.** One LZX decoder, AES, SHA-1 and RSA for CodeBreaker's own code.
   - **Proof:** the XEX, CAB, XNB, package and crypto tests give the same bytes, and unpacking the titles is no slower.
3. **No private signing keys in the source.** The devkit private key comes from the user's own file, outside the program, and
   is checked against the public key before use. The AES keys that open XEX files stay.
   - **Proof:** the tests use made-up keys. With the user's key, signing gives the same bytes as before. Without it, each tool
     says what is missing.
4. **The engine's home.** Move `image`, `content`, `media`, `crypto` and the Xbox 360's recompiler parts behind
   `xbox360::Title`, one part at a time, with no change in what they do.
   - **Proof:** each part's tests, the layer test, the SDK samples, and no change in any command's output.
5. **One command group.** Every tool under `codebreaker xbox`, with one help page, and the app and the MCP server on the same
   list. Today `xbox` takes `xex`, `edit`, `crypto`, `config`, `image`, `sdk-import`, `nand` and `match`.
   - `recompile`, `recompile-project` and `xenon-recompile` are still separate, and `xenon-recompile --help` is read as a file name (a bug).
   - **Proof:** the exe gate.
6. **The one translator becomes the default, and XenonRecomp retires** ([Recompiler](recompiler.md), step 4). Done 2026-12-06.
   - `xenon-recompile` runs the one recompiler, with relocatable code, mid-assembly hooks, patch files and
     `invalid_instructions`. The switch tables are `recompile/switches`' alone, and the instruction tests run through the one
     translator.
   - `ppc_context.h`, SIMDe, the export tables and the instruction tests moved out of the fork before it was deleted.
   - **Proof:** the archived Dashboard's 52 linked modules, `dash_1888` and `xam_17559` regenerated by both recompilers give the
     same functions, bodies and files, apart from one function in `title_zune` that XenonRecomp took from `.reloc`.
   - The old rule was that XenonRecomp is deleted only after the owner has run the Dashboard on the new recompiler. On 2026-12-05
     the owner said to add the Dashboard's forms and retire it. The owner's build and run of the Dashboard is still to be done.
   - `xenon-recompile` was 4 to 8 times slower than XenonRecomp. It now writes the functions side by side. The times are in
     [Recompiler](recompiler.md#step-4-the-new-translator-is-the-default).
7. **The runtime's setting.** Design point 5.
   - **Proof with the setting:** a converted game builds and runs, and the slow regression and the gate pass.
   - **Proof without it:** a fresh clone and an unpacked release ZIP do everything else.

## Decided and open

### Decided

- No Microsoft SDK material ships. The index of the SDK's help is not shipped either.
- No private signing keys ship. The long-public AES keys that open retail and older XEX files stay: CodeBreaker reads encrypted
  files with them.
- The user's own devkit signing key is the file `keys\devkit_private.key`, or a file of that name in the folder the setting
  `xbox360_keys` names. See [XEX files](xex.md).
- The setting `xbox360_runtime` names the runtime's folder (the one with `x360.cmake`).
- The runtime ships in CodeBreaker and in the download (decided 2026-12-04, [Runtime](runtime.md)).
- The LIVE server never ships. Only its client is in CodeBreaker, off unless a server is named.
- XenonRecomp retired on 2026-12-06, at the owner's word of 2026-12-05, before the owner has run the Dashboard on the one
  recompiler.

### Open

- Cleaning old history in the repository. Nothing in history changes until the owner says so.
- The owner building and running the Dashboard on the one recompiler's output.

## Status

State on 2026-12-06:

- **Step 1 is done.** `recompile` writes one function (`--at`) or the whole program (`--all`, as
  `recompile-project` writes it), and `--check` compiles it with clang-cl against the runtime's `ppc_context.h`. The change removed 1,168
  files (17.4 MB).
  - `recompile.*` and `source.*` unit tests passed, apart from two `source.readable.*` tests that fail the same way without the
    change.
  - The exe gate's `recompile-function`, `recompile-missing` and `xenon-recompile-missing` cases pass.
  - Xenia's instruction tests gave 0 mismatches through XenonRecomp and through the p-code translator.
  - Minecraft's and Up's generated files (180 and 128) are byte-identical before and after, on both translators.
- **Step 6 is done** (2026-12-06). XenonRecomp, XenonAnalyse and binutils' decoder are retired, and `xenon-recompile` runs the
  one recompiler. See [Recompiler](recompiler.md), step 4, for the Dashboard comparison.
- **Step 3 is done.** The devkit private key is out of the source, and the keys that open XEX files stay.
- **Step 7 is done.** Without a runtime folder, or with a wrong one, a title is still converted, and `--build` and `--check`
  say what is missing.
  - On 2026-11-30, with XenonRecomp's output, PAC-MAN, Minecraft and Up built and ran headless: 3,000 frames in 60 s for
    PAC-MAN, and 6,600 in 120 s for each of the other two.
  - The full gate passed with the runtime folder and the runtime's notes removed, except the `settings` case, which fails as
    expected because it prints a path.
  - Since 2026-12-04 the runtime is in `Subsystems/Xbox360/src/xbox360/runtime` (3aca59460). On `origin/master` it first appears in that commit. No
    LIVE server file has been on `origin/master`.

> [!WARNING]
> Not verified: nobody has played the titles on the p-code translation with a controller, the owner has not built and run the
> Dashboard on the one recompiler, and the speed comparison on a quiet machine is still to be done ([Recompiler](recompiler.md)).
> The translator's output changed on 2026-12-05 and 2026-12-06 (0911fbabe, a96644494). No title has been run since.

## Where the code comes from

Many files name what they followed; 200 of the runtime's 267 source files do not. Authorship before 2026-12-04 is not recorded.

- **The runtime** (`Subsystems/Xbox360/src/xbox360/runtime`): its authors read Xenia, Xenia Canary, Nexia360 and rexglue (each BSD-3-Clause) for
  behaviour and layouts. Xenia's licence is `Subsystems/Xbox360/src/xbox360/runtime/LICENSE-Xenia.txt`. The WMA Pro tables are from FFmpeg
  (LGPL-2.1+, `Subsystems/Xbox360/src/xbox360/runtime/src/audio/COPYING.LGPL-2.1`).
- **XenonRecomp** (hedge-dev and contributors, MIT, `Subsystems/Xbox360/src/xbox360/runtime/ppc_shared/LICENSE-XenonRecomp.md`): `ppc_context.h`
  is its code, with changes. `Subsystems/Recompile/src/pcode_emit_vmx.cpp` follows its translation of each vector instruction.
  `Subsystems/Recompile/src/emit.*` began as its function writer. `Subsystems/Recompile/include/recompile/function_list.*` (used by `discover`) is its analysis,
  ported. `Subsystems/Recompile/src/title_config.*` reads its TOML form.
- **Xenia**: `Subsystems/Recompile/include/recompile/import_tables` (export tables, licence beside them) and `Subsystems/Recompile/src/ppc_tests/xenia`.
- **SIMDe** (MIT): `ThirdParty/Bundled/simde`.
- **Key bytes**: the PIRS public key and the profile account-file keys are in the runtime (`kernel/xboxkrnl_crypt.cpp`,
  `kernel/profile_store.cpp`). They are long published and kept so packages and profiles open.

## Research

- [Xbox 360 cryptographic analysis](crypto-analysis.md): what each primitive is and how strong it is. It prints no keys.
