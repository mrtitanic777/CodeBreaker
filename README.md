<div align="center">

# CodeBreaker

### Turn compiled programs back into source code, and check it against the original where it can.

[![Latest release](https://img.shields.io/github/v/release/mrtitanic777/CodeBreaker?label=release&color=2ea8e6)](https://github.com/mrtitanic777/CodeBreaker/releases/latest)
[![Windows 10 and 11, x64](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-2ea8e6)](#get-started)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-2ea8e6)](CONTRIBUTING.md)
[![Apache 2.0 license](https://img.shields.io/badge/license-Apache%202.0-2ea8e6)](LICENSE)

[**Download**](https://github.com/mrtitanic777/CodeBreaker/releases/latest) ·
[Get started](#get-started) ·
[What it can open](#what-it-can-open) ·
[How it works](#how-it-works) ·
[Documentation](#documentation)

<br>

<img src="docs/images/readme/reverse.gif" width="900" alt="Animation: the 74 bytes of a C++ constructor become 16 instructions, then recovered C++ source. The original program prints 26 lines.">

<sub>A real result: one function from a <a href="subsystems/Decompiler/tests/testdata/native_cpp/zoo.cpp">C++ test program</a> in this repository.<br>The animation is made from CodeBreaker's own output on 2026-11-30.</sub>

</div>

---

CodeBreaker is a Windows app and command-line tool for reverse engineering. Give it a Windows program, a DOS tool,
a game cartridge, a .NET program or an Xbox 360 game, and it works out what the file is and writes source code for it.
Java programs have their own command.

**Looking right isn't enough.** Where CodeBreaker can, it builds what it wrote, runs it beside the original on the same
inputs, and compares what they do. The results say what matched, what didn't, and what couldn't be checked.

|  |  |
|---|---|
| **Closer to the original** | The goal is the language each program was written in. Hand-written assembly stays assembly, and C++ programs can come back with their classes. Other compiled languages are [still to come](#where-it-stands). |
| **Checked by running it** | Where a check is available, CodeBreaker compares return values, memory, calls and saved registers. For assembly output, "checked" means it assembles back to the original's bytes. |
| **Many kinds of software** | Windows from 3.x to 64-bit, DOS, drivers, Java, .NET, Xbox 360, and about 45 consoles and home computers (newer ones for unencrypted homebrew only). |
| **Use it your way** | Use the app, the command line, a C and C++ [SDK](#for-developers), or an AI assistant. |

## See it work

### Drop in a file

Open CodeBreaker and drag in a program. You can follow each step, then open the finished source code.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/app-idle-dark.png">
  <img src="docs/images/app-idle-light.png" width="900" alt="The CodeBreaker app's Convert page, with an area to drop a program and a list of output languages.">
</picture>

### Or use one command

```powershell
codebreaker convert zoo_x64_Od.exe --out zoo
```

<img src="docs/images/readme/convert.gif" width="900" alt="Animation: convert identifies, decompiles and checks the test program, then writes a C++ file. Its result shows 33 functions verified, 17 weak, 1 unverified, none that fail to compile, 2 with no source and 17 from the runtime library.">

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

### The same code, before and after

This is the `Dog` class from the animation. The program didn't keep its names, so CodeBreaker wrote placeholders:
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

## What it can open

| You have | You get | How it's checked |
|---|---|---|
| **32-bit Windows programs** | C, or C++ for detected Visual C++ programs | Function by function, beside the original |
| **Original Xbox programs** | C | Function by function, beside the original |
| **64-bit Windows programs** | C or C++ | Function by function, beside the original |
| **Windows 3.x programs and DLLs** | C, or assembly for code written that way | By behaviour; some modules are also tested in Windows 95 |
| **DOS programs and Windows 9x drivers** | C for DOS programs, or assembly with `--asm`; assembly for drivers | Assembly can be rebuilt and compared byte for byte |
| **Xbox 360 games** | A C++ project for PC ([details](docs/xbox360/games.md)) | The new recompiler's output matches the old one's, but no game has been run from it yet |
| **.NET programs and XNA games** | C#, written by CodeBreaker's C++ port of ILSpy; XNA content is also converted | The C# matches `ilspycmd` 11 on the test programs; XNA projects can be built and run |
| **Java programs** (`.class` and `.jar`) | Java, written by CodeBreaker's C++ port of Fernflower: `codebreaker java fernflower` | Not checked against the original; methods it can't recover are marked |
| **Console and handheld games** | Assembly for most systems; some also support C | The assembly assembles back to the original's bytes. Some functions are also run |

CodeBreaker can also open many disc images, cabinets and packages, and it unpacks supported UPX files. Support varies by system.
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

## Not XenonRecomp, not ReXGlue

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

## How it works

1. **Identify it.** CodeBreaker works out the file type, processor and, where it can, the compiler and original
   language. Known library functions are recognised by their signatures, so they aren't treated as the program's own code.
2. **Work out what the code does.** For decompiled programs, machine code becomes L2, a shared form that records types,
   structures and how functions call each other.
3. **Write the source.** The same form is used to write readable code. Assembly routes rebuild the program from its instructions.
   C# is written by CodeBreaker's C++ port of ILSpy; Java by its C++ port of Fernflower; the native decompiler is a fork of
   Ghidra's decompiler core (the Ghidra application is not used, see [the fork](docs/design/decompiler-fork.md)). CodeBreaker
   adds the rest: checking, building, and the pipeline.
4. **Check it.** Where a check is available, the source is built and compared with the original, by behaviour or byte for byte.

The steps depend on the file, and not every route can check its result. CodeBreaker's own checker is tested too:
`codebreaker teeth` deliberately breaks functions that passed, to see if it notices.
See [how CodeBreaker is built](docs/design/architecture.md).

## Tested with Windows 95

The strongest test is to put rebuilt code back into a real operating system. In this one, Windows 95 starts Setup and
installs all the way to the desktop with **22 rebuilt modules**: 15 from Setup's startup files, plus Setup's own seven programs.

<img src="docs/images/readme/windows95.gif" width="900" alt="Animated slideshow of Windows 95 running on rebuilt modules: Setup starts, shows the license page, gets ready to copy, copies files and reaches the desktop.">

<sub>These screenshots are from November 14, 2026. The latest full install to the desktop was on December 21, 2026 (one run), with 468 of the
473 functions of SUWIN, Setup's main program, built from C.</sub>

**That doesn't mean Windows 95 is all C.** In the [last full count of these modules](docs/windows95/README.md#latest-state) (2026-11-23, before SUWIN came back as C), 9% of their 8,727 functions
were C, 51% were assembly that looks hand-written (a heuristic), and 40% were compiled code kept as instructions. The other Windows 95 modules are still in progress.

## Translate code between languages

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

## Get started

### Download

1. Download the latest ZIP from [**Releases**](https://github.com/mrtitanic777/CodeBreaker/releases/latest) and unzip it.
   You need 64-bit Windows 10 or 11. For anything older, back to Windows XP, or to carry CodeBreaker on a USB stick, take the
   `usb` ZIP instead: copy what is in it to the top of the stick and start `CodeBreaker.exe`, which picks the build for the computer.
2. Open `bin\codebreaker.exe` to start the app.
3. To use the command line, open PowerShell in the unzipped folder:

```powershell
.\bin\codebreaker.exe settings
.\bin\codebreaker.exe convert C:\path\to\program.exe --out C:\path\to\source
```

`settings` lists the tools CodeBreaker can use and whether it found them. Some features need extra tools, such as
Visual C++ to check 64-bit Windows programs or an SDK to build for a particular system. To use `codebreaker` from any
folder, as in the other examples here, add `bin` to your `PATH`.

> [!IMPORTANT]
> Use CodeBreaker only on software you have the right to analyse. This repository doesn't include commercial programs,
> game files or proprietary toolchains. See [what isn't included](docs/development/not-in-repo.md).

### Build from source

You need 64-bit Windows 10 or 11, Git, Python 3 (to run the tests in shards), and Visual Studio with **Desktop development with C++**,
which brings CMake and Ninja. Some tests also need JDK 21.

```powershell
git clone https://github.com/mrtitanic777/CodeBreaker.git
cd CodeBreaker
.\Build.cmd msvc Release
.\build\msvc\Migrated\bin\Release\codebreaker.exe
```

`Build.cmd` builds everything, checks the [rules](RULES.md) and runs the components' tests. The full test suite is run apart:
`python migration\Measure.py test --shards 8`. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Commands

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

`disassemble`, `assemble`, `compile` and `link` give you each tool separately. Run `codebreaker help` for the full list,
or `codebreaker COMMAND --help` for help with one command.

## For developers

**Build CodeBreaker into your own tools.** The [C and C++ SDK](docs/sdk/README.md) can open and disassemble programs,
decompile them, work with L2, translate code, run code in an emulator, and judge rebuilt functions against the original. There are
[samples](samples) and a [full reference](docs/sdk/reference). One sample shows how to use the SDK from Python.

**Use it with an AI assistant.** CodeBreaker includes a [Model Context Protocol (MCP) server](docs/guides/mcp.md).
To see how to connect it, run:

```powershell
codebreaker mcp --setup
```

## How the code is laid out

CodeBreaker is built like a small operating system: a platform layer, a kernel, drivers, subsystems, an SDK and shells. A layer
only uses the layers below it, and every build checks that.

| Folder | What's there |
|---|---|
| [`shells`](shells) | The program, `CodeBreaker.exe`: its commands, window and MCP server |
| [`sdk`](sdk) | The SDK: `CodeBreaker.lib`, and the C and C++ library with its headers |
| [`subsystems`](subsystems) | Decompilers, languages, .NET, Java, Xbox 360, building, emulation and checking |
| [`drivers`](drivers) | File formats: Windows, Xbox, consoles, disc and disk images, archives |
| [`kernel`](kernel) | `Platform.dll` (the operating system), `Core.dll` (objects and drivers), settings, storage and jobs |
| [`thirdparty`](thirdparty) | Other people's code, with its licences |
| [`config`](config) | Data tables: API names, signatures, language rules and tool settings |
| [`samples`](samples) | Example programs for the SDK |
| [`docs`](docs) | The guides, the design and the history |
| [`tools`](tools) | The rule checker, the scripts, and the end-to-end tests ([`tools/tests`](tools/tests)) |
| [`cmake`](cmake), [`migration`](migration) | The build: shared functions, and the build of the code moved from the old `src/` |
| [`keys`](keys) | A note on where your own Xbox 360 keys go. No key is included |

[INDEX.md](INDEX.md) lists every component and is generated by the build. [The design](docs/DESIGN.md) explains the layers, and
[RULES.md](RULES.md) has the rules.

## Where it stands

CodeBreaker is in active development. Here are its main limits:

- **Xbox 360 games have not been run from the new recompiler.** XenonRecomp was retired on 2026-12-06; the p-code translator
  is the only recompiler. Its output matches XenonRecomp's function for function on the Dashboard's modules, but no game or the
  Dashboard has been run from it yet. Games that ran (2026-11-18) used XenonRecomp. The runtime's source is in
  [`subsystems/Xbox360/src/xbox360/runtime`](subsystems/Xbox360/src/xbox360/runtime). See [the runtime](docs/xbox360/runtime.md) and
  [games](docs/xbox360/games.md).
- **Recovered names are placeholders.** `f_10`, `vf3`, `sub_<address>` and `param_1` stand in unless a symbol, import or
  signature gives the real name.
- **Recovered code can still be wrong.** Original names, comments and some structure may be gone for good. Large 64-bit
  programs still have many functions that are weakly checked, don't match or don't compile.
- **C++ recovery is incomplete.** It works best on programs with Visual C++'s type information. Optimised code, classes
  without virtual functions and some templates are still difficult. On large programs, some functions may stay as C or be
  missing, and some missing library calls can stop the rebuilt program when it reaches them.
- **Most native languages don't come back as themselves yet.** CodeBreaker can recognise signs of languages such as
  Delphi, Go, Rust and Swift in native programs. Today, those programs come back as C instead.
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
| Follow the Windows 95 work | [Where it stands](docs/windows95/README.md) · [Lessons](docs/windows95/lessons.md) · [Drivers](docs/windows95/vxd.md) |
| Use the SDK or an AI assistant | [SDK](docs/sdk/README.md) · [SDK samples](samples/README.md) · [MCP](docs/guides/mcp.md) |
| Help with development | [Contributing](CONTRIBUTING.md) · [C++ guide](docs/development/cpp-guide.md) · [Roadmap](docs/development/roadmap.md) |

## Contributing

Bug reports and pull requests are welcome. Start with the [contributing guide](CONTRIBUTING.md) and please follow the
[code of conduct](CODE_OF_CONDUCT.md). In a bug report, include the command you ran, what you expected and what happened
instead. **Don't upload software you don't have permission to share.**

## License

CodeBreaker uses the [Apache License 2.0](LICENSE). Some included and adapted components have their own licenses.
See [NOTICE](NOTICE) and the license files beside those components.
