# CodeBreaker documentation

New here? The [main README](../README.md) shows what CodeBreaker does, how to get it and how to convert a first program.

## Use it

| Page | What it covers |
|---|---|
| [Platforms](guides/platforms.md) | What CodeBreaker reads, what it writes back, how far each is checked |
| [C++ output](guides/cpp-output.md) | Compiled C++ programs back as C++ |
| [Java](guides/java.md) | Decompiling and converting Java programs, and how converted programs manage memory |
| [Porting an old C program](guides/port.md) | A DOS program's C made to build and run today |
| [Exact rebuilds](guides/exact-rebuilds.md) | Rebuilding an old program byte for byte |
| [Names](guides/naming.md) | Finding, suggesting and reviewing function names |
| [MCP server](guides/mcp.md) | Using CodeBreaker from an AI assistant |
| [Add-ons](guides/add-ons.md) | Your own file format in CodeBreaker: the `Addons` folder |
| [USB stick](guides/usb.md) | One stick for any Windows from XP on |
| [Linux](guides/linux.md) | Building the experimental Linux version |
| [Files and tools you add](development/not-in-repo.md) | What isn't in the repository, and how to connect your own |
| [Writing a driver for Windows 9x](guides/windows-9x-drivers.md) | A VxD and its 16-bit half from your own source, with CodeBreaker's assembler, compiler and linker |
| [Environment variables](reference/environment.md) | Every variable CodeBreaker reads (generated) |
| [Tested software](guides/tested-software.md) | Every real program tried, where it came from, and its result |

## Xbox 360 and Windows 95

| Page | What it covers |
|---|---|
| [Xbox 360](xbox360/README.md) | What works, and where to start |
| [Games](xbox360/games.md) | Turning a game into C++ for a PC |
| [Recompiler](xbox360/recompiler.md) | How the console's code becomes C++ |
| [Runtime](xbox360/runtime.md) | What a converted game runs on |
| [Java games](xbox360/java-ports.md) | Converted Java games on the console |
| [File formats](xbox360/formats.md) | XEX programs, STFS packages, NAND images and their cryptography |
| [Windows 95](windows95/README.md) | What has been rebuilt and proven, drivers included, and what is left ([every module](windows95/modules.tsv)) |
| [Lessons](windows95/lessons.md) | Traps in rebuilding 16-bit Windows code |

## Build on it

| Page | What it covers |
|---|---|
| [SDK guide](sdk/README.md) | Using CodeBreaker from your own program |
| [SDK reference](sdk/reference/README.md) | Every function and type (generated) |
| [Samples](../samples/README.md) | Small programs to learn from |

## How it works

| Page | What it covers |
|---|---|
| [Architecture](design/architecture.md) | The layers, the path a binary takes, the engine for each job, and how results are judged |
| [The kernel](design/kernel.md) | This repository's new shape: the kernel, its managers, what is done and what it gains |
| [Decompiler](design/decompiler.md) | How machine code becomes readable source |
| [Disassembler](design/disassembler.md) | How instructions are read, and how that compares with Capstone and Zydis |
| [L2](design/l2.md) | The one typed tree every language and binary shares |
| [Translator](design/translator.md) | How code moves between languages |
| [Languages](design/languages.md) | Which languages go in and out, and how well |
| [.NET](design/dotnet.md) | The C# decompiler, and Java to C# |
| [Compiler tools](design/compiler-tools.md) | The built-in assembler, linker and compilers, and where they came from |
| [The Ghidra fork](design/decompiler-fork.md) | Where the decompiler's core came from, and every change to it |

## Work on it

| Page | What it covers |
|---|---|
| [Contributing](../CONTRIBUTING.md) | Start here |
| [Rules](../RULES.md) and [index](../INDEX.md) | The rules the build enforces, and every component |
| [C++ guide](development/cpp-guide.md) | How the code is written, tested and built |
| [WinCompiler](development/own-compiler.md) | CodeBreaker's own compiler for C and C++ of the 1990s: how to call it, its switches, what is missing |
| [Microsoft's code, as measured](development/own-compiler-rules.md) | The rules WinCompiler follows to make the same instructions |
| [Adding a platform](development/adding-a-platform.md) | What a platform needs, and the shared source writer |
| [Format readers](development/format-readers.md) | File readers made from descriptions |
| [Speed](development/speed.md) | How speed is measured, and the latest numbers |
| [Making a release](development/releasing.md) | Testing, packaging and publishing |
| [Roadmap](development/roadmap.md) | What's next and what's missing |
| [History](history.md) | How CodeBreaker got here |

## Keeping these pages useful

- Say what is true **today**. Finished work goes in the [changelog](../CHANGELOG.md).
- One subject, **one** page. Link to it instead of repeating it.
- Check each command, setting and path against the code, date results that may change, and be honest about limits.
- If you move a page or heading, update its links and the code comments that cite it.
- Don't edit the generated pages. The SDK reference comes from the comments in `include/cb`: run the test `sdk.reference.is_current` with
  `CB_SDK_REFERENCE_UPDATE=1`.
- Add every new program you test to [Tested software](guides/tested-software.md).
