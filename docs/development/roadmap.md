# Roadmap

What's next for CodeBreaker, what's already done, and what's still missing.

**The main goal:** turn any program back into readable source code that people can change, **in the language it was originally written
in**, then run the two versions to check that they behave the same. C is the right result for a program written in C, but not for every program.

The [changelog](../../CHANGELOG.md) lists what has changed and the known problems. This page doesn't promise dates.

## Up next

Work on accuracy and languages follows this order:

1. **Improve 64-bit Windows accuracy.** Start with functions that finish differently from the original, and report the first memory
   address that differs. Many functions in large programs are only weakly checked, don't match or don't compile.
2. **Bring more native programs back in their original language.** CodeBreaker can recognise many native languages, but only C
   and some C++ programs come back as themselves. Connect the other languages one at a time. See [Languages](../design/languages.md).
3. **Finish C++ recovery.** Improve support for optimised code, templates and classes without virtual functions, and find the functions that go
   missing in large programs. See [C++ output](../guides/cpp-output.md).
4. **Support more language features,** including generics and C# records.

Two other jobs are also under way:

- **Find out why CodeBreaker's own tests have crashed.** It has happened twice: once on GitHub and once on the development PC. The cause isn't known,
  and the same problem could affect the app.
- **Bring all the Xbox 360 tools together as one engine.** See [Xbox 360](../xbox360/README.md).

## All the goals

| Goal | Where it stands | More |
|---|---|---|
| Windows 95 source in its original languages | In progress | [Windows 95](../windows95/README.md) |
| PlayStation, N64, Game Boy Advance and DS | Working, with limits | [Platforms](../guides/platforms.md) |
| Xbox 360 games that run on a PC | In progress. Building them needs a separate runtime | [Games](../xbox360/games.md) |
| Translation between languages | Works for some languages and features | [Translator](../design/translator.md) |
| Faster conversion and checking | Ongoing | [Speed](speed.md) |
| Simple steps for adding a platform | Working. Platforms are still built into CodeBreaker, not loaded as plug-ins | [Adding a platform](adding-a-platform.md) |
| SDK for other programs | Working and still growing | [SDK](../sdk/README.md) |
| Clear names that don't change how a program behaves | Functions work. Parameters and local names are still missing | [Names](../guides/naming.md) |
| Linux support | Experimental. GitHub builds and tests every change on Ubuntu 24.04. Releases are Windows only | [Linux](../guides/linux.md) |
| Every games console | Many work, with limits | [Platforms](../guides/platforms.md) |
| C# from .NET programs, without needing .NET or ILSpy | Working | [.NET](../design/dotnet.md) |

### Windows 95

Every function should come back in its original language, with no placeholders. Code first written in assembly stays in assembly. The
rebuilt system must still pass the startup, Setup and full-install tests.

### Games consoles

The aim is to support every console. Each one is tested with programs people can legally use, and every program is listed in
[Tested software](../guides/tested-software.md).

Being supported doesn't mean all of a console's hardware works. These gaps were recorded in November 2026:

| System | What's still missing |
|---|---|
| PlayStation | Some commands of the GTE, its graphics maths chip |
| Nintendo 64 | Pictures from the graphics chip. Its small built-in programs (microcode) come back as data, not source |
| Game Boy Advance | Interrupts, some ways of loading data, and some switch tables |
| Nintendo DS | 3D graphics, some hardware, overlays, compressed ARM9 programs and DSi files |
| 32X and Saturn | Some hardware, interrupts and some jump tables |
| Dreamcast | 3D graphics, sound programs, disc commands, interrupts and some disc images |
| GameCube, Wii and Wii U | Their hardware, interrupts, and GameCube, Wii and Wii U discs or packages |
| Atari 5200 and Jaguar | Some large cartridges, and the Jaguar's graphics and sound processors |
| WonderSwan and 3DO | Some hardware and memory features. No real programs people could legally use were found to test |
| CD-i | The disc's folders, the operating system's behaviour, and most video hardware |
| Vectrex | Large cartridges, timers, interrupts, sound and the built-in system's behaviour |
| Neo Geo Pocket | Timers, interrupts, the sound processor and some large cartridges |
| Odyssey 2 and Channel F | Tests with real programs. So far, only cartridges made for the tests have been used |
| PC-FX | Not started. No programs people could legally use were found to test |

Commercial games may also be encrypted or use hardware that isn't supported.

### Translation

Every translation is checked by running the original and translated programs. If CodeBreaker can't translate something faithfully, it should say
why. The [language scoreboard](../design/languages.md#scoreboard) shows each language's results.

### Linux

Everything that makes sense on Linux should work as it does on Windows. GitHub already builds and tests it there. The app's window needs
Windows.

## How work gets finished

1. Decide what "done" means before starting.
2. Test on real programs, not just small examples.
3. Update the docs, known problems and [tested software](../guides/tested-software.md) along with the code.
4. Report what failed, wasn't tested or is still missing. Don't hide it.

The old track-by-track record, as of 3.0.0:
[ROADMAP.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/ROADMAP.md).
