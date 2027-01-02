<div align="center">

<img src="docs/images/readme/banner.svg" width="100%" alt="CodeBreaker. Turn compiled programs back into source code. Then run both to check it.">

[![Latest release](https://img.shields.io/github/v/release/mrtitanic777/CodeBreaker?label=release&color=2ea8e6)](https://github.com/mrtitanic777/CodeBreaker/releases/latest)
[![Windows XP to 11](https://img.shields.io/badge/Windows-XP%20to%2011-2ea8e6)](#runs-on-old-and-new-computers)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-2ea8e6)](CONTRIBUTING.md)
[![Apache 2.0 license](https://img.shields.io/badge/license-Apache%202.0-2ea8e6)](LICENSE)

### [⬇️ Download](https://github.com/mrtitanic777/CodeBreaker/releases/latest)

[See it run](#see-it-run) ·
[Pick your file](#what-do-you-have) ·
[Old computers](#runs-on-old-and-new-computers) ·
[Get started](#get-started) ·
[How it works](#how-it-works) ·
[Limits](#where-it-stands) ·
[Docs](#documentation)

</div>

---

Programs are written as source code that people can read, then compiled into numbers that only a processor can.
**CodeBreaker goes the other way.** Give it a Windows program, a DOS tool, a game cartridge, a .NET program or an Xbox 360
game. It works out what the file is and writes source code for it.

**Then it checks its own work.** Where it can, it builds the code it wrote, runs it beside the original on the same inputs
and compares what they do. The results say what matched, what didn't and what couldn't be checked.

## See it run

<div align="center">

<picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme/app-dark.gif"><img src="docs/images/readme/app-light.gif" width="900" alt="Recording of the CodeBreaker window: it opens zoo.exe, decompiles it, checks it, shows the recovered C++, the list of functions with their results, the check, the tools and the board."></picture>

<sub><b>The real window on Windows 11</b>, recorded on December 23, 2026. It opens a small <a href="subsystems/Decompiler/tests/testdata/native_cpp/zoo.cpp">C++ test program</a> from this repository, turns it back into C++ and checks the result. The rings show the clicks. This is a repeat run, which reuses saved results: the first took 40 seconds on a busy computer.</sub>

</div>

1. **Drop in a file.** CodeBreaker works out what it is.
2. **Wait a moment.** You see each step as it happens. Large programs take longer.
3. **Read the source,** see how each function did, and open the folder.

### Take the tour

Open a page to see it. Every picture is from the same recording.

<details open>
<summary><b>📄 Source</b>: the code it wrote</summary>
<br>

<picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme/source-dark.png"><img src="docs/images/readme/source-light.png" width="860" alt="The Source page with the recovered constructor of Dog, which calls Animal(4) and prints Dog."></picture>

One folder of files you can read, search and build.
</details>

<details>
<summary><b>🧩 Functions</b>: every function and its result</summary>
<br>

<picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme/functions-dark.png"><img src="docs/images/readme/functions-light.png" width="860" alt="The Functions page: each function with its address and Verified, Weak match or Not checked."></picture>

See which functions matched the original. Filter the list to go straight to the ones that didn't.
</details>

<details>
<summary><b>✅ Check</b>: how much behaves like the original</summary>
<br>

<picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme/check-dark.png"><img src="docs/images/readme/check-light.png" width="860" alt="The Check page: 48 percent behaves alike, 50 functions behave like the original, 1 differs and 54 were not checked."></picture>

The score is strict: whatever nobody ran counts against it, including library code and helpers.
</details>

<details>
<summary><b>🧰 Tools</b>: each job on its own</summary>
<br>

<picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme/tools-dark.png"><img src="docs/images/readme/tools-light.png" width="860" alt="The Tools page with its list of tools; XNA game to C# is open."></picture>

Unpack a disc, look inside a file, compare two versions, build from source and more, without typing commands.
</details>

<details>
<summary><b>🗂️ Board</b>: a whole disc at once</summary>
<br>

<picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme/board-dark.png"><img src="docs/images/readme/board-light.png" width="860" alt="The Board page: the 11,200 files of a Windows 95 disc sorted into programs, libraries, drivers, setup files, text, help, fonts and media."></picture>

Open a disc image and its files are sorted by kind. This is a Windows 95 disc with 11,200 files.
</details>

### Watch one function come back

<img src="docs/images/readme/reverse.gif" width="900" alt="Animation: the 74 bytes of a C++ constructor become 16 instructions, then recovered C++ source. The original program prints 26 lines.">

<sub>74 bytes become 16 instructions, then C++. The animation is made from CodeBreaker's own output on 2026-11-30.</sub>

<details>
<summary><b>Compare the original source with what CodeBreaker wrote</b></summary>

<br>

This is the `Dog` class from the recording above. The program didn't keep its names, so CodeBreaker wrote placeholders:
`f_10` for the field, `vf3` for `learn()`, `Animal_vf1` for `name()`. Recovered names are placeholders (`f_10`, `vf3`,
`sub_<address>`, `param_1`) unless a symbol, import or signature gives the real one. CodeBreaker did recover the base class,
constructor, destructor and virtual methods.

<table>
<tr><th>Original source</th><th>What CodeBreaker wrote</th></tr>
<tr><td valign="top">

```cpp
class Dog : public Animal {
public:
    Dog() : Animal(4), tricks_(0) {
        std::printf("Dog\n");
    }
    ~Dog() override {
        std::printf("~Dog %d\n", tricks_);
    }
    const char* name() const override {
        return "dog";
    }
    virtual void learn() { ++tricks_; }
    int tricks() const { return tricks_; }
private:
    int tricks_;
};
```

</td><td valign="top">

```cpp
class Dog : public ::Animal {
public:
    std::uint32_t f_10;
    ~Dog() override;
    std::uint64_t Animal_vf1() override;
    virtual void vf3();
    Dog();
};

Dog::Dog() : ::Animal(4) {
    this->f_10 = 0;
    printf("Dog\n");
}

void Dog::vf3() {
    this->f_10 = this->f_10 + 1;
    return;
}
```

</td></tr>
</table>

<sub>Shortened to fit: the original's <code>__declspec(noinline)</code> and the recovered bodies of <code>~Dog</code> and <code>Animal_vf1</code> aren't shown.</sub>

</details>

<details>
<summary><b>What do these results mean?</b></summary>

<br>

| Result | Meaning |
|---|---|
| **Verified** | The rebuilt function matched the original in every comparison, and the checks were strong enough to show it |
| **Weak** | Nothing different turned up, but the checks didn't prove enough |
| **Unverified** | The check found a difference. `codebreaker check FILE --why` groups the most common ones |
| **Doesn't compile** | The source written for this function couldn't be built |
| **No source** | CodeBreaker couldn't write this function |
| **Library** | Recognised as compiler or runtime code, not written by the program's authors |

Don't add these numbers together. They can come to more than the number of functions.

</details>

## What do you have?

Pick your file to see what to type. In the app, just drop it in the window.

<details>
<summary><b>🪟 A Windows program</b> (.exe or .dll, 16-, 32- or 64-bit)</summary>
<br>

```powershell
codebreaker convert program.exe --out source
```

You get C, or C++ when the program was made with Visual C++ and kept its type information.
[More about C++ output](docs/guides/cpp-output.md)
</details>

<details>
<summary><b>💾 A DOS program</b> (.exe or .com)</summary>
<br>

```powershell
codebreaker convert program.exe --out source
codebreaker convert program.exe --out source --asm
```

The first writes C. The second writes assembly that can be rebuilt and compared with the original byte for byte.
</details>

<details>
<summary><b>🎮 A console or handheld game</b></summary>
<br>

```powershell
codebreaker inspect game.nes
codebreaker convert game.nes --out source
```

About 45 systems, most as assembly that assembles back to the original's bytes. [Every system and its limits](docs/guides/platforms.md)
</details>

<details>
<summary><b>❎ An Xbox 360 game</b></summary>
<br>

You get a C++ project for PC, compiled into a game you can start when Visual Studio with clang-cl is there. Few games have been tried with the new recompiler and none played through, so read the [game guide](docs/xbox360/games.md) first.
</details>

<details>
<summary><b>☕ A Java or .NET program</b></summary>
<br>

```powershell
codebreaker java fernflower program.jar source
codebreaker convert App.exe --out source
```

Java comes back as Java, and .NET as C#.
</details>

<details>
<summary><b>💿 A disc image, cabinet, installer archive or packed file</b></summary>
<br>

```powershell
codebreaker extract disc.iso
```

The files come out, ready to convert.
</details>

<details>
<summary><b>🔤 Source code you want in another language</b></summary>
<br>

`convert --to` translates C, C#, Java or Python source, then runs the original and the translation to compare their
output. If they don't match, or CodeBreaker can't translate something faithfully, it tells you.

| From | To |
|---|---|
| **C** | C#, Go, Java, Rust |
| **C#** | C, C++17, Go, Java, Rust (and back to C#, as a test) |
| **Java** | C, C++17, C#, Go, Rust |
| **Python** | C, C++17, Java |

```powershell
codebreaker convert Program.cs --languages
codebreaker convert Program.cs --to rust --out translated
```

Each language needs its own compiler or runtime. `--languages` shows which choices are available for your file.

**More languages are on the way.** C++03, F#, Kotlin, Scala, Pascal, VB.NET, Objective-C, Swift, D, Fortran, Ada and Zig
are being tested with a shared set of small programs. You can't choose these 12 with `convert --to` yet, and they
support different amounts of code. VB6 can be written too, but there's no compiler here to test it. See the
[language scoreboard](docs/design/languages.md#scoreboard).

</details>

<details>
<summary><b>❓ No idea</b></summary>
<br>

```powershell
codebreaker inspect mystery.bin
```

CodeBreaker says what it is and what's inside.
</details>

### Everything it opens

| You have | You get | How it's checked |
|---|---|---|
| **32-bit Windows programs** | C, or C++ for detected Visual C++ programs | Function by function, beside the original |
| **Original Xbox programs** | C | Function by function, beside the original |
| **64-bit Windows programs** | C or C++ | Function by function, beside the original |
| **Windows 3.x programs and DLLs** | C, or assembly for code written that way | By behaviour; some modules are also tested in Windows 95 |
| **DOS programs and Windows 9x drivers** | C for DOS programs, or assembly with `--asm`; assembly for drivers | Assembly can be rebuilt and compared byte for byte |
| **Xbox 360 games** | A C++ project for PC ([details](docs/xbox360/games.md)) | Two games were converted, built and run: MS.PAC-MAN was played with scripted buttons at 59 to 60 frames a second, and Pacific Rim drew 2,400 frames in a minute with nobody playing; no others have been tried with this version |
| **.NET programs and XNA games** | C#, written by CodeBreaker's C++ port of ILSpy; XNA content is also converted | The C# matches `ilspycmd` 11 on the test programs; XNA projects can be built and run |
| **Java programs** (`.class` and `.jar`) | Java, written by CodeBreaker's C++ port of Fernflower: `codebreaker java fernflower` | Not checked against the original; methods it can't recover are marked |
| **Console and handheld games** | Assembly for most systems; some also support C | The assembly assembles back to the original's bytes. Some functions are also run |

CodeBreaker can also open many disc images, cabinets and packages, the BIOS in a Dell BIOS update, and it unpacks supported UPX files. Support varies by system.
See the [platform guide](docs/guides/platforms.md) for details and limits, and the [list of tested software](docs/guides/tested-software.md) for real results.

<details>
<summary><b>Consoles and handhelds</b></summary>

<br>

| Family | Systems include |
|---|---|
| **Nintendo** | NES, SNES, Nintendo 64, GameCube, Wii, Wii U, Switch, Game Boy and Game Boy Color, Game Boy Advance, DS, 3DS, Virtual Boy |
| **Sega** | SG-1000, Master System, Game Gear, Genesis / Mega Drive, Sega CD, 32X, Saturn, Dreamcast |
| **Sony** | PlayStation, PS2, PS3, PS4, PS5, PSP, PS Vita |
| **Microsoft** | Original Xbox, Xbox 360, Xbox One and Series (developer mode) |
| **Atari** | 2600, 5200, 7800, Lynx, Jaguar |
| **More** | Neo Geo, Neo Geo Pocket, PC Engine / TurboGrafx-16, WonderSwan, 3DO, CD-i, Vectrex, Intellivision, ColecoVision, Odyssey 2, Channel F, ZX Spectrum, MSX, Amstrad CPC |

Support for newer systems is mainly for unencrypted homebrew. CodeBreaker doesn't decrypt retail games for them.
NES, Atari 7800, Odyssey 2, Channel F, WonderSwan, 3DO and PlayStation 3 have only been tried on test files, not real programs.

"Identical" in the [tested software list](docs/guides/tested-software.md) means the assembly source CodeBreaker writes
assembles back to the original's bytes. It shows the disassembly is complete. It is not the author's source. The full
definition is in the [platform guide](docs/guides/platforms.md).

</details>

## Runs on old and new computers

The same CodeBreaker runs on a Windows XP computer and on a new one. Copy it to a USB stick, plug it in and open it: it looks
at the computer and starts the 32-bit or the 64-bit program. Where old Windows is missing something, CodeBreaker brings its
own: the drawing of its window, the cryptography, secure downloads and the processor its checks run on.

<table>
<tr>
<td width="50%" align="center"><a href="docs/images/readme/windows-11.png"><img src="docs/images/readme/windows-11.png" alt="CodeBreaker on Windows 11 with the finished conversion of zoo.exe."></a><br><b>Windows 11</b><br><sub>64-bit program</sub></td>
<td width="50%" align="center"><a href="docs/images/readme/windows-xp.png"><img src="docs/images/readme/windows-xp.gif" alt="Recording of CodeBreaker on a Windows XP desktop: it converts zoo.exe and shows the recovered C++."></a><br><b>Windows XP</b><br><sub>32-bit program, started from the stick. Sped up: it took 5 min 8 s</sub></td>
</tr>
<tr>
<td width="50%" align="center"><a href="docs/images/readme/linux.png"><img src="docs/images/readme/linux.png" alt="The CodeBreaker window on Ubuntu 24.04 with the finished conversion of zoo.exe."></a><br><b>Linux</b><br><sub>The same window, experimental</sub></td>
<td width="50%" align="center"><a href="docs/images/win95-setup-wizard.png"><img src="docs/images/win95-setup-wizard.png" alt="The Windows 95 Setup Wizard, running on modules CodeBreaker rebuilt."></a><br><b>Windows 95</b><br><sub>Not running CodeBreaker: <a href="#tested-with-windows-95">rebuilt by it</a></sub></td>
</tr>
</table>

<sub>Click a picture to see it full size. Windows XP and Windows 95 are virtual machines. Linux is Ubuntu 24.04 in WSL.</sub>

| Computer | What works | Tested |
|---|---|---|
| **Windows 10 and 11, 64-bit** | Everything | Windows 11, every release |
| **Windows XP** | The window, converting, checking 16- to 64-bit x86 programs and DOS programs, downloads | In a virtual machine, December 2026 |
| **Windows Vista, 7 and 8** | Should work like Windows XP | Not yet |
| **Linux, 64-bit** | The window and the command line, as a [download](docs/guides/linux.md#install-it). It writes the source, but can't check 64-bit Windows programs | Ubuntu 24.04 |

## Tested with Windows 95

The strongest test is to put rebuilt code back into a real operating system. In this one, Windows 95 starts Setup and
installs all the way to the desktop with **471 rebuilt programs and libraries**: the 16-bit and 32-bit files of a base install, without its
drivers and DOS part. Of 50 programs opened afterwards, 49 behave as with Microsoft's own files.

<img src="docs/images/readme/windows95.gif" width="900" alt="Animated slideshow of Windows 95 running on rebuilt modules: Setup starts, shows the license page, gets ready to copy, copies files and reaches the desktop.">

<sub>These screenshots are from November 14, 2026. The latest full install to the desktop was on December 29, 2026 (one run).</sub>

**That doesn't mean Windows 95 is all C.** Of the 28,746 functions in the 146 rebuilt 16-bit files, [63% are C](docs/windows95/README.md#at-a-glance) (2026-12-29).
The rest is assembly: some of it was written that way, and some was compiled code whose C isn't trusted yet.

## Get started

> [!TIP]
> You don't need any other tools to open a program and read its source. Some checks and builds use extra ones, such as Visual C++.

CodeBreaker is **one file**. There is nothing to unzip or install, and no folder beside it.

| Your computer | Download |
|---|---|
| Windows 10 and 11, 64-bit | [`CodeBreaker.exe`](https://github.com/mrtitanic777/CodeBreaker/releases/latest/download/CodeBreaker.exe) |
| Windows XP to 8.1, or 32-bit Windows | [`CodeBreaker-32-bit.exe`](https://github.com/mrtitanic777/CodeBreaker/releases/latest/download/CodeBreaker-32-bit.exe) |
| Linux, 64-bit | [`CodeBreaker-linux-x64`](https://github.com/mrtitanic777/CodeBreaker/releases/latest/download/CodeBreaker-linux-x64) ([how to start it](docs/guides/linux.md#install-it)) |

Open it and drop in a program. What it makes goes onto your desktop, each program in a folder of its own. Its settings are kept in Windows' folder
for program data. To take it with you, copy it to a [USB stick](docs/guides/usb.md).

**Staying up to date.** Once a day CodeBreaker asks GitHub whether a newer version is out. If there is one, a box says what's
new and you choose: **Update now**, **Later** or **Skip this version**. Updating keeps your settings and converted projects.
Nothing about you is sent, and a switch in Settings turns it off. To look right away, press Ctrl+K and choose **Check for
updates**, or run `codebreaker update`.

<details>
<summary><b>Use the command line</b></summary>

<br>

Open PowerShell in the folder with the program:

```powershell
.\CodeBreaker.exe settings
.\CodeBreaker.exe convert C:\path\to\program.exe --out C:\path\to\source
```

`settings` lists the tools CodeBreaker can use and whether it found them. To use `codebreaker` from any folder, as in the
other examples here, add that folder to your `PATH`.

<img src="docs/images/readme/convert.gif" width="860" alt="Animation: convert identifies, decompiles and checks the test program, then writes a C++ file.">

| Command | What it does |
|---|---|
| `convert FILE` | Turns a program into source code, or translates source code with `--to` |
| `java fernflower FILE FOLDER` | Turns Java `.class` and `.jar` files back into Java |
| `inspect FILE` | Shows what a file is and what's inside it |
| `extract FILE` | Gets files out of a disc image, cabinet, archive or package |
| `build FOLDER` | Builds a program again from its source folder and checks it |
| `check FILE` | Checks rebuilt source against the original; add `--why` to see the most common differences |
| `compare A B` | Compares two versions of a program, function by function |
| `corpus` | Runs and tracks work on a whole collection |
| `lookup NAME` | Explains a name, system call or signature |
| `xbox` | Works with Xbox 360 programs and recompiler settings |
| `update` | Looks for a newer CodeBreaker and offers to install it |

`disassemble`, `assemble`, `compile` and `link` give you each tool separately. Run `codebreaker help` for the full list,
or `codebreaker COMMAND --help` for help with one command.

</details>

<details>
<summary><b>Build it from source</b></summary>

<br>

You need 64-bit Windows 10 or 11, Git, Python 3 (to run the tests in shards), and Visual Studio with **Desktop development with C++**,
which brings CMake and Ninja. Some tests also need JDK 21.

```powershell
git clone https://github.com/mrtitanic777/CodeBreaker.git
cd CodeBreaker
.\Build.cmd msvc Release
.\build\msvc\Migrated\bin\Release\codebreaker.exe
```

`Build.cmd` builds everything, checks the [rules](RULES.md) and runs the components' tests. The full test suite is run apart:
`python tools\Scripts\src\Measure.py test --shards 8`. See [CONTRIBUTING.md](CONTRIBUTING.md).

</details>

> [!IMPORTANT]
> Use CodeBreaker only on software you have the right to analyse. This repository doesn't include commercial programs,
> game files or proprietary toolchains. See [what isn't included](docs/development/not-in-repo.md).

## How it works

```mermaid
flowchart LR
    A([Your file]) --> B[Identify it]
    B --> C[Work out what<br>the code does]
    C --> D[Write the source]
    D --> E[Build it and run<br>both side by side]
    E --> F([Source code<br>and its results])
```

<details>
<summary><b>What happens at each step</b></summary>

<br>

1. **Identify it.** CodeBreaker works out the file type, processor and, where it can, the compiler and original
   language. Known library functions are recognised by their signatures, so they aren't treated as the program's own code.
2. **Work out what the code does.** For decompiled programs, machine code becomes L2, a shared form that records types,
   structures and how functions call each other.
3. **Write the source.** The same form is used to write readable code. Assembly routes rebuild the program from its instructions.
   C# is written by CodeBreaker's C++ port of ILSpy; Java by its C++ port of Fernflower; the native decompiler is a fork of
   Ghidra's decompiler core (the Ghidra application is not used, see [the fork](docs/design/decompiler-fork.md)). CodeBreaker
   adds the rest: checking, building, and the pipeline. WinCompiler, the compiler for C and C++ of the 1990s, is CodeBreaker's
   own, with its linker; the x86 assembler is a C++ port of NASM
   ([compiler tools](docs/design/compiler-tools.md)). Every project and licence is in [NOTICE](NOTICE).
4. **Check it.** Where a check is available, the source is built and compared with the original, by behaviour or byte for byte.

The steps depend on the file, and not every route can check its result. CodeBreaker's own checker is tested too:
`codebreaker teeth` deliberately breaks functions that passed, to see if it notices.
See [how CodeBreaker is built](docs/design/architecture.md).

</details>

<details>
<summary><b>How the code is laid out</b></summary>

<br>

CodeBreaker is built like a small operating system: a platform layer, a kernel, drivers, subsystems, an SDK and shells. A layer
only uses the layers below it, and every build checks that.

<img src="docs/images/layers.png" width="680" alt="The layers of CodeBreaker, from the top: CodeBreaker.exe and the USB starter, CodeBreaker.dll, the format drivers and subsystems, Core.dll, Platform.dll, then Windows XP to 11 and Linux.">

| Folder | What's there |
|---|---|
| [`shells`](shells) | The program, `CodeBreaker.exe`: its commands, window and MCP server |
| [`sdk`](sdk) | The SDK: `CodeBreaker.dll` (the door into the kernel), and the C and C++ library with its headers |
| [`subsystems`](subsystems) | Decompilers, languages, .NET, Java, Xbox 360, building, emulation and checking |
| [`drivers`](drivers) | File formats: Windows, Xbox, consoles, disc and disk images, archives |
| [`kernel`](kernel) | `Platform.dll` (the operating system), `Core.dll` (objects and drivers), settings, storage and jobs |
| [`thirdparty`](thirdparty) | Other people's code, with its licences |
| [`config`](config) | Data tables: API names, signatures, language rules and tool settings |
| [`samples`](samples) | Example programs for the SDK |
| [`docs`](docs) | The guides, the design and the history |
| [`tools`](tools) | The rule checker, the scripts, and the end-to-end tests ([`tools/tests`](tools/tests)) |
| [`cmake`](cmake) | How CodeBreaker is built |
| [`keys`](keys) | A note on where your own Xbox 360 keys go. No key is included |

[INDEX.md](INDEX.md) lists every component and is generated by the build. [Architecture](docs/design/architecture.md) explains the layers, and
[RULES.md](RULES.md) has the rules.

</details>

<details>
<summary><b>Is this XenonRecomp or ReXGlue?</b> No.</summary>

<br>

CodeBreaker is an independent project. It is not a fork, front end or wrapper of
[XenonRecomp](https://github.com/hedge-dev/XenonRecomp) or [ReXGlue](https://github.com/rexglue/rexglue-sdk), and it is not
affiliated with or endorsed by either. It used XenonRecomp until 2026-12-06 and parts of ReXGlue until 2026-11-30; both are gone.
Xbox 360 code is now translated by CodeBreaker's own recompiler, built on the same decoding and analysis core it uses for every
other processor.

What CodeBreaker does that they don't:

- **The whole job in one command.** XenonRecomp turns an XEX into C++, and its own README says it provides no runtime and asks you
  to define function boundaries, `setjmp`/`longjmp` and switch tables by hand. CodeBreaker takes a title as it comes (a LIVE or
  CON package, an ISO, a Games on Demand folder or a plain folder), unpacks it, finds the functions and switch tables itself,
  translates them, and builds the result against its own runtime: kernel, XAM, GPU, audio, input and system UI.
- **Readable source, not only a port.** Besides the recompiled project, it decompiles single functions to C, converts Xenos
  shaders and effects to HLSL, and reads and writes the console's executables, packages, discs and drives.
- **One tool for everything else too.** The same engine covers Windows from 3.x to 64-bit, DOS, drivers, .NET, Java, the original
  Xbox and about 45 consoles and home computers, and checks recovered code against the original by running both.

Where it stands, honestly: its recompiler's output matches XenonRecomp's function for function on the Dashboard's modules, but no
game has been run from it yet ([Where it stands](#where-it-stands)). The few files that came from XenonRecomp (`ppc_context.h` and
code ported from it) keep their MIT notice ([details](docs/xbox360/README.md)).

</details>

## For developers

**Build CodeBreaker into your own tools.** The [C and C++ SDK](docs/sdk/README.md) can open and disassemble programs,
decompile them, work with L2, translate code, run code in an emulator, and judge rebuilt functions against the original. There are
[samples](samples) and a [full reference](docs/sdk/reference). One sample shows how to use the SDK from Python.

**Use it with an AI assistant.** CodeBreaker includes a [Model Context Protocol (MCP) server](docs/guides/mcp.md).
To see how to connect it, run:

```powershell
codebreaker mcp --setup
```

## Where it stands

CodeBreaker is in active development. Here are its main limits:

- **Few Xbox 360 games have been run from the new recompiler.** XenonRecomp was retired on 2026-12-06; the p-code translator
  is the only recompiler. Its output matches XenonRecomp's function for function on the Dashboard's modules. Pacific Rim and
  MS.PAC-MAN have been run from it, the second with scripted buttons, neither by a person. The longer list of games that ran (2026-11-18) used XenonRecomp. The runtime's source is in
  [`subsystems/Xbox360/src/xbox360/runtime`](subsystems/Xbox360/src/xbox360/runtime). See [the runtime](docs/xbox360/runtime.md) and
  [games](docs/xbox360/games.md).
- **Recovered names are placeholders.** `f_10`, `vf3`, `sub_<address>` and `param_1` stand in unless a symbol, import or
  signature gives the real name.
- **Recovered code can still be wrong.** Original names, comments and some structure may be gone for good. Large 64-bit
  programs still have many functions that are weakly checked, don't match or don't compile.
- **C++ recovery is incomplete.** It works best on programs with Visual C++'s type information. Optimised code, classes
  without virtual functions and some templates are still difficult. On large programs, some functions may stay as C or be
  missing, and some missing library calls can stop the rebuilt program when it reaches them.
- **Most native languages don't come back as themselves yet.** C, C++ and (in 64-bit Windows programs) Rust do. CodeBreaker
  can recognise signs of other languages such as Delphi, Go and Swift in native programs, but today those come back as C.
- **Recovered Rust is low-level.** It has the original's files and behaviour as far as the program keeps them, but it works on
  raw pointers in `unsafe` functions: the original's types, generics and most names are not in the program.
- **Java has a known bug.** In programs compiled for Java 9 or newer, methods that join text with `+` may not be
  recovered. They're marked `Couldn't be decompiled`.
- **Every system has its own limits.** Encryption, unusual cartridge hardware, graphics and sound may not be supported.

See the [roadmap](docs/development/roadmap.md) for what's next and the [changelog](CHANGELOG.md) for what's changed.

## Documentation

The [documentation index](docs/README.md) lists every page. These are good places to start:

| I want to... | Read |
|---|---|
| See which systems are supported | [Platforms](docs/guides/platforms.md) · [Tested software](docs/guides/tested-software.md) |
| Understand how it works | [Architecture](docs/design/architecture.md) · [Adding a platform](docs/development/adding-a-platform.md) |
| Learn about C++ recovery | [C++ output](docs/guides/cpp-output.md) |
| Translate code | [Translator](docs/design/translator.md) · [Languages](docs/design/languages.md) · [Java](docs/guides/java.md) |
| Recompile an Xbox 360 game | [Game guide](docs/xbox360/games.md) · [Xbox 360 tools](docs/xbox360/README.md) |
| Follow the Windows 95 work | [Where it stands](docs/windows95/README.md) · [Lessons](docs/windows95/lessons.md) · [Drivers](docs/windows95/README.md#drivers) |
| Use the SDK or an AI assistant | [SDK](docs/sdk/README.md) · [SDK samples](samples/README.md) · [MCP](docs/guides/mcp.md) |
| Help with development | [Contributing](CONTRIBUTING.md) · [C++ guide](docs/development/cpp-guide.md) · [Roadmap](docs/development/roadmap.md) |

## Contributing

Bug reports and pull requests are welcome. Start with the [contributing guide](CONTRIBUTING.md) and please follow the
[code of conduct](CODE_OF_CONDUCT.md). In a bug report, include the command you ran, what you expected and what happened
instead. **Don't upload software you don't have permission to share.**

## License

CodeBreaker uses the [Apache License 2.0](LICENSE). Some included and adapted components have their own licenses.
See [NOTICE](NOTICE) and the license files beside those components.
