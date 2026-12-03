[Documentation](../README.md) / Xbox 360

# Java games on Xbox 360

This page covers how a Java game converted by `codebreaker java port --platform xbox360` runs on the console: what the platform
layer provides, how each part works, the bugs that cost the most time, and what has not been checked on a console. For the
commands, see the [Java guide](../guides/java.md). For memory, see [Java memory](../design/java-runtime.md).

## At a glance

| Question | Answer |
|---|---|
| What the converter writes | C++03 that still calls LWJGL-style classes, with a hand-written platform layer under them |
| Where the layer is | `config/java/platform` (`canonical/`, `reference/`, `companions/`, `pc/`) |
| Graphics | One OpenGL 1.x state machine, drawn with shaders on Direct3D 9 |
| Controller, audio, saves | XInput2, a bridge to XACT3, and a `Save:` mount |
| The biggest limit | No run of a converted game on a console is recorded in this repository |

**Jump to:** [How the layer is built](#how-the-layer-is-built) · [Starting up](#starting-up) · [Build](#build) ·
[Rendering](#rendering) · [Input](#input) · [Audio](#audio) · [Files and saves](#files-and-saves) ·
[Bug classes](#bug-classes-and-how-to-avoid-them) · [Status](#status)

## How the layer is built

The converter turns the game's Java into C++03 that still calls LWJGL-style classes (`Display`, `GL11`, `Keyboard`, `Mouse`,
`SoundSystem`, `File` and so on). Each call needs a real class under it. The hand-written layer is in `config/java/platform`:

| Folder | Holds |
|---|---|
| `canonical/` | The Java runtime classes (`JArray`, `JavaString`, `JList`, `File`, the streams, `Thread`, `Random` ...). One definition each, for every platform. |
| `reference/` | The Xbox 360 layer: files named `<Name>.reference.h` and `.cpp`. Each replaces the no-op stub of the same name. |
| `companions/` | Game-independent code copied as it is: `Common.h`, `Textures`, `Tesselator`, `XactAudio`, `HeapTrack`, `ThreadPool.h`, `J2xPool.h`. |
| `pc/` | The PC variants: SDL2 and OpenGL, and one folder for each Direct3D API. |

Which class replaces which, and what it does on the console:

| The game calls | Replaced by | On the console |
|---|---|---|
| `Display` | `Display.reference` | Makes the Direct3D 9 device and presents each frame |
| `GL11`, `GL13`, `GLU` | `GL11.reference` over `GpuD3D9.reference` | OpenGL 1.x as a state machine, drawn with shaders |
| `Keyboard`, `Mouse`, `Controllers` | `Input.reference` | The controller, through XInput2 |
| `SoundSystem` | `Audio.reference` and `XactAudio` | A bridge to XACT3 |
| `File`, streams, `DataInput`, resources | `FileIO.reference` and the canonical streams | Win32 file calls on `game:\Content` and `Save:` |
| `ImageIO`, `BufferedImage` | `ImageIO.reference` | PNG decoding with D3DX |
| `ByteBuffer`, `FloatBuffer`, `IntBuffer` | `NIOBuffers.reference` | One byte store with typed views |
| `Socket` | `Socket.reference` | Winsock over XNet |
| `Thread` | `Thread.reference` | Gated: see below |
| (no Java class) | `SysNotify`, `Save360`, `OSK`, `XboxUser`, `Mipmaps` | Guide events, the save mount, the system keyboard, the gamertag, mip levels |

A converted project gets the references that fit, the companions, and an entry point written from the game's own `main` (or, for a
`Runnable` shell such as an applet, its `run`). Some things are left out or changed on purpose:

- A reference that would collide with a class the game defines itself is left out (the game's class wins).
- `ZipFile`'s reference is not used (the converter's stub stays): a console game has one built-in texture pack.
- The game's textures and resources go to `Content`.
- `Random` is Java's own 48-bit generator, so a seed gives the PC game's world. The first hand port used another generator and made
  different worlds.

## Starting up

The game starts in this order:

```mermaid
flowchart LR
    A["main()"] --> B["Display::create()<br>Direct3D device"]
    B --> C["HeapTrack::start()"]
    C --> D["j2x_initAll()<br>static initialisers in order"]
    D --> E["the game's main or run()"]
```

- **The device comes first.** The title claims the global Direct3D device before the emulator's asynchronous shader-cache thread can.
  Created late, it loses that race and trips an "already active D3D device" assertion.
  - The game's own later `Display.create()` does nothing, and `setDisplayMode` is ignored once the device exists.
- **Static initialisers run from one generated call.** C++ gives no order across files, and a skipped initialiser leaves a null
  registry that is used at the first block. `j2x_initAll()` runs every class's `static {}` blocks in dependency order. If a boot
  crash traces to a null static, fix the order there.
- **Debug output** goes through `DbgPrintF`, which exists only in builds with `J2X_DEBUG` (Debug and CodeAnalysis).
  - Call it only for sparse one-shot events such as boot checkpoints and caught errors: per-tick calls once flooded the log to
    several gigabytes and crashed the host.
  - `java debug` writes one switchable debug file (`Debug.h`, `Debug.cpp`, `DEBUG.md`).
  - `HeapTrack` is off by default because it distorts timings. Turn it on (`J2X_HEAPTRACK=1`) to hunt a leak.

## Build

`java port` and `java convert --project` write a Visual Studio solution with one project from `config/java/console/templates`.
`java build SLN` runs MSBuild on it (setting `msbuild`, default configuration Release, platform `Xbox 360`).

> [!IMPORTANT]
> The Xbox 360 SDK must be found (setting `xbox360_sdk`, the `XEDK` environment variable or the usual install folder), or the
> conversion is refused.

The project has six configurations:

| Configuration | Notes |
|---|---|
| `Debug`, `CodeAnalysis` | Retail-linked, with `NDEBUG` and `J2X_DEBUG`. `CodeAnalysis` adds static analysis. See below the table |
| `Profile`, `Profile_FastCap` | Call-attributed profiling (`Callcap`, `Fastcap`) with the instrumented libraries |
| `Release`, `Release_LTCG` | Optimised. The second also does link-time code generation |

**Retail-linked** means `Debug` and `CodeAnalysis` use the retail system libraries and the static C runtime, never the `*d.lib`
debug runtimes. The target is a retail or modified console, not a development kit. The debug runtimes need development-kit-only
services, and under an emulator they trip the assertion `*VdGlobalDevice == NULL`. Optimisation is off and the PDB is full, so they
are still debuggable.

Rules from this:

- Turning application debugging on must never pull in the debug system libraries (it is a separate switch, `J2X_DEBUG`).
- A retail-linked build must not set call-attributed profiling, whose hooks only the instrumented libraries resolve.
- Exceptions are on (`/EHsc`) in every configuration, and RTTI is on in Debug, Release and Release_LTCG: the converted code uses
  `typeid`.

Beside the code, four more commands prepare the game's data:

- **`java assets`** copies the game's textures into `Content` as 32-bit RGBA PNG (the loader needs it).
- **`java xact`** makes the audio banks.
- **`java achievements`** writes the achievements for the console (`retail` budget 1000 points and 99 achievements, or `arcade` 200
  and 12).
- **`java platform-config`** records the choices for the controller, the keyboard and the save storage.

## Rendering

The console's GPU has no fixed-function pipeline: a draw with no vertex shader is rejected. So the OpenGL layer cannot be a thin
shim over render states.

- **One layer, many APIs.** `GL11.reference.cpp` is the whole OpenGL 1.x state machine and knows no graphics API. A backend
  (`Gpu.reference.h`) draws what it decides.
  - `GpuD3D9.reference.cpp` serves the console and the PC's Direct3D 9. Other backends serve Direct3D 7, 8, 10, 11 and 12 on the PC.
  - Every API draws the same picture because the maths is decided once.
- **What the layer covers:**
  - modelview, projection and per-unit texture matrix stacks;
  - two-light lighting with colour material, flat and smooth shading, and linear, exp and exp2 fog;
  - two texture units with four texture environments, and the alpha test with every comparison;
  - blending, depth, colour mask, face culling, polygon offset and the scissor box;
  - immediate mode, vertex arrays and display lists, and selection mode;
  - texture sub-images, mip levels and `glReadPixels`.

  A call it cannot honour reports itself once (`J2X_UNHANDLED`) instead of doing nothing.
- **Shaders.** `GpuShaders.reference.h` holds fixed-function GL as HLSL: the vertex stage (transform, texture matrices, lighting,
  flat-shading values, texture-coordinate generation) and the fragment stage (texture environments, alpha test, fog).
  - The Direct3D 9 backend wraps them in shader model 3.
  - The alpha test lives in the fragment stage because the console ignores the render-state alpha test. Cutout blocks (leaves,
    glass) depend on it.
- **Geometry** from every source becomes one 60-byte vertex format. `glBegin` to `glEnd` batches are coalesced into one draw. The
  GL layer keeps matrices in GL's own convention and converts to the API's (depth 0 to 1, pixel centres) only at draw time.
- **Display.** The backbuffer is at least 1280 by 720 (the console's minimum HD size; a smaller request is raised and reported, so
  the game's projection matches), `X8R8G8B8`, with a `D24S8` depth buffer, 60 Hz and an immediate present. `Display.update()` drains
  system notifications, reads the controller and presents.
- **Textures.** PNGs are decoded with D3DX. The console's plain `A8R8G8B8` is tiled, so textures are made `LIN_A8R8G8B8` and a linear
  copy lands as the GPU samples it.
  - The terrain atlas loads with three pre-baked mip levels, made per tile so neighbouring tiles do not bleed into each other,
    when those images are present.
  - The `Textures` companion holds 128 textures by path.

Lessons from the first ports, kept in `GL11.reference.cpp` and `GpuD3D9.reference.cpp`:

- Read pixel bytes as bytes and packed colours as ints, never one as the other (`tex-endian-byte-read`, `color-endian-int-read`).
  The console is big-endian; reading a byte-array pixel as a word gave red noise.
- Flip the viewport's Y from the real target height: GL's origin is bottom-left, the API's is top-left.
- Refuse a vertex count past one million as corrupt (`runaway-vertex-count`) instead of allocating for it.
- Make GPU resources only out of a scene, and never release or lock one that is still bound (`vb-released-while-bound`): doing so
  corrupted the runtime and collapsed the frame rate.
- Shadow the device state and send only changes: the console's runtime validates every call.

## Input

One controller (user 0) is read once per frame by `Input::poll()`, called from `Display.update()`. It rebuilds a virtual keyboard and
mouse that the faithful Java input code reads, so the game's own logic runs unchanged. Look deltas go through `MouseHelper`, so the
game's sensitivity curve is applied once.

| Control | In the world | In a screen |
|---|---|---|
| Left stick | Move (analog, plus W, A, S, D past half deflection) | Move a free cursor over every screen |
| Right stick | Look (`Mouse.getDX`, `getDY`) | — |
| D-pad | — | Nudge the cursor in container screens; discrete menu steps elsewhere |
| A | Jump (Space) | Left click at the cursor |
| X | Not mapped | Right click (split a stack, place one item) |
| B | Drop item (Q) | Back (Escape) |
| Y | Inventory (E) | — |
| START | Pause (an Escape key event) | Back (Escape) |
| BACK | Chat (a T key event, multiplayer) | — |
| RT, LT | Attack or break (mouse button 0), use or place (button 1) | — |
| LB, RB | Previous, next hotbar slot (mouse wheel) | — |
| L3 | Toggle the third-person camera (an F5 key event) | — |
| R3 | Sneak (Left Shift) | — |

The values are in `InputConfig` in `Input.reference.h`:

- Stick dead zone 0.24, trigger threshold 0.12.
- Cursor speed 650 pixels per second and look speed 750 pixels per second at full deflection (about 112 degrees per second before
  the game's own curve).
- Both speeds are per second, scaled by the real frame time. They were per frame at first, and a build running at hundreds of
  frames per second turned the camera ten times too fast.
- The game opens its pause menu from a key event, not from key state, so START, BACK and L3 push a one-shot key event on a rising
  edge, and the hotbar steps are mouse-wheel events.

Three more points:

- **Held buttons across a screen change.** Closing a menu with B must not drop an item. When the mouse is grabbed again, the layer
  samples the pad and pre-seeds the in-game meaning of held face buttons (A, B, Y, R3), so no false press appears.
- **Menus** work by construction: the game's `drawScreen` receives the cursor position, so the hovered button highlights and A is a
  click. The container screens also show the `Pointer.png` cursor. `controller-nav` adds D-pad navigation to `GuiScreen`.
- **Not provided:** a second controller, hot-plugging, and an invert-look or southpaw option in the reference layer.

## Audio

The generated `SoundManager` keeps Java's sound state machine and calls a paulscode `SoundSystem`. On the console that class is
replaced by `Audio.reference`, a bridge to XACT3 (`XactAudio`), so the game code is unchanged.

- **Cues.** A sound's name (`step.grass3`, `random.click1`) maps to the bank's short cue name (`step_grass`, `dig_stone3`,
  `random_click`) by `toCue()`; a name with no cue is skipped. A cue that is mapped but not authored in the bank plays nothing.
- **Banks.** `game:\Content\Audio\sounds.xwb` and `.xsb`, and `music.xwb` and `.xsb`. `java xact` dumps a bank, builds banks from the
  game's sounds, and reports coverage and matches.
  - It writes `convert_audio.bat`, which uses ffmpeg, and `build_banks.bat`, which uses the SDK's bank builder. `--run` runs them.
  - The console has no Ogg decoder, so sounds are converted to a format the banks take. `CodecJOrbis` stays a no-op.
- **Music** is a playlist (`calm1`, `calm2`, `calm3`) driven by the `BgMusic` channel; `playing("BgMusic")` is real, so the game's
  scheduler advances. XACT is pumped on its own thread, pinned to hardware thread 5.
- **The silent-game bug.** The generated `SoundManager` gates every sound on the Ogg sound pool, which is empty on the console, so all
  effects and the music were silent.
  - `sound-fix` removes that guard and routes the name to the cue (`sfx-bypass`, `music-bypass`).
  - It recognises the guard's structure, so one pass covers Alpha, Beta and Indev.
- **Limits.** Sound is 2D and fire-and-forget. Volume is a gate (music mute works; per-cue volume is dropped). Pitch is disabled:
  `playSFXWithPitch` plays the plain sound. Streaming ambience plays once and does not loop unless the cue loops in the bank.

## Files and saves

- **Resources.** A Java resource name such as `/terrain.png` becomes `game:\Content\terrain.png` (one leading slash dropped, `/` to
  `\`), with a fallback to the file name alone for an asset flattened out of a folder. `game:` is read-only: assets only.
- **Streams.** `File` has `length`, `renameTo` and a `mkdirs` that creates each missing level.
  - `mkdir` and `mkdirs` return true even when the create fails, because Java callers treat false as fatal and `game:` is
    read-only.
  - `FileOutputStream` buffers and writes when it is closed, so an unclosed stream loses the file.
  - There is no temporary-file-then-rename: a crash during a write corrupts that one file.
- **Byte order.** The console is big-endian. `DataInput` and `DataOutput` assemble every value one byte at a time, most significant
  first, so NBT is the same on any host.
  - Never replace this with a `memcpy` or a cast over a serialised buffer; every save would be byte-swapped.
  - A float or double is safe only because its integer bits are assembled first.
  - The NIO vertex buffers are the opposite: native order on purpose, because the same machine writes and reads them.
- **Compression.** The console SDK has no gzip. `GZIPOutputStream` writes a valid gzip stream made of stored (uncompressed) blocks,
  and `GZIPInputStream` reads real deflate (`Inflate.reference.cpp`).
  - So a game whose Java code uses gzip streams, as Minecraft's NBT does, writes gzip files that are larger than a PC's.
  - Reading a PC world on a console was not tested.
  - A comment in `FileIO.reference.h` still says saves are raw; it is out of date.
- **The `Save:` mount.** `Save360` shows the device selector, creates a saved-game content package and mounts it as `Save:`, then plain
  file calls work on it.
  - It write-tests the volume before trusting it and guards against two threads entering the selector.
  - A package is not durable until `Save360_Flush()` runs, and it falls back to `game:\` when there is no profile.

## Text, network, threads and system events

- **Text.** There is no keyboard. `OSK` wraps the system keyboard (asynchronous; the screen polls once per tick).
  - `java platform-config --keyboard` chooses the system keyboard, an in-game one or a stub.
  - The sign editor's use of `OSK` was an overlay, which is not in the repository.
- **Network.** `Socket` is a real TCP socket over Winsock and XNet, for a game's multiplayer client. It starts XNet with the
  security bypass so the console will talk to a PC host. By the file's own note this may connect only on a modified console, and it
  may not reach the network under an emulator.
- **Threads.** `Thread.start()` does nothing for a plain `Thread` subclass (the dead daemons: stats, downloads, the timer hack),
  because starting them for real froze the first menu frame.
  - A thread built around a `Runnable` runs it at once, which is how RubyDung's `new Thread(this).start()` works.
  - Only the three network threads (connect, reader, writer) start real OS threads.
- **System events.** The console reports the Guide opening, sign-in and controller changes through a queue. `SysNotify` drains it
  from `Display.update()`.
  - While the Guide is open the call does not return: the game loop stalls, no new sound starts, and a hook silences music that is
    already playing.
  - This is a certification rule, and it needs nothing from the game.
- **Profile.** `XboxUser` returns the signed-in gamertag, cleaned to letters, digits and `_`, for the player name.

## Bug classes and how to avoid them

The first hand port crashed hard where the JVM would have carried on. Most classes are a Java guarantee that disappears in
translation. `java report` has 21 rules; these are the ones that cost the most.

| Class | What it looked like | Avoid it |
|---|---|---|
| Uninitialised array (`new T[n]`) | Garbage in a per-block table made air opaque: sky light blew up, world generation took minutes, the player spawned buried | Always `new T[n]()`. Rule `uninit-array` |
| Dropped `this(...)` delegation | Every block got id 0, so chunks generated empty | C++03 has no delegating constructors: replicate the body. Rule `ctor-stub` |
| Static initialisers across files | A block captured a null `Material*` and crashed in world generation | `j2x_initAll()`. Rule `static-init-order` |
| Virtual call in a constructor | The base's version ran, so the wrong opacity was recorded | Rule `virtual-call-in-ctor` |
| Null where Java threw | A null `Block*` for an unregistered id, the commonest crash | Guard it. Rules `null-deref-getter`, `null-deref-field` |
| Index past a fixed array | A chunk's `y` of 128 or more wrote past a 32,768-byte array and corrupted the heap, with a crash much later | Bounds-check hot-path fixed arrays. **No rule checks this yet** |
| Owning type copied by value | Double free, an intermittent access error | Rules `rule-of-three`, `value-copy-owner` |
| `map[key]` on read | Reading inserts a default where Java's `get` returns null | Rule `map-read-insert` |
| `throw` | Under the emulator a `throw` did not unwind, so the code after it still ran | Rule `throw-fallthrough` |
| Raw cast over serialised bytes | Saves byte-swapped | Byte-at-a-time codecs. Rule `endianness` |
| A silent no-op | A feature missing with no sign | `J2X_UNHANDLED` reports once; `J2X_NOOP(reason)` marks a reviewed no-op. Rule `silent-dispatch` |

To find where a heap is being corrupted, the first port poked the real process heap with a `malloc` and `free` around each phase.

- The console heap validates on free, so the last log line before the validator's message names the phase that did the damage.
- The CRT's own heap check looks at a different heap and sees nothing. Calling the validator directly does not link.
- This was done in the old hand port and was not re-run for this page.

## Status

> [!WARNING]
> **No run of a converted game on a console is recorded in this repository.** The old notes' hardware checks are not recorded as
> done: the look speed and Y sign and the dead zones; the winding and mirror of the projection; `Save:` durability across a power
> cycle; the asset paths on the disc; cue coverage in the banks and music advancing; a network connection; the system keyboard.

- CodeBreaker's own build does not compile the Xbox 360 files in `reference/` (they need the Xbox 360 SDK); its tests check which
  files a conversion picks and writes. The PC variants are built and run by the Minecraft runs.
- Nothing in the repository calls `Save360_Init`, `Save360_Flush` or the emitted `Kernel_OpenSave`. Whether a conversion saves worlds
  depends on game code or an overlay that is not in the repository.
- `java platform-config` writes `ControllerConfig.h` and `KernelConfig.h`, but the reference input layer does not include them
  (checked 2026-11-30), so the layout presets do not change it.

The full record, as of 3.0.0: [the Java platform notes](https://github.com/mrtitanic777/CodeBreaker/tree/v3.0.0/docs/java/platform-notes).
