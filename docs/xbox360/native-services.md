[Documentation](../README.md) / [Xbox 360](README.md) / Native services

# Native services: games on NativeDash's code and on native libraries

Decided 2026-12-12 (owner: "Yep let's do all of that"). A recompiled game keeps running as its own PC program, but the
parts of the console under it move from hand-written imitations of the hardware and system software to native code:
first the system services, from NativeDash, then the game's own copy of Microsoft's libraries (Direct3D, XAudio2), which
the recompiler swaps for native versions. This page is the plan; nothing in it is built yet.

## Why

A recompiled game is the game's own code, translated instruction for instruction, on top of the
[runtime](runtime.md), which imitates the console. Pacific Rim (2026-12-12) stopped on six problems in one evening,
and all six were in the runtime, none in the translated code:

| Problem | Layer |
|---|---|
| A render target freed while the GPU still used it | GPU imitation |
| A texture fetched as a cube from a 2D fetch constant | GPU imitation |
| Copies (resolves) to 16-bit texture formats not implemented | GPU imitation |
| The front buffer shown at its own shape instead of the display's (the console's scaler) | Video scaler imitation |
| XAudio2's mixer walking a freed voice (the console keeps it out with thread priority) | Scheduling imitation |
| Memory regions rounded to the wrong page boundaries | Kernel imitation |

The runtime grew from about 51 games and stops on anything none of them used. The plan removes most of that surface
instead of filling it one crash at a time.

## The two levels

**System services (phase 1).** Profiles, saves and content, achievements, the Guide, the on-screen keyboard, XUI,
notifications and Xbox LIVE. NativeDash (`Dashboard\Native`) and `Dashboard\Shared\runtime` already have these as plain
C++; the runtime has an older copy of the same libraries in `Subsystems/Xbox360/src/xbox360/runtime/system/` that has drifted (xui 20.4k
lines against Shared's 26.5k; guide, live and stfs differ too).

**Libraries (phase 2).** Every game links Microsoft's Direct3D 9 for Xbox 360, XAudio2/XACT and XAPI into its own code
(Pacific Rim: D3D9, XAPILIB and XAUDIO2 2.0.21173). Replacing those functions with native ones sends a draw straight to
Direct3D 12 and a voice straight to a PC mixer, so the GPU's command buffers, EDRAM and resolves, and the XMA
hardware's contexts, are no longer in the path.

Ports stay standalone programs (the 2026-12-04 rule: no XEX read at run time). NativeDash's code is linked into the
port, not the port loaded into NativeDash.exe. The `.title.dll` route that NativeDash already has
(`x360.cmake` builds `<title>.title.dll`; NativeDash's `games.cpp` loads it) stays as an option for playing from the
dashboard; it is not the main route.

## Phase 1: system services from NativeDash

1. **One copy of the shared libraries.** CodeBreaker's `Subsystems/Xbox360/src/xbox360/runtime/system/` and `Dashboard\Shared\runtime` become
   one: Shared's code moves into CodeBreaker (it is public there, under CodeBreaker's licence), and NativeDash builds
   from CodeBreaker's copy. Nothing Microsoft's comes with it (Shared's rule already forbids it); XUI assets stay the
   user's own. The Chinese and Japanese IME that only Shared has come along.
2. **One profile layout.** NativeDash reads `<data>\profiles\<XUID>\FFFE07D1\...`; the runtime writes Xenia's layout.
   Pick NativeDash's, with a one-time move of the runtime's.
3. **The guest layer stays thin.** `GUEST_IMPORT` functions keep reading guest registers and big-endian memory and call
   the native services; the services never see guest pointers. `kernel::XamForward` (`kernel.h`) is the per-import
   switch already there.
4. **Done when** Pacific Rim and two games from the tested list run with profiles, saves, achievements and the Guide on
   the shared code, and NativeDash builds from CodeBreaker's copy.

## Phase 2: native libraries

1. **Find the library functions.** CodeBreaker names a title's libraries only from the XEX header today
   (`formats/xex.cpp`). It needs a PowerPC matcher: function bodies from the XDK's `.lib` files
   (`symbols/libraries/coff.cpp` already reads them, with the linker's relocation masks) against the title's functions
   (from `.pdata`). The signatures come from the user's own XDK at conversion time and are never shipped.
2. **Name them in the project.** `recompile-project` writes the matched functions under their library names and a
   generated file of replacements: the recompiler already emits every function as `__imp__sub_X` with a weak `sub_X`,
   so a strong definition replaces it.
3. **Native implementations,** one XDK version at a time, starting with 2.0.21173 (Pacific Rim): Direct3D first (device,
   textures, buffers, shaders, draws, Present), then XAudio2. Textures still need untiling and format conversion, and
   shaders still need translating: those are finite, documented formats, and the runtime's translators are kept.
4. **Mixed mode.** Much of Xbox 360 Direct3D is inlined into the game (render state written straight into the device's
   register shadow; precompiled command buffers). Where a game does that, those draws still reach the GPU path, so
   both paths share one device and one set of resources, with a defined hand-over.
5. **Done when** Pacific Rim draws its menus and a match through the native Direct3D path with the GPU imitation off,
   and plays its sound through native XAudio2 with the XMA contexts unused.

## In parallel: the GPU imitation, finished from the hardware

Games that inline Direct3D, and every game until phase 2 covers its XDK version, still use the GPU imitation. Its 34
"not implemented" stops in `gpu/` are filled from the hardware's documentation (Xenia as reference), not when a game
hits them, and anything left is skipped and logged once instead of stopping the game.

## Open

- XDK versions: how many distinct library builds the tested games use (the matcher answers this).
- Whether NativeDash's `core\` (window, overlay, input) also replaces the runtime's platform layer, or only the services
  move.
- Ownership: `Native` and `Shared` have their own sessions and remotes; the move in phase 1 step 1 is agreed with them
  first.
