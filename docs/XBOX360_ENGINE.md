# One Xbox 360 engine

Logan's goal (2026-11-30): all of CodeBreaker's Xbox 360 support becomes one compact engine. This file says what there is, the one
design, and the steps in order, each with its proof. The recompiler's own steps and results are in docs/RECOMPILER.md; this plan
includes them. A step's status is added at the end as it lands.

## What there is today (2026-11-30, e4de81ed3)

Sizes are of the committed files. Lines leave out test files and test data.

| Part | Where | Size | Notes |
|---|---|---|---|
| Executables (XEX) | `formats/xex/src` (its own library), `formats/xex.*`, `formats/xex_imports.*`, `build/xex_edit.*` | about 6,300 lines | Reading, unpacking, converting, patching and signing, in three areas |
| Packages, discs, drives, images, UI and media | `formats/xbox` | 8,623 lines | STFS, GOD, FATX, GDF, XUR, XZP, XPR, effects, Bink... Some also serve the original Xbox |
| Console cryptography | `formats/xbox/crypto` | 9,090 lines | Its own arithmetic and ciphers, beside `formats/xex/src/crypto` |
| CodeBreaker's recompiler | `recompile/*.cpp` | 11,537 lines | Discovery, switch tables, the p-code translator, the driver |
| The older translator (**removed in step 1, 2026-11-30**) | `recompile/powerpc`, `recompile/builders` | 2,648 lines in `builders` | Derived from rexglue's. Used by `recompile` and the rexglue project form |
| rexglue (**removed in step 1, 2026-11-30**) | `recompile/rexglue` | 1,113 files, 16.8 MB | Only for `--runtime rexglue` and `recompile --check`. No title plays on it |
| XenonRecomp, XenonAnalyse | `recompile/xenonrecomp` | 1,042 files, 15.3 MB | The default translator. The p-code translator already writes all of Minecraft and Up |
| The runtime, system libraries and LIVE server | `recompile/x360` | about 94,000 lines | What a converted game runs on. Where it lives is Logan's decision (below) |
| Shaders | `decompile/xenos*`, `decompile/xbox_effect*` | 3,518 lines with the area's other Xbox 360 and PowerPC files | Microcode to HLSL |

After step 1 (see Status), `builders`, `recompile/jumptable` and rexglue's copies are gone from the lists below: the lists are as of
the commit named above.

### The same work done more than once

- **PowerPC instruction decoders:** binutils' (XenonRecomp), Capstone with `decompile/vmx128`, and SLEIGH.
- **Translators to C++:** XenonRecomp, `builders`, and the p-code translator.
- **Switch-table finders:** XenonAnalyse, `recompile/switches` and `recompile/jumptable`.
- **XEX readers:** `formats/xex/src`, XenonUtils and rexglue's. The runtime already uses the first.
- **LZX decoders:** `formats/lzx`, `formats/xex/src/compress/lzx`, and libmspack inside XenonRecomp and rexglue.
- **AES and SHA-1:** `formats/xex/src/crypto`, XenonRecomp's (tiny-AES-c, TinySHA1) and rexglue's. `formats/xbox/crypto` is still
  to be compared with them.
- **STFS code:** `formats/xbox/stfs`, the runtime's `stfs` library and mounts, and rexglue's. Each caller must be checked before
  any of it merges: the runtime's also mounts and writes packages.

## The one design

```
file, package, disc or folder
  -> xbox360::Title          one way in: opens, unpacks and describes
       image                 XEX: read, unpack, imports, edit, pack, sign
       content               STFS, GOD, GDF, FATX, XDBF, NAND
       media                 XUR, XZP, XPR, textures, effects, shaders
       crypto                one set of ciphers and hashes; private signing keys only from the user's own files
       recompile             analysis, p-code, C++, project
  -> the shared core         SLEIGH, the decompiler, L2, the emulator, the judge
```

1. **One home and one public interface.** The Xbox 360's own code moves to `src/xbox360`, with the parts above as subfolders.
   Other code includes only its public headers. `app/layers_test.cpp` treats its parts by layer: `image`, `content`, `media` and
   `crypto` with formats, the shader code with decompile, and `recompile` with translate. One folder never lets a low layer
   include a high one.
2. **One command group:** `codebreaker xbox <verb>`, for every Xbox 360 tool. The present names (`xex`, `crypto`,
   `recompile-project`, `xenon-recompile`, ...) run the same code until their callers have moved, including the Dashboard's
   scripts. Then they go.
3. **What any platform uses stays shared.** This keeps one engine per job across CodeBreaker:
   - The SLEIGH PowerPC description, decompiler, p-code emulator, L2 and judge stay in the core. `emulate/powerpc` and
     `decompile/ppc` also serve GameCube, Wii and PS3 code.
   - LZX also serves CAB and XNB files, so there is one decoder in `formats`.
   - The recompiler's generic parts (p-code to C++) stay where a second console can use them (docs/RECOMPILER.md, step 7). Only
     the Xbox 360's facts, register table and project form move.
   - The original Xbox keeps its own formats. Readers both consoles use are shared, not copied.
4. **No Microsoft SDK material or private signing keys.** The SDK stays on the user's machine (settings.json `xbox360_sdk`).
   Private signing keys come from the user's key folder (settings.json `xbox360_keys`), and a missing one gives a clear
   message. Public keys, and the long-public AES keys that open XEX files, stay.
5. **The runtime is beside the engine, not in it.** The engine finds the runtime through a setting, with no fixed path to another
   project. Without it, `recompile-project` still writes the project, and building it stops with a message that says what is
   missing. Everything else works.

## The steps

Each step lands on its own, is never slower and keeps both lists of callers working: CodeBreaker's and the Dashboard's. Nothing is
deleted until its callers are checked. "The titles" are Minecraft and Up (Tetris's package is no longer on this machine).

1. **rexglue and the older translator retire** (docs/RECOMPILER.md, step 5, brought forward; done 2026-11-30, see Status). `--runtime rexglue`,
   `recompile/rexglue`, `recompile/builders`, `recompile/powerpc` and the project code only they use go. `recompile` (one
   function, `--all`, `--check`) runs the p-code translator and checks against the runtime's `ppc_context.h`.
   - First list everything that uses them: `jumptable`, `gpu`, `source/ppc_recompiled_runs_test`, NOTICE and the docs. Anything
     with another user stays. Anything used by the default path keeps its output.
   - Proof: the unit tests on the one translator, Xenia's instruction tests with 0 mismatches, and the titles' generated files
     byte-identical on both translators.
2. **One copy of each helper.** One LZX decoder, AES, SHA-1 and RSA for CodeBreaker's own code. Proof: the XEX, CAB, XNB, package
   and crypto tests give the same bytes, and unpacking the titles is no slower.
3. **No private signing keys in the source.** The devkit private key comes from the user's `keys\devkit_private.key`,
   outside the program (the setting `xbox360_keys` names another folder), and is checked against the public key before use. The AES keys that open XEX files stay. Proof: the tests
   use made-up keys. With the user's key, signing gives the same bytes as before. Without it, each tool says what is missing.
4. **The engine's home.** Move `image`, `content`, `media`, `crypto` and the Xbox 360's recompiler parts behind `xbox360::Title`,
   one part at a time, with no change in what they do. Proof: each part's tests, the layer test, the SDK samples, and no change in
   any command's output.
5. **One command group.** Every tool under `codebreaker xbox`, with one help page, and the app and MCP server on the same list.
   `--help` works on every verb (today `xenon-recompile --help` is read as a file name). Proof: the exe gate.
6. **The one translator becomes the default, and XenonRecomp retires** (the rest of docs/RECOMPILER.md, step 4). Still needed:
   relocatable code and mid-assembly hooks for the Dashboard's modules, their switch tables without XenonAnalyse, the instruction
   tests on the one translator, and a speed comparison on a quiet machine. `ppc_context.h` and the export tables move out of the
   fork first. Proof: Minecraft, Up and the Dashboard build and run the same. Logan's rule stands: XenonRecomp is deleted only
   after he has run the Dashboard on the new recompiler.
7. **The runtime's setting.** Design point 5, then CodeBreaker's copy is removed if Logan decides so. Proof with the setting: a
   converted game builds and runs, and the slow regression and the gate pass. Proof without it: a fresh clone and an unpacked
   release ZIP do everything else.

Steps 1 to 5 don't depend on the Dashboard changing. Steps 1 and 2 remove the most, so they come first.

## Decided and open

- **Decided:** the SDK's help index is not shipped (removed from `master` in e4de81ed3).
- **Decided:** the six system libraries come from a local folder through a setting.
- **Decided:** the AES keys that open retail and older XEX files stay: they are long public (XeXTool), and CodeBreaker reads encrypted
  files with them. Private signing keys never ship (the devkit one was taken out in c19814d9c).
- **Decided:** the runtime, the LIVE server and `docs/x360` leave too. Release ZIPs leave them out now; they leave the repository
  once their backup is made.
- **Open:** cleaning old commits and tags. Nothing in history changes until Logan says so.

## Status

- 2026-11-30: plan written.
- 2026-11-30: step 3, the private devkit signing key: done (c19814d9c), and the user's own is `keys\devkit_private.key`. The
  AES keys stay (above).
- 2026-11-30: step 7, the setting: done. `xbox360_runtime` names the runtime's folder. Without it, or with a wrong folder, a title
  is converted and `--build` and `--check` say what is missing. Proof: PAC-MAN, Minecraft and Up build from the runtime's own
  folder and run headless (3,000 frames in 60 s; 6,600 in 120 s for each of the other two), with nothing from `src/recompile/x360`
  in their build files. The full gate passes with that folder and `docs/x360` removed (only `settings` fails, as expected).
- 2026-11-30: step 1 done. `--runtime rexglue`, `recompile/rexglue`, `recompile/builders`, `recompile/powerpc`, `recompile/jumptable`,
  `recompile/gpu`, the rexglue project form of `project.cpp` and their tests and goldens are gone: 1,168 files, 497,716 lines, 17.4 MB
  (1,113 files, 16.1 MB of them rexglue's). `recompile` now runs the p-code translator: `--at` one function (`recompile/standalone`),
  `--all` the program as `recompile-project --translator pcode` writes it (`recompile/driver`, `--limit N` new), `--check` compiles it
  with clang-cl against the runtime's `ppc_context.h` (g++ cannot: the context's prologue is clang's `__builtin_assume`). What the
  commands offered and the p-code path lacked, and what changed (`-o` is a folder for `--all`, `--runtime FOLDER` writes the headers,
  a switch case outside its function), is listed in the work notes of this step (uses.md). Proof (this machine, snapshot of 7e91e11f6):
  - full `cb_tests` + `codebreaker.exe` build, no errors; `codebreaker.exe` 59,178,496 bytes before, 58,833,408 after;
  - unit tests recompile.* 121 passed, source.* 638 passed and 2 failed (source.readable.* fail the same way on the base),
    decompile.* 411, emulate.* 628, formats.* 865, engine.* 316, app.* 322 passed;
  - exe gate: recompile-function, recompile-missing, xenon-recompile-missing pass with their goldens as they were;
    recompile-project-usage re-recorded (the `--runtime` and `-j` words and the rexglue line are gone), cli-unknown's `recompile` line says
    `-o FOLDER`; the xenon-config, xex-*, ppc-calls and switch-tables known failures fail the same on the base program;
  - Xenia's instruction tests (CB_SLOW_TESTS=1): through XenonRecomp and through the p-code translator, 0 mismatches (5,087 instructions
    written by p-code, 0 by XenonRecomp);
  - `recompile-project` of Minecraft and Up, with and without `--translator pcode`, generation only: every generated file (180 and 128)
    byte-identical between the program built from the base and the one built from this change.
