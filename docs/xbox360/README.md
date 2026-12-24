[Documentation](../README.md) / Xbox 360

# Xbox 360

CodeBreaker reads the console's files, converts shaders, translates a whole game ahead of time into a C++ project, and has a
runtime for that project to run on. Its Xbox 360 support is its own: not a fork or front end of XenonRecomp or ReXGlue, and not
affiliated with or endorsed by either.

> [!WARNING]
> **If you downloaded 4.0.0 before it was replaced on 2026-12-24, download it again:** that first one converts a game but cannot build it.
> Pacific Rim was converted, built and run with the fixed source on 2026-12-24: 2,400 frames in 60 seconds without a window. The
> other titles have not been run since the translator's output changed on 2026-12-05 and 2026-12-06.

| Page | What it covers |
|---|---|
| [Games](games.md) | Converting a game, checking it, and how tested titles ran |
| [Recompiler](recompiler.md) | How PowerPC becomes C++, its proofs, and the console's compiler and linker |
| [Runtime](runtime.md) | What a converted game runs on, the runtime contract, and the SDK converter |
| [File formats](formats.md) | XEX, STFS, NAND images and the console's cryptography |
| [Java games](java-ports.md) | Java games converted for the console |

## Tools

`codebreaker xbox <verb>` holds `xex` (executables), `edit` (privilege flags and code), `crypto`, `config` (a recompiler
configuration), `image`, `sdk-import`, `nand` and `match` (name the XDK library functions a program was linked with). Recompiling
is three separate commands: `recompile-project`, `recompile` and `xenon-recompile`. `codebreaker extract` and `list` open
packages, disc images and the like. Each tool has `--help`, except that `xenon-recompile --help` reads `--help` as a file name.

![Xbox 360 recompile flow](../images/architecture/07-xbox360-recompile.svg)

## Where the code is

| Part | Where |
|---|---|
| XEX engine: read, unpack, convert, patch, sign | `drivers/Formats.Xbox/src/formats/xex`, `drivers/Formats.Xbox/src/xex.cpp`, `subsystems/Source/src/xex_edit.cpp` |
| Packages, discs, drives, UI and media formats | `drivers/Formats.Xbox/src/xbox` (some also serve the original Xbox) |
| Console cryptography | `drivers/Formats.Xbox/src/xbox/crypto` |
| Recompiler: analysis, p-code translator, project writer | `subsystems/Recompile` |
| Shaders and effects to HLSL | `subsystems/Decompiler.PowerPC` (`xenos_hlsl`, `xbox_effect`) |
| Runtime, built into each converted game | `subsystems/Xbox360/src/xbox360/runtime` |

## Rules

- **No Microsoft SDK material ships.** The SDK stays on your machine (the setting `xbox360_sdk`).
- **No private signing keys ship.** Signing a devkit XEX needs your own `devkit_private.key` ([XEX](formats.md#xex)). The
  long-published AES keys that open XEX files, and two sets of public or long-published key bytes in the runtime, stay.
- **No copy of a game enters the repository.**
- **The LIVE server is not part of CodeBreaker.** Only its client is, off unless a server is named.

## Planned, not done

- **One home behind one interface.** The image, content, media, crypto and recompiler parts would move under
  `subsystems/Xbox360` behind `xbox360::Title`, which would open a file, package, disc or folder. `Title` does not exist.
- **Every tool under `codebreaker xbox`.** The three recompile commands are not there yet.
- **One copy of each helper.** There are still two LZX decoders (`drivers/Formats.Archives` and the XEX engine), two sets of
  AES and SHA-1, and two STFS readers (the runtime's also mounts and writes packages).

## Where the code comes from

Many files name what they followed; on 2026-12-08, 200 of the runtime's 267 source files did not. Authorship before 2026-12-04
is not recorded.

- **The runtime:** its authors read Xenia, Xenia Canary, Nexia360 and rexglue (each BSD-3-Clause) for behaviour and layouts.
  Xenia's licence is `subsystems/Xbox360/src/xbox360/runtime/LICENSE-Xenia.txt`. The WMA Pro tables are from FFmpeg
  (LGPL-2.1+, licence in `runtime/src/audio/COPYING.LGPL-2.1`).
- **XenonRecomp** (hedge-dev and contributors, MIT, `runtime/ppc_shared/LICENSE-XenonRecomp.md`): `ppc_context.h` is its code,
  with changes. In `subsystems/Recompile`, `pcode_emit_vmx` follows its translation of each vector instruction, `emit` began as
  its function writer, `function_list` is its analysis ported, and `title_config` reads its TOML form.
- **Xenia:** the export tables in `subsystems/Recompile/include/recompile/import_tables` (licence in
  `subsystems/Recompile/src/import_tables`) and the instruction tests in `subsystems/Recompile/src/ppc_tests/xenia`.
- **SIMDe** (MIT): `thirdparty/Bundled/simde`.
- **Formats:** some code in `drivers/Formats.Xbox/src/xbox` comes from iso2god-rs and xVerter (MIT, `THIRD_PARTY.txt` there),
  and most `crypto` tools are GoobyCorp's Xbox-360-Crypto (BSD-3-Clause, `crypto/LICENSE` and `ATTRIBUTION.md`).
- **Key bytes:** the PIRS public key and the profile account-file keys are in the runtime (`kernel/xboxkrnl_crypt.cpp`,
  `kernel/profile_store.cpp`), so packages and profiles open.
