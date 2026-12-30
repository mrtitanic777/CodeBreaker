# CodeBreaker's Xbox 360 runtime

A statically recompiled Xbox 360 title (its PowerPC code turned into C++ by CodeBreaker's one recompiler, the p-code
translator in `src/recompile`, run by `codebreaker recompile-project`) runs on this runtime as a
Windows program. The runtime is native code: the Xbox kernel and XAM are reimplemented export by
export (HLE), nothing of the console's system software runs in it unless a module is itself
recompiled and linked in.

- `src/` — the runtime
  - `kernel/` — xboxkrnl and XAM: threads, synchronisation, APCs and DPCs, memory, files (the
    title's folder is `game:`), XEX loading, content packages and STFS, profiles and sign-in,
    achievements, networking, the system UI's XAM side (`xam_ui.cpp`).
  - `gpu/` — the Xenos GPU on Direct3D 12: the command processor (ring buffer, PM4), the register
    file, shader microcode to HLSL (`shader_translator.cpp`), textures (`texture.h` says which
    formats), EDRAM resolves, the output merger, presenting.
  - `audio/` — the APU and XMA decoding (WMA Pro), XAudio's render driver, host output.
  - `input.cpp` — XInput controllers, keyboard and mouse.
  - `modules.*`, `xex.*`, `memory.*`, `vfs.*` — the guest address space, the one indirect-call table
    every recompiled module shares (`ppc_shared/ppc_lookup.h`), loading recompiled modules.
  - `main.cpp` — the title host: `<title>.exe [title folder]`.
- `system/` — the console's system UI and its formats, independent of the runtime's kernel:
  `xui/` (XUI packages and scenes: the Guide, message boxes, sign-in, the keyboard), `guide/` (the
  Guide's screens), `stfs/` (STFS packages), `live/` (a LIVE replacement: presence, friends,
  messages, parties, against a server of one's own), `pads/` (other controllers), `transition/`.
  Their assets are the user's own (extracted from a system update), never stored here.
- `x360.cmake` — `x360_title(<target> <recompiled dir> <module_info.cpp>)` builds a title's program: the title, `src/title_start.cpp`
  and `Xbox360.dll` (all of the above, `runtime_lib/`) beside it.
- `tools/gen_ordinal_names.cmake` — the console's export names by ordinal (from `config/knowledge/xbox360/ordinals.json`), so an export a title looks up by ordinal and the runtime implements as an import is found.
- `tools/gen_import_stubs.cmake` — a stub that reports the call, for each import the runtime does not
  implement yet.

Switches (environment): `CB_HEADLESS=1` (no window), `CB_LOG=<file>`, `CB_WATCHDOG=<s>` (dump the
threads when no frame comes), `CB_TRACE_IMPORTS=1` or `=<names>`, `CB_SHADER_TEST=1|2` (the GPU's verification instead of the title: 1 the shader translator, output merger and resolves too, 2 the renderer's part: present pass, textures, volumes, sampling; exit code = failures), `CB_CONTINUE_UNIMPLEMENTED=1`
(an unimplemented import returns 0 instead of stopping), `CB_PRESENT_DUMP=<frames>` (BMPs of those
frames), `CB_GPU_TRACE`, `CB_PM4_LOG`, `CB_TEXTURE_DUMP`, `CB_SHADER_CACHE=0`, `CB_D3D12_DEBUG=1`, `CB_DXC=0` (compile shaders with FXC instead of DXC; `x360.cmake` copies the Windows SDK's `dxcompiler.dll` and `dxil.dll` beside the program, `CB_DXC_DIR` names another folder), `CB_ASYNC_SHADERS=0` (compile shaders on the command processor's thread, as the pixel-exact tests do).

Comparing renderers: `CB_REPLAY_TRACE=<file>.xtr` (with `CB_REPLAY_FRAMES=<n>`) draws a GPU trace a
Xenia-based renderer recorded (Xenia's `--trace_gpu_stream`) with this renderer instead of running the
title; it is deterministic, so the switches below can bisect one frame. `CB_SKIP_DRAWS=<frame>:<first>-<last>;...`
leaves out draws of a frame (`CB_GPU_TRACE` numbers them); `CB_PS_PROBE=<hash>:<slot>:<register>` makes a
pixel shader output a register as its colour, and `CB_PS_PROBE=ALL[:<n>]` paints every pixel shader (longer
than n dwords) a flat colour from its hash.
A fault reports the guest address, the guest function and the host stack (offsets into the
program; `llvm-symbolizer --relative-address` turns them into the recompiled functions).

The FFmpeg-derived WMA Pro tables (`src/audio/wmapro_tables.inc`) are LGPL-2.1+ (`src/audio/COPYING.LGPL-2.1`);
nlohmann/json is CodeBreaker's copy (MIT). Xenia's licence: `LICENSE-Xenia.txt`. `ppc_shared/ppc_context.h` is XenonRecomp's (MIT, `ppc_shared/LICENSE-XenonRecomp.md`), with changes. All in CodeBreaker's `NOTICE`.
Many files name what they followed; 200 of 267 do not. Authorship before 2026-12-04 is not recorded.
The contract between this runtime and the projects CodeBreaker writes: `docs/xbox360/runtime.md`.
