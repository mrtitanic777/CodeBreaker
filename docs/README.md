# CodeBreaker documentation

New to CodeBreaker? Start with the [main README](../README.md). It explains what CodeBreaker does, how to download it and how to
convert your first program. Then pick what you need below.

| I want to... | Start with |
|---|---|
| See if my program or console is supported | [Platforms](guides/platforms.md) |
| Connect my own tools and files | [What isn't in the repository](development/not-in-repo.md) |
| Understand how CodeBreaker works | [Architecture](design/architecture.md) |
| Use CodeBreaker in my own program | [SDK](sdk/README.md) |
| Help improve CodeBreaker | [Contributing](../CONTRIBUTING.md), then the [C++ guide](development/cpp-guide.md) |
| See what's next | [Roadmap](development/roadmap.md) |

## Guides

Learn how to use CodeBreaker.

| Guide | What it covers |
|---|---|
| [Platforms](guides/platforms.md) | The systems CodeBreaker supports, what it writes for each, and their limits |
| [Tested software](guides/tested-software.md) | Every real program tested, where it came from, and its results |
| [C++ output](guides/cpp-output.md) | Turning compiled C++ programs back into C++ |
| [Java](guides/java.md) | Decompiling and converting Java programs |
| [Names](guides/naming.md) | Finding, suggesting and reviewing function names |
| [Exact rebuilds](guides/exact-rebuilds.md) | Rebuilding an old program byte for byte |
| [MCP server](guides/mcp.md) | Using CodeBreaker with an AI assistant |
| [Linux](guides/linux.md) | Building the experimental Linux version |
| [USB stick](guides/usb.md) | One stick that runs on any Windows from XP on |
| [Environment variables](reference/environment.md) | Every environment variable CodeBreaker reads, what it changes, and the one on/off rule |

## Windows 95

| Page | What it covers |
|---|---|
| [Windows 95](windows95/README.md) | What has been rebuilt and tested, and what's left |
| [Lessons](windows95/lessons.md) | Mistakes to avoid when rebuilding 16-bit Windows code |
| [Drivers](windows95/vxd.md) | Rebuilding and testing virtual device drivers (VxDs) |
| [First experiment](https://github.com/mrtitanic777/CodeBreaker/tree/master/docs/windows95/premise-proof) | Code and notes from the September 2026 test that started this work |
| [Module data](windows95/modules.tsv) | The audit's results for each module, as a table file |

## Xbox 360

| Page | What it covers |
|---|---|
| [Xbox 360](xbox360/README.md) | What works today, and the plan to bring it all into one engine |
| [Games](xbox360/games.md) | Turning a game into C++ for a PC, and how well tested games work |
| [Recompiler](xbox360/recompiler.md) | How Xbox 360 code becomes C++ |
| [Runtime](xbox360/runtime.md) | What a converted game runs on: the runtime contract, the runtime engine and the SDK converter |
| [XEX files](xbox360/xex.md) | Reading, changing and signing Xbox 360 programs |
| [STFS packages](xbox360/stfs.md) | The package format used for saves and downloads |
| [Toolchain](xbox360/toolchain.md) | What the original compiler and linker leave in a program |
| [Java games](xbox360/java-ports.md) | Converting Java games for Xbox 360 |
| [NAND](xbox360/nand.md) | Xbox 360 NAND images, the facts, and the image-building design note |
| [Crypto analysis](xbox360/crypto-analysis.md) | Research notes from testing the console's cryptographic primitives |

## SDK

| Page | What it covers |
|---|---|
| [SDK guide](sdk/README.md) | Getting started, the rules and how the SDK is designed |
| [SDK reference](sdk/reference/README.md) | Every function and type, generated from the headers |
| [Samples](../samples/README.md) | Small programs to learn from |

## How CodeBreaker works

| Page | What it covers |
|---|---|
| [The system design](DESIGN.md) | The layers: platform, kernel, drivers, subsystems, SDK and shells |
| [Architecture](design/architecture.md) | The path a binary takes, and how results are kept and judged |
| [Engines](design/engines.md) | The engine used for each job |
| [Decompiler](design/decompiler.md) | How compiled code becomes readable source |
| [Decompiler core](design/decompiler-fork.md) | Where its core came from, and what CodeBreaker has changed |
| [L2](design/l2.md) | The shared form CodeBreaker uses for programs |
| [Translator](design/translator.md) | How code moves between languages |
| [Languages](design/languages.md) | Supported languages, language detection and test results |
| [.NET](design/dotnet.md) | The C# decompiler, and translating Java to C# |
| [Compiler tools](design/compiler-tools.md) | The built-in assembler, linker and compilers |
| [Java memory](design/java-runtime.md) | How converted Java programs manage memory |

## Development

| Page | What it covers |
|---|---|
| [C++ guide](development/cpp-guide.md) | How to write, test and build the code |
| [Adding a platform](development/adding-a-platform.md) | What a platform needs, with an example and checklist |
| [Source writer](development/source-writer.md) | The shared writer for console source code |
| [Format readers](development/format-readers.md) | Making file readers from format descriptions |
| [Speed](development/speed.md) | Measuring speed and keeping CodeBreaker fast |
| [What isn't in the repository](development/not-in-repo.md) | Optional tools and files, and where results go |
| [Making a release](development/releasing.md) | Testing, packaging and publishing |
| [Roadmap](development/roadmap.md) | What's next, and what's still missing |
| [Fast x86 decoder](design/sleigh-compiled.md) | How an instruction is read from its description, faster than Zydis |
| [Disassembler against Capstone](disassembler-vs-capstone.md) | How the two compare, measured |
| [The move from `src/`](MIGRATION.md) | Where the first repository's code went |
| [History](history.md) | How CodeBreaker got here, and where to find older records |

## Keeping the docs useful

- Say what's true **today**. Put finished work in the [changelog](../CHANGELOG.md), not in long logs here.
- Check each command, setting and path against the code. Date results that may change, and be honest about limits.
- Give each subject **one** page. Link to that page instead of repeating it.
- If you move a page or heading, update its links and any code comments that mention it.
- Don't edit the SDK reference. Change the comments in `include/cb`, then run the test `sdk.reference.is_current` with `CB_SDK_REFERENCE_UPDATE=1`.
- Add every new program you test to [Tested software](guides/tested-software.md).
