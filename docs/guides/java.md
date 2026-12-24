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
| What you need | A JDK 11 or newer, and a C++ compiler. An Xbox 360 build also needs the Xbox 360 SDK |
| How well it works | All 87 Indev, Alpha and Beta Minecraft versions ran on all seven PC graphics options (2026-11-27), by a harness that is not in the repository |
| The biggest limit | No converted Xbox 360 program is recorded as run on a console |

**Jump to:** [What it does](#what-it-does) · [What you need](#what-you-need) · [Converting a program](#converting-a-program) ·
[After a conversion](#after-a-conversion) · [Minecraft](#minecraft) · [Limits](#limits)

## What it does

Pick the row that matches what you have:

| You have | Use | You get |
|---|---|---|
| A jar, a decompiled game folder, a Java source folder or a Minecraft workspace | `java port INPUT` | A C++ project for the PC (CMake) or for Xbox 360 (Visual Studio), built when the tools are there |
| Java source and a target platform | `java convert SRC OUT` | C++03 files (`.h` and `.cpp`) with a conversion report |
| `.class` files or a `.jar` of any program | `java fernflower SOURCE OUT` | Java source, from CodeBreaker's C++ port of Fernflower (the same text the original writes) |
| A Minecraft version id | `java decompile VERSION WORKSPACE` | The version's Java source, downloaded, remapped, decompiled and patched |
| Java source | `convert FILE --to LANG` | C, C++17, C#, Go or Rust, proved by running both ([Translator](../design/translator.md)) |

The window's Convert page also takes a Java game's folder (a Minecraft workspace, a decompiled game or a Java source tree). It runs
`java port` for the PC with C++03 output, then builds the project. A `.jar` is not taken there: use the commands above.

The steps `java port` takes:

```mermaid
flowchart LR
    I["jar, game folder,<br>source folder or workspace"] --> D["decompile<br>(a class jar only)"]
    D --> C["convert to C++03"]
    I --> C
    C --> P["platform layer<br>and project files"]
    P --> B["build"]
```

## What you need

| For | You need | Setting |
|---|---|---|
| Any Java front end work | A JDK, version 11 or newer (`java` and `javac`); found from `JAVA_HOME`, the usual install folders or `PATH` | `java` |
| Libraries the source is built against | Their jars | `java_libs` |
| Checking converted classes, and building them | A C++ compiler (`g++` by default) | `host_cxx` |
| A PC build | CMake, SDL2, libvorbis, and MinGW-w64 or Visual Studio | — |
| An Xbox 360 build | The Xbox 360 SDK, and MSBuild to build the solution | `xbox360_sdk`, `msbuild` |
| `java decompile` and `convert --mc-version` | A network connection | — |

- A console target is refused when its SDK is not found; the PC is not gated. `java sdk xbox360` tells you what it finds.
- Per-game hand fixes laid over a conversion (overlays) come from the folder the setting `java_overlays` names. There is no default
  folder.
- [What isn't in the repository](../development/not-in-repo.md) lists the settings. `codebreaker settings` shows them.

## Converting a program

Two examples, one for the PC and one for Xbox 360:

```powershell
codebreaker java port C:\games\mygame.jar --platform pc --graphics d3d11
codebreaker java port C:\games\myproject --platform xbox360 --out C:\ports\myproject
```

`port` works out what the input is and takes the steps itself:

1. Unpack a source jar, or decompile a jar of classes. The jar must be named after its Minecraft version, such as `a1.2.6.jar`,
   and decompiling needs the network.
2. Convert the Java to C++.
3. Write the project, and copy the game's textures and sounds into `Content`.
4. Build. For Xbox 360 it also writes the platform config and the solution, makes the XACT audio banks when the game has sounds,
   maps the achievements, and builds when MSBuild is set up.

The result goes to `<input folder>\<input name>-converted` unless `--out` says otherwise. `--no-build` stops before the build.

`--platform` is `pc` (OpenGL with SDL, built with CMake) or `xbox360`. `--graphics` picks the PC's graphics API:

| `--graphics` | Notes |
|---|---|
| `opengl` (default) | The game's own OpenGL, through SDL |
| `d3d9`, `d3d10`, `d3d11`, `d3d12` | The GL layer that Xbox 360 builds use, drawing with that Direct3D |
| `d3d7`, `d3d8` | The same layer on those fixed-function APIs. The program is 32-bit: see below |

Windows has Direct3D 7 and 8 for 32-bit programs only. So a `d3d7` or `d3d8` program needs a 32-bit MinGW-w64 (found on `PATH` or in
`msys64\mingw32`) or Visual Studio's Win32 platform.

`java port` writes C++03. `java convert` writes C++03 by default and takes `--cpp-std` for another standard. It works on source only;
give it a decompiled source tree.
Its `--edition` forces the Minecraft profile (rubydung, indev, infdev, alpha, beta, release) when it cannot be told from the code.

## After a conversion

- **`java report OUT`** writes the crash-class findings: 21 rules, such as an array allocated without `()`, a constructor that does
  nothing, a virtual call in a constructor, a cross-file static initialiser and a raw cast over a binary buffer.
  - Java guarantees what C++ does not, and these are the places the guarantee is lost.
- **`java worklist OUT`** compiles every `.cpp` with the host compiler and lists the failures, worst last.
- **Static initialisers** run in dependency order from one generated `cbj_initAll()`, because C++ gives no order across files.
- **Classes are checked beside the JVM.** A folder of Java source is a module of the Java kind, and each class is compiled alone.
  - Its methods with plain parameters run on the same inputs in the JVM and natively, with exact comparison.
  - `check FILE --java` goes from Java to C++ and back to Java on the JVM and compares the two.
  - A jar is not a module: decompile it first.
- **The console tools** are separate steps for working by hand: `platform-config` (controller layout, text entry, save storage),
  `assets`, `xact`, `achievements`, `project-layout`, `vcxproj`, `build` and `debug`. How they fit is in
  [Java games on Xbox 360](../xbox360/java-ports.md).
- **Fixes for Minecraft** are applied while it is converted.
  - On every platform the applet's web ping is removed (it stops "Create" returning to the menu).
  - For Xbox 360 also the sound bypass, the controller menu navigation, a chunk-rebuild budget and a guard for the hurt camera's
    0/0.
  - The tools of the same names (`sound-fix`, `controller-nav`, `render-fix`, `applet-ping`) rewrite a converted tree in place by
    hand. `reflect-factories`, `ui-mark`, `keybind-mark` and `bugfix-ledger` are tools of their own.

## Minecraft

All 87 Indev, Alpha and Beta versions (Indev of 2009-12-23 to Beta 1.9-pre5) converted from scratch, built and played off-screen on
all seven PC graphics options (2026-11-27). The runs were made, with scripted menu clicks, by a harness that is not in the repository.

Convert one version in two steps:

```powershell
codebreaker java decompile a1.2.6 C:\work\ws\a1.2.6
codebreaker java port C:\work\ws\a1.2.6 --platform pc --graphics opengl
```

Things that cost time to learn:

- A **stale workspace** hides remap fixes: after a mapping change, delete the workspace and decompile again.
- **32-bit crashes** that a debug build does not show: suspect the compiler first. GCC 16's identical-code folding merged a static
  method into a member function (thiscall); the generated CMake passes `-fno-ipa-icf` for 32-bit programs.
- **Memory:** converted PC programs collect garbage since 2026-11-27 ([how](../design/java-runtime.md)). Peak memory is worth
  watching, most of all in 32-bit builds.
- A **timeout under load** is not a bug: with five runners on 16 cores the game ran at about 11 frames per second.

### Later versions

The versions' list (`mcphackers.org`) has mappings for six releases past Beta 1.9: 1.0.0, 1.1, 1.2.3, 1.2.4, 1.2.5 and 1.5.2.
Versions 1.3, 1.4 and 1.6 onward have none there and would come out with obfuscated names. None of the releases was tried.

What they would need, as an estimate:

| Releases | Likely work |
|---|---|
| 1.0 to 1.5.2 | The same OpenGL 1.x and LWJGL 2, plus new game parts. See the note below the table |
| 1.6 to 1.12 | A new asset system, resource packs, framebuffer objects and vertex buffers |
| 1.13 and later | Data-driven blocks and a newer LWJGL. From 1.17 a GL 3.2 core layer with shaders, not the 1.x one |

The new game parts for 1.0 to 1.5.2 are villages, the End, 1.3's integrated server, and 1.5's stitched texture atlas, which needs
sub-image updates and mip levels in the atlas. The scripted menu clicks of the harness were made for Indev to Beta 1.9.

## What is not in the repository

No game code (no decompiled `net.minecraft` tree), no game assets, and no platform SDK headers, libraries or documentation.

- The transpiler works on Java source you supply, the asset tools on files you own, and the console build on an SDK installed on
  your computer.
- On the author's machine those inputs live in the ignored folder `test-inputs/java` (`original_java`, `original_java_beta`,
  `PlatformSDKs`, `overlays`).
- Third-party class and API names appear as data so they can be recognised and translated.
- `java decompile` takes the version list, jars and assets from the network. The code that does it is a port of the original tool's setup
  (MIT licence, files beside it in `Subsystems/Java/src/projects/minecraft/prep`).

## Limits

- **Java 9 or newer:** methods that join text with `+` may not be recovered by `java fernflower`. They are marked
  `Couldn't be decompiled`, and the command still exits with 0. `java convert` does not take `.class` or `.jar` files.
- **`char` is an unsigned 8-bit value** in converted code and strings are 8-bit. A character above 255 cannot be held, and the
  judge shows it.
- **The Java-to-C writer finds clang only in Visual Studio Community's usual folder** and otherwise uses gcc.
- **Converted Xbox 360 programs are not recorded as run on a console** in this repository. See the open checks in
  [Java games on Xbox 360](../xbox360/java-ports.md).
- **No rule yet flags an index into a fixed-size array without a bounds check**, the class of bug behind a heap corruption in an
  early hand port.
- **`ControllerConfig.h` is written but nothing in the platform layer reads it** (checked 2026-11-30), so the layout presets of
  `java platform-config` do not change the reference input layer.
- The Java conversions of `--to` have their own limits: [Translator](../design/translator.md) and [.NET](../design/dotnet.md).

The full record, as of 3.0.0: [README.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/java/README.md) and
[MINECRAFT_LATER_VERSIONS.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/java/MINECRAFT_LATER_VERSIONS.md).
