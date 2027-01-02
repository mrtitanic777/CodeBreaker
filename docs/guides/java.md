[Documentation](../README.md) / Guides

# Java programs

What CodeBreaker does with Java programs and how to run it. The tools are `codebreaker java <tool>`; `codebreaker java --help` lists
them and `codebreaker java <tool> --help` gives each one's options.

## At a glance

| Question | Answer |
|---|---|
| What goes in | A jar, a decompiled game folder, a Java source folder or a Minecraft workspace |
| What comes out | A C++ project for the PC (CMake) or for Xbox 360 (Visual Studio), built when the tools are there |
| The main command | `codebreaker java port INPUT` |
| What you need | A JDK 11 or newer and a C++ compiler; for Xbox 360 also the Xbox 360 SDK. A translation has Java 21's character tables: run on a newer JDK, the original can know a few characters more |
| How well it works | All 87 Indev, Alpha and Beta Minecraft versions ran on all seven PC graphics options (2026-11-27), by a harness that is not in the repository |
| The biggest limit | No converted Xbox 360 program is recorded as run on a console |

**Jump to:** [What it does](#what-it-does) · [What you need](#what-you-need) · [Converting](#converting-a-program) ·
[After](#after-a-conversion) · [Minecraft](#minecraft) · [Memory](#memory-in-converted-programs) · [Limits](#limits)

## What it does

| You have | Use | You get |
|---|---|---|
| A jar, a decompiled game folder, a Java source folder or a Minecraft workspace | `java port INPUT` | A C++ project, built when the tools are there |
| Java source and a target platform | `java convert SRC OUT` | C++03 files with a conversion report |
| `.class` files or a `.jar` of any program | `java fernflower SOURCE OUT` | Java source, from CodeBreaker's C++ port of Fernflower (the same text the original writes) |
| A Minecraft version id | `java decompile VERSION WORKSPACE` | That version's source: downloaded, remapped, decompiled, patched |
| Java source | `convert FILE --to LANG` | C, C++17, C#, Go or Rust, proved by running both ([Translator](../design/translator.md)) |

The window's Convert page also takes a Java game's folder (a Minecraft workspace, decompiled game or source tree): it converts it for
the PC to C++03 and builds it. It does not take a `.jar`.

`java port` decompiles a class jar, converts to C++03, adds the platform layer and project files, and builds.

## What you need

| For | You need | Setting |
|---|---|---|
| Any Java front end work | A JDK 11 or newer, found from `JAVA_HOME`, the usual folders or `PATH` | `java` |
| Libraries the source is built against | Their jars | `java_libs` |
| Checking and building converted classes | A C++ compiler (`g++` by default) | `host_cxx` |
| A PC build | CMake, SDL2, libvorbis, and MinGW-w64 or Visual Studio | |
| An Xbox 360 build | The Xbox 360 SDK and MSBuild | `xbox360_sdk`, `msbuild` |
| `java decompile`, `convert --mc-version` | A network connection | |

A console target is refused when its SDK is not found (`java sdk xbox360` says what it finds). Per-game hand fixes laid over a
conversion come from the folder the `java_overlays` setting names. `codebreaker settings` shows the settings
([What isn't in the repository](../development/not-in-repo.md)).

## Converting a program

```powershell
codebreaker java port C:\games\mygame.jar --platform pc --graphics d3d11
codebreaker java port C:\games\myproject --platform xbox360 --out C:\ports\myproject
```

A jar of classes must be named after its Minecraft version (such as `a1.2.6.jar`), and decompiling it needs the network. A source jar
is just unpacked. The game's textures and sounds are copied into `Content`. For Xbox 360 it also writes the platform config and
solution, makes XACT audio banks when there are sounds and maps the achievements. The result goes to
`<input folder>\<input name>-converted` unless `--out` says otherwise (the one-file program: on the desktop); `--no-build` stops before the build.

| `--graphics` (PC) | Notes |
|---|---|
| `opengl` (default) | The game's own OpenGL, through SDL |
| `d3d9`, `d3d10`, `d3d11`, `d3d12` | The GL layer the Xbox 360 build uses, on that Direct3D |
| `d3d7`, `d3d8` | The same layer on those fixed-function APIs. Windows has them for 32-bit only, so this needs a 32-bit MinGW-w64 (on `PATH` or `msys64\mingw32`) or Visual Studio's Win32 platform |

`java convert` works on source only and writes C++03 unless `--cpp-std` says otherwise. `--edition` forces the Minecraft profile
(rubydung, indev, infdev, alpha, beta, release) when the code does not tell.

## After a conversion

- **`java report OUT`** lists crash-class findings, the places Java's guarantees are lost in C++: 21 rules (an array allocated without
  `()`, a constructor that does nothing, a virtual call in a constructor, a cross-file static initialiser, a raw cast over a binary
  buffer and others).
- **`java worklist OUT`** compiles every `.cpp` with the host compiler and lists failures, worst last.
- **Static initialisers** run in dependency order from one generated `cbj_initAll()`, because C++ gives no order across files.
- **Classes are checked beside the JVM:** a Java source folder is a module, each class compiled alone, and its methods with plain
  parameters run on the same inputs in the JVM and natively with exact comparison. `check FILE --java` goes Java to C++ to Java and
  compares the two. A jar is not a module: decompile it first.
- **Console tools** for working by hand: `platform-config`, `assets`, `xact`, `achievements`, `project-layout`, `vcxproj`, `build`,
  `debug`. How they fit is in [Java games on Xbox 360](../xbox360/java-ports.md).
- **Minecraft fixes** are applied during conversion: everywhere the applet's web ping is removed (it sends "Create" back to the menu);
  for Xbox 360 also the sound bypass, controller menu navigation, a chunk-rebuild budget and a guard for the hurt camera's 0/0. The
  tools `sound-fix`, `controller-nav`, `render-fix`, `applet-ping` apply them to a converted tree by hand.

## Minecraft

All 87 versions from Indev of 2009-12-23 to Beta 1.9-pre5 converted from scratch, built and played off-screen on all seven PC
graphics options (2026-11-27), driven by scripted menu clicks from a harness that is not in the repository.

```powershell
codebreaker java decompile a1.2.6 C:\work\ws\a1.2.6
codebreaker java port C:\work\ws\a1.2.6 --platform pc --graphics opengl
```

Traps:

- A **server that cannot be downloaded** (Beta 1.1_01's no longer matches its checksum, 2026-12-31) stops `java decompile`, though a
  conversion needs only the game: `--side client` leaves the server out.
- A **stale workspace** hides remap fixes: after a mapping change delete it and decompile again.
- **32-bit crashes** a debug build does not show: suspect the compiler first. GCC 16's identical-code folding merged a static method
  into a member function (thiscall); the generated CMake passes `-fno-ipa-icf` for 32-bit programs.
- A **timeout under load** is not a bug: with five runners on 16 cores the game ran at about 11 frames per second.

**Later versions** (not checked again): the version list (`mcphackers.org`) had mappings for 1.0.0, 1.1, 1.2.3, 1.2.4, 1.2.5 and
1.5.2 and none for 1.3, 1.4 or 1.6 onward, which would come out obfuscated. No release was tried. Estimated work: 1.0 to 1.5.2 use the
same OpenGL 1.x and LWJGL 2 but add villages, the End, 1.3's integrated server and 1.5's stitched texture atlas (sub-image updates and
mip levels); 1.6 to 1.12 add a new asset system, resource packs, framebuffer objects and vertex buffers; 1.13 and later are
data-driven with a newer LWJGL, and from 1.17 need a GL 3.2 core layer with shaders.

## Memory in converted programs

Arrays (`JArray`) count their references and free themselves. Every other object is reached through a raw pointer, so a PC build has a
**conservative mark-sweep collector** (`config/java/platform/pc/companions/CbjGc.cpp`, Windows x86 and x64) that replaces global
`operator new` and `operator delete`. There is none on Xbox 360: a converted console program frees only what the converter's
ownership analysis deletes. (This is the Java lane's build; the translator's C and C++17 memory is in
[the translator](../design/translator.md#memory).)

**Why this design.** Reference counting would turn every pointer store into two interlocked operations, leak cycles and change every
field, local and signature. Precise tracing needs a trace method per class and traceable containers, and still a conservative stack
scan. Replacing the allocator leaves field access, calls, array access and the converter unchanged. It does not move blocks, so raw
pointers stay valid. Any word that looks like a pointer into a block (interior pointers too) keeps it alive. An explicit `delete`
still frees at once, and no destructor runs for a collected object.

**How it works.**

- **Heap:** 48 block sizes from 16 bytes to 128 KB, each in a scanned and an "atomic" (never scanned) kind. Segments of 256 KB or more
  from `VirtualAlloc` with allocated and marked bitmaps; larger blocks are regions of their own (16 MB of freed ones kept); a
  two-level page map finds an address's segment.
- **Allocation** needs no lock: a thread claims about 16 KB of free blocks of a size and hands them out from its cache.
- **Atomic blocks** (scalar `JArray`s, NIO bytes, decoded audio, through `cbjAllocAtomic`) keep chunk data and pixel and sample
  buffers from being scanned or mistaken for pointers.
- **When:** the allocating thread collects when live bytes have grown by half, and by at least 64 MB (32 MB in 32-bit). `System.gc()`
  collects at once.
- **Roots:** the program image's writable sections, and registers and stack of every attached thread (attached on first allocation, at
  `Thread` start, or by the attach hook the SDL audio callback calls).
- **Stop the world:** the collector suspends the other threads and marks; the marker calls nothing that takes a lock (no `malloc`, no
  stdio). Collections wait while a `Thread` is starting, when its object is reachable only through the new OS thread's argument.

**What must hold.** Every reference is in a scanned place (an attached stack or register, a static, or a block of this heap): memory
from `malloc`, the OS or a DLL is not scanned, and the runtime keeps no references there. The C++ library must allocate through the
replaced `operator new`, so MinGW builds link libstdc++ statically (a DLL libstdc++ allocates strings with its own). Pointers must
not be hidden (XOR-ed or compressed).

| Variable | Effect |
|---|---|
| `CBJ_GC=0` | Never collect; the heap only grows |
| `CBJ_GC_LOG=1` | Each collection to stderr: pause, live bytes before and after, what reached them, what is held from the OS |
| `CBJ_GC_LOG=2` | Also where the process's private memory is, at each collection and new high |

**Measured 2026-11-27** on a busy 16-core machine, not since. Allocation, collector against C heap, milliseconds, 64-bit, best of
three:

| Test | MinGW GCC | MSVC |
|---|---|---|
| 20 M small objects dropped (against made and deleted on the C heap) | 430 / 889 | 242 / 960 |
| 20 M small objects made and deleted | 892 / 853 | 374 / 960 |
| 200 k `int[8192]` temporaries | 53 / 59 | 49 / 67 |
| 4 threads, 5 M small objects each | 238 / 362 | 162 / 378 |

Peak private memory in MB, before and after the collector, each run converting, building with MinGW, entering a world, walking,
opening the inventory and quitting cleanly. The Direct3D 8 column lists one number per run:

| Version | Direct3D 8 (32-bit) | OpenGL (64-bit) | Direct3D 11 (64-bit) |
|---|---|---|---|
| in-20091231-2255 | 1542, 3630 (killed at 600 s), 376 to 475, 489, 479 | - | - |
| in-20100110 | 300, 285, 199 to 282, 228, 228 | 344 to 332 | 1200 to 1327 |
| a1.2.6 | - | 876 to 513 | 802 to 685 |
| b1.7.3 | - | 832 to 478 | 803 to 775 |
| b1.8.1 | - | 901 to 564 | 1017 to 837 |
| b1.9-pre5 | - | 682 to 488 | 709 to 603 |

The longest pause is **30 to 110 ms on 64-bit** (marking about 150 to 250 MB of live objects) **and up to 275 ms on 32-bit**; in
in-20091231-2255 the pauses add up to 0.2 to 0.4% of the run. Most of a Direct3D 11 program's peak is the driver's. Watch peak memory
most in 32-bit builds.

## What is not in the repository

No game code (no decompiled `net.minecraft` tree), no game assets, and no platform SDK headers, libraries or documentation. The
converter works on Java source you supply, the asset tools on files you own, the console build on an SDK you installed. Third-party
class and API names appear as data so they can be recognised. `java decompile` takes the version list, jars and assets from the
network; that code is a port of the original tool's setup (MIT licence, files beside it in
`subsystems/Java/src/projects/minecraft/prep`).

## Limits

- **Java 9 or newer:** methods that join text with `+` may not be recovered by `java fernflower`. They are marked
  `Couldn't be decompiled` and the command still exits with 0. `java convert` takes no `.class` or `.jar`.
- **`char` is an unsigned 8-bit value** in converted code and strings are 8-bit: a character above 255 cannot be held.
- **The Java-to-C writer uses Visual Studio's bundled clang,** else `gcc`.
- **Converted Xbox 360 programs are not recorded as run on a console;** see the open checks in
  [Java games on Xbox 360](../xbox360/java-ports.md).
- **No rule yet flags an unchecked index into a fixed-size array,** the class of bug behind a heap corruption in an early hand port.
- **`ControllerConfig.h` is written but nothing in the platform layer reads it,** so the layout presets of `java platform-config` do
  not change the reference input layer.
- **Java memory pauses** stop the world (above).
- The limits of `--to` are in [Languages](../design/languages.md).
