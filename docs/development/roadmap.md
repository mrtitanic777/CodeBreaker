[Documentation](../README.md) / Development

# Roadmap

**The main goal:** turn any program back into readable source that people can change, **in the language it was originally written in**, and
check that it behaves the same. The [changelog](../../CHANGELOG.md) lists what has changed and the known problems. No dates are promised.

## Up next

1. **64-bit Windows accuracy.** Start with functions that finish differently from the original, and report the first memory address that
   differs. Many functions in large programs are only weakly checked, don't match or don't compile.
2. **More native programs in their original language.** CodeBreaker recognises many native languages, but only C and some C++ come back as
   themselves ([Languages](../design/languages.md)).
3. **C++ recovery:** optimised code, templates, classes without virtual functions, and functions that go missing in large programs
   ([C++ output](../guides/cpp-output.md)).
4. **More language features,** including generics and C# records.

Also open:

- CodeBreaker's own tests have crashed twice (once on GitHub, once on a development PC). The cause is unknown and it could affect the app.
- Bringing the Xbox 360 tools together as one engine ([Xbox 360](../xbox360/README.md)).

## Where the goals stand

| Goal | Where it stands | More |
|---|---|---|
| Windows 95 in its original languages, no placeholders, still passing the boot, Setup and install tests (assembly stays assembly) | In progress | [Windows 95](../windows95/README.md) |
| Every games console, each tested with programs people can legally use | Many work, with limits | [Platforms](../guides/platforms.md), [Tested software](../guides/tested-software.md) |
| Xbox 360 games that run on a PC | In progress | [Games](../xbox360/games.md) |
| Translation between languages, checked by running both; a construct that can't be translated faithfully is refused with the reason | Works for some languages and features | [Translator](../design/translator.md) |
| Faster conversion and checking | Ongoing | [Speed](speed.md) |
| Simple steps for adding a platform | Working. Platforms are built in (format drivers are plug-in DLLs since 4.0.0) | [Adding a platform](adding-a-platform.md) |
| SDK for other programs | Working and growing | [SDK](../sdk/README.md) |
| Clear names that don't change behaviour | Functions work; parameter and local names are missing | [Names](../guides/naming.md) |
| Linux | Experimental; built and tested on every change. Releases are Windows only | [Linux](../guides/linux.md) |
| C# from .NET programs without .NET or ILSpy | Working | [.NET](../design/dotnet.md) |

## Console gaps not in the platform table

Recorded in November 2026, not checked again. [Platforms](../guides/platforms.md) lists each platform's other limits.

| System | Missing |
|---|---|
| Game Boy Advance | Interrupts, some ways of loading data, some switch tables |
| Nintendo DS | 3D graphics, some hardware, overlays, compressed ARM9 programs, DSi files |
| 32X, Saturn | Some hardware, interrupts, some jump tables |
| Dreamcast | 3D graphics, sound programs, disc commands, interrupts |
| GameCube, Wii, Wii U | Discs and packages, interrupts |
| Vectrex, Neo Geo Pocket | Vectrex timers, interrupts, sound and system behaviour; the Neo Geo Pocket's sound processor |
| CD-i | The operating system's behaviour and most video hardware |
| PC-FX | Not started: no programs people could legally use were found |

Commercial games may also be encrypted or use unsupported hardware.

## How work gets finished

1. Decide what "done" means before starting.
2. Test on real programs, not just small examples.
3. Update the docs, known problems and [tested software](../guides/tested-software.md) with the code.
4. Report what failed, wasn't tested or is still missing.
