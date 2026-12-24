[Documentation](../README.md) / [Xbox 360](README.md) / Java games

# Java games on Xbox 360

How a Java game converted by `codebreaker java port --platform xbox360` is put together: the platform layer, the build, and the
bugs that cost the most. For the commands, see the [Java guide](../guides/java.md). For memory, see
[Memory in converted programs](../guides/java.md#memory-in-converted-programs).

> [!WARNING]
> **No run of a converted game on a console is recorded in this repository.** Not checked on hardware: look speed and Y sign and
> dead zones; the winding and mirroring of the projection; `Save:` durability across a power cycle; asset paths on a disc; cue
> coverage and music advancing; a network connection; the system keyboard. CodeBreaker's own build does not compile the
> `reference/` files (they need the Xbox 360 SDK); its tests only check which files a conversion picks and writes.

## The layer

The converter turns Java into C++03 that still calls LWJGL-style classes. A hand-written layer under `config/java` provides them:

| Folder | Holds |
|---|---|
| `platform/canonical/` | The Java runtime classes (`JArray`, `JavaString`, `JList`, `File`, streams, `Thread`, `Random`), one definition for every platform |
| `platform/reference/` | The Xbox 360 layer: `<Name>.reference.h` / `.cpp`, each replacing the no-op stub of that name |
| `platform/companions/` | Game-independent code copied as it is: `Common.h`, `HeapTrack`, `ThreadPool.h`, `CbjPool.h` |
| `platform/pc/` | The PC variants: SDL2 and OpenGL, and each Direct3D API |
| `projects/minecraft/platform/` | Minecraft's own: `Audio.reference`, `XactAudio`, `Textures`, `Tesselator`, the entry point |

| The game calls | Replaced by | On the console |
|---|---|---|
| `Display` | `Display.reference` | Direct3D 9 device, presents each frame |
| `GL11`, `GL13`, `GLU` | `GL11.reference` over `GpuD3D9.reference` | An OpenGL 1.x state machine drawn with shaders |
| `Keyboard`, `Mouse`, `Controllers` | `Input.reference` | The controller, through XInput2 |
| `SoundSystem` | `Audio.reference` and `XactAudio` | A bridge to XACT3 |
| `File`, streams, resources | `FileIO.reference` and the canonical streams | Win32 calls on `game:\Content` and `Save:` |
| `ImageIO`, `BufferedImage` | `ImageIO.reference` | PNG decoding with D3DX |
| NIO buffers | `NIOBuffers.reference` | One byte store with typed views |
| `Socket` | `Socket.reference` | Winsock over XNet |
| `Thread` | `Thread.reference` | Gated (see below) |
| (none) | `SysNotify`, `Save360`, `OSK`, `XboxUser`, `Mipmaps` | Guide events, save mount, system keyboard, gamertag, mip levels |

A reference that would collide with a class the game defines is left out. `ZipFile`'s reference is not used (the stub stays): a
console game has one built-in texture pack. The entry point is written from the game's `main`, or from `run` for an applet shell.
`Random` is Java's own 48-bit generator, so a seed gives the same world as on the PC.

## Starting up

`main()` calls `Display::create()`, then `HeapTrack::start()`, then `cbj_initAll()`, then the game's `main` or `run`.

- **The device comes first,** so the title claims the global Direct3D device before an emulator's shader-cache thread can
  (otherwise "already active D3D device"). The game's later `Display.create()` does nothing.
- **Static initialisers run from one generated call,** `cbj_initAll()`, in dependency order, because C++ gives no order across
  files. A boot crash on a null static is an order problem there.
- **Debug output** (`DbgPrintF`) exists only with `CBJ_DEBUG`. Use it for one-shot events only: per-tick calls once grew a log to
  gigabytes and crashed the host. `java debug` writes a switchable debug file. `HeapTrack` is off by default
  (`CBJ_HEAPTRACK=1` turns it on) because it distorts timings.

## Build

`java port` and `java convert --project` write a Visual Studio solution from `config/java/console/templates`, and `java build`
runs MSBuild on it (default `Release`, `Xbox 360`; setting `msbuild`). Without the SDK (setting `xbox360_sdk` or `XEDK`) the
conversion is refused.

| Configuration | Notes |
|---|---|
| `Debug`, `CodeAnalysis` | Optimisation off, full PDB, `NDEBUG` and `CBJ_DEBUG`; `CodeAnalysis` adds PREfast |
| `Profile`, `Profile_FastCap` | `Callcap` / `Fastcap` profiling with the instrumented libraries |
| `Release`, `Release_LTCG` | Optimised; the second also does link-time code generation |

- `Debug` and `CodeAnalysis` link the **retail** system libraries and static runtime, never the `*d.lib` ones: the target is a
  retail or modified console, the debug libraries need development-kit services, and under an emulator they assert
  `*VdGlobalDevice == NULL`. Application debugging (`CBJ_DEBUG`) is a separate switch.
- A retail-linked build must not set call-attributed profiling: only the instrumented libraries resolve its hooks.
- Exceptions (`/EHsc`) are on everywhere, and RTTI in Debug, Release and Release_LTCG (the converted code uses `typeid`).

Data: `java assets` copies the game's textures into `Content` as 32-bit RGBA PNG (the loader needs that), `java xact` makes the
audio banks, `java achievements` writes achievements (`retail` 1000 points and 99, or `arcade` 200 and 12), and
`java platform-config` records controller, keyboard and storage choices.

## Rendering

The console's GPU has no fixed-function pipeline: a draw with no vertex shader is rejected.

- `GL11.reference.cpp` is the whole OpenGL 1.x state machine and knows no graphics API; a backend (`Gpu.reference.h`) draws what
  it decides. The same layer drives Direct3D 7 to 12 on the PC.
- It covers the three matrix stacks, two-light lighting with colour material, flat and smooth shading, three fog modes, two
  texture units with four environments, the alpha test, blending, depth, colour mask, culling, polygon offset, scissor,
  immediate mode, vertex arrays, display lists, selection mode, texture sub-images, mip levels and `glReadPixels` (not on the
  console: it reports itself). A call it cannot honour reports once (`CBJ_UNHANDLED`).
- `GpuShaders.reference.h` is fixed-function GL as HLSL (shader model 3 on Direct3D 9). **The alpha test is in the pixel
  shader** because the console ignores the render-state one; leaves and glass depend on it.
- All geometry becomes one vertex format; `glBegin`/`glEnd` batches are joined into one draw. Depth range and pixel centres are
  converted only at draw time.
- The backbuffer is at least 1280x720 (`X8R8G8B8`, `D24S8`, immediate present); a smaller request is raised and reported so the
  projection matches.
- Plain `A8R8G8B8` is tiled on the console, so textures are made `LIN_A8R8G8B8`. The terrain atlas loads pre-baked per-tile mip
  levels when those images are there. Up to 128 textures.

Traps, kept in the code:

- The console is big-endian: read byte-array pixels as bytes and packed colours as ints, never one as the other (it gave red noise).
- Flip the viewport's Y from the real target height.
- A vertex count past 1,048,576 is corrupt: refuse it.
- Create GPU resources only outside a scene, and never release or lock one still bound: it corrupted the runtime.
- Shadow the device state and send only changes.

## Input

The controller of user 0 is read once per frame and turned into a virtual keyboard and mouse, so the game's own input code runs
unchanged.

| Control | In the world | In a screen |
|---|---|---|
| Left stick | Move (analog, plus W A S D past half) | Free cursor |
| Right stick | Look | |
| D-pad | | Nudge the cursor in container screens; menu steps elsewhere |
| A | Jump | Left click |
| X | Not mapped | Right click |
| B | Drop item | Back |
| Y | Inventory (E) | |
| START / BACK | Pause / chat | Back (START) |
| RT / LT | Attack (button 0) / use (button 1) | |
| LB / RB | Previous / next hotbar slot | |
| L3 / R3 | Third-person camera / sneak | |

`InputConfig` in `Input.reference.h`: stick dead zone 0.24, trigger 0.12, cursor 650 and look 750 pixels per second at full
deflection. Speeds are per second, scaled by frame time (per frame made a fast build turn ten times too fast).

- The game opens menus from key **events**, not key state, so START, BACK and L3 push one event on a press.
- When the mouse is grabbed again after a screen, held face buttons are pre-seeded so that closing a menu with B does not drop an item.
- `controller-nav` adds D-pad navigation to `GuiScreen`.
- Not provided: a second controller, hot-plugging, invert-look or southpaw in the reference layer.

## Audio

The converted `SoundManager` keeps Java's state machine and calls a `SoundSystem` that is a bridge to XACT3.

- A sound name maps to a short cue name by `toCue()`; a name with no cue is skipped, and a cue missing from the bank is silent.
- Banks: `Content\Audio\sounds.xwb`/`.xsb` and `music.xwb`/`.xsb`. `java xact` dumps a bank, builds banks and reports coverage.
  It writes `convert_audio.bat` (ffmpeg) and `build_banks.bat` (the SDK's builder); `--run` runs them. The console has no Ogg
  decoder.
- Music is a playlist (`calm1` to `calm3`); XACT is pumped on its own thread, on hardware thread 5.
- **The silent-game bug:** the generated `SoundManager` gates every sound on the Ogg pool, which is empty on the console.
  `java sound-fix` removes that guard.
- Limits: 2D, fire-and-forget; volume is only on or off; pitch is ignored; streaming ambience loops only if the cue does.

## Files and saves

- A resource `/terrain.png` becomes `game:\Content\terrain.png`, falling back to the bare file name. `game:` is read-only.
- `mkdir`/`mkdirs` return true even when the create fails, because Java callers treat false as fatal.
- `FileOutputStream` writes on close (an unclosed stream loses the file), with no write-then-rename: a crash mid-write corrupts
  that file.
- **Byte order:** `DataInput`/`DataOutput` build each value byte by byte, most significant first. Never replace that with a
  `memcpy` or cast over serialised bytes, or every save is byte-swapped. NIO vertex buffers are native order on purpose.
- **Compression:** the SDK has no gzip. `GZIPOutputStream` writes valid gzip with stored (uncompressed) blocks, so files are
  larger than a PC's; `GZIPInputStream` reads real deflate. Reading a PC world on a console was not tested.
- **`Save360`** shows the device selector, mounts a saved-game package as `Save:`, write-tests it, and falls back to `game:\`
  without a profile. A package is durable only after `Save360_Flush()`.
- Nothing in the repository calls `Save360_Init`, `Save360_Flush` or the emitted `Kernel_OpenSave`, so whether a conversion saves
  worlds depends on game code that is not here.
- `java platform-config` writes `ControllerConfig.h` and `KernelConfig.h`, but the reference input layer does not include them,
  so its layout presets change nothing.

## Text, network, threads and system events

- **Text:** `OSK` wraps the asynchronous system keyboard (`platform-config --keyboard` picks system, in-game or stub).
- **Network:** `Socket` is real TCP over XNet with the security bypass, for a multiplayer client. It may only connect on a
  modified console and may not work under an emulator.
- **Threads:** `start()` on a plain `Thread` subclass does nothing (background daemons that froze the first menu frame). A thread
  built around a `Runnable` runs it at once, on the caller. Only the three network threads are real OS threads.
- **Guide and sign-in:** `Display.update()` drains notifications. While the Guide is open it does not return, so the game stalls
  and music is silenced, as certification requires.
- **Player name:** the signed-in gamertag, cleaned to letters, digits and `_`.

## Bug classes

Most are a Java guarantee that disappears in translation. `java report` has 21 rules.

| Class | Symptom | Avoid it (rule) |
|---|---|---|
| `new T[n]` uninitialised | Air became opaque, sky light blew up, world generation took minutes | `new T[n]()` (`uninit-array`) |
| Dropped `this(...)` delegation | Every block id 0, empty chunks | Copy the body: C++03 cannot delegate (`ctor-stub`) |
| Static init order across files | Null `Material*` in world generation | `cbj_initAll()` (`static-init-order`) |
| Virtual call in a constructor | The base's version ran | `virtual-call-in-ctor` |
| Null where Java threw | Null `Block*` for an unregistered id, the commonest crash | Guard (`null-deref-getter`, `null-deref-field`) |
| Index past a fixed array | A chunk `y` of 128 corrupted the heap, crash much later | Bounds-check; **no rule checks this** |
| Owning type copied by value | Double free | `rule-of-three`, `value-copy-owner` |
| `map[key]` on read | Inserts a default where `get` returns null | `map-read-insert` |
| `throw` under an emulator | Did not unwind, code after it ran | `throw-fallthrough` |
| Raw cast over serialised bytes | Byte-swapped saves | `endianness` |
| Silent no-op | A feature missing with no sign | `CBJ_UNHANDLED` reports once, `CBJ_NOOP(reason)` marks a reviewed one (`silent-dispatch`) |

To find heap corruption, add a `malloc` and `free` on the process heap around each phase: the console heap validates on free, so
the last log line before its message names the phase. The CRT's heap check looks at another heap and sees nothing.

The older record, as of 3.0.0: [the Java platform notes](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/java/platform-notes).
