# What isn't in the repository

The repository has CodeBreaker's source and the data it needs. It doesn't include the programs you study, the tools or private keys you
supply, or your results. This page explains how to connect them and where results go.

Most features work without these extras. If a command needs something that's missing, it usually tells you which setting to change.

## Connect your files and tools

Use **Settings** in the app, or copy `settings.example.json` to `settings.json`. Git ignores `settings.json`. To see every setting and check
whether its path exists, run:

```powershell
codebreaker settings
```

CodeBreaker looks for each setting in this order:

1. An environment variable named `CB_` plus the setting's name in capitals, such as `CB_OPENWATCOM`
2. `settings.json`
3. `codebreaker.json` in your work folder
4. A tool you've attached in the app
5. A tool found on your computer, such as a JDK or Visual Studio
6. The default

Relative paths in `settings.json` start from CodeBreaker's folder. Those in a work folder's `codebreaker.json` start from that work folder.

A **work folder** holds everything for one program or product you're studying: its original files, results and settings. Choose one with
`work_folder`.

## What you can add

None of these come with CodeBreaker. Only use files you have the right to use.

### Programs and reference files

| What | Setting | Usual place |
|---|---|---|
| Original programs to study | `corpus`, `corpora` | Your work folder |
| SDKs, driver kits and debug symbols from the program's time | `reference` | Your work folder |
| Windows 95 Setup disc, boot disk and installed disk image | `win95_setup_iso`, `win95_boot`, `win95_installed_hd` | Your work folder |
| Xbox 360 games, for the tests that read a real title | `xbox360_games` (or `CB_GAMES`) | Any folder |

### Compilers and build tools

The `toolchains` folder is not in Git. Put the tools there, or point each setting at them.

| What | Setting | Usual place |
|---|---|---|
| OpenWatcom | `openwatcom` | `toolchains/openwatcom/rel` |
| Microsoft C 6.0a | `msc6` | `toolchains/microsoft/compilers/msc-6.0a` |
| Visual C++ 1.52c | `msvc152` | `toolchains/microsoft/compilers/msvc-1.52c` |
| Visual C++ 2.0 | `period_compiler` | `toolchains/microsoft/compilers/msvc-2.0/BIN` |
| Microsoft C 2.03 and Microsoft's XENIX C compiler | `kits` (`msc203`, `xenix86`) and `xenix_c` | Any folder |
| Microsoft Macro Assembler | `masm` | `toolchains/masm` |
| Visual Studio, MSBuild and CMake | `visual_studio`, `msbuild`, `cmake` | Found automatically |
| C++ compiler for checking translated code | `host_cxx` | Found automatically, or `g++` on `PATH` |
| JDK 11 or newer (the unit tests use JDK 21) | `java` | Found automatically, including through `JAVA_HOME` |
| PowerPC compiler and libraries | `powerpc_tools`, `powerpc_lib` | Any folder |
| PowerPC tools that support the Xbox 360's VMX128 instructions, for the recompiler's tests | `ppc_binutils` | `toolchains/powerpc-binutils` |
| Windows 3.1 DLL kit | None | `toolchains/microsoft/libs/win31-kit` |
| Visual C++ 4.0 libraries, for learning to recognise library code (`identify --learn`) | None: give the path in the command | `toolchains/microsoft/compilers/msvc-4.0/LIB` |

The language tests also look for compilers such as Free Pascal, Swift, Zig, Kotlin and Scala in `toolchains`. See
[Languages](../design/languages.md).

CodeBreaker's changes to OpenWatcom are on the `codebreaker` branch of
[open-watcom-v2](https://github.com/mrtitanic777/open-watcom-v2).

### Xbox 360

| What | Setting | Usual place |
|---|---|---|
| Runtime for building converted games (the folder with `x360.cmake`). Without it, CodeBreaker still converts games | `xbox360_runtime` | Any folder |
| Your own private signing keys | `xbox360_keys` | `keys` in CodeBreaker's folder |
| Xbox 360 SDK, for converted Java games | `xbox360_sdk` | Found automatically |
| Extra programs for the `crypto` tools | `xbox360_crypto_bin` | Any folder |

You don't need a private key to open or convert XEX files. [Xbox 360 executables](../xbox360/xex.md) explains signing.

> [!WARNING]
> Keep private keys to yourself. Git ignores all `.key` files and everything in `keys` except its README.

### .NET and XNA

CodeBreaker has its own .NET decompiler. These tools are optional, unless the feature you're using needs them:

| What | Setting | Where CodeBreaker looks |
|---|---|---|
| ILSpy's `ilspycmd`, to use or compare instead of the built-in decompiler | `ilspycmd` | Found automatically |
| de4dot, for obfuscated programs | `de4dot` | `PATH`, or `../_tools/de4dot` |
| MonoGame's effect compiler, for XNA ports | `mgfxc` | `PATH` |
| ffmpeg, for converting game audio | `ffmpeg` | `PATH` |
| MonoGame DesktopGL and the .NET 8 SDK, for building XNA ports | None | The .NET SDK and NuGet |
| XNA Game Studio 4.0, for making stand-ins for XNA's online features | None | Windows' shared .NET libraries |

### Your own fixes

| What | Setting |
|---|---|
| Fixes added to converted Java games | `java_overlays` (no default) |
| Fixes and shaders added to XNA ports | `xna_overlays` (default: `xna/overlays` in the state folder) |

### Test files

Private test files go in `test-inputs`, which Git ignores. Some tests also look beside CodeBreaker's folder for `Windows95` and other folders. A test skips
itself when its files are missing. Every real program tested is listed in [Tested software](../guides/tested-software.md).

## Where results go

`convert` puts its results beside the file you convert, in `<name>-codebreaker`. To put them somewhere else, use `--out` or the `converted`
setting.

Some longer-running tools, including Xbox 360 recompilation and XNA ports, use **project folders**. These go in the folder set by
`converted`, or `converted` in your work folder. If you haven't set either, they go in `work/converted`. Each project has the same layout:

```text
<name>/
  README.txt     what the program is, what was done, and how to build the result
  project.json   the same record for tools, including the program's SHA-1
  original/      a copy of the original program
  src/           source code and build files
  assets/        extracted resources and data
  build/         programs built from the source
  reports/       reports, listings and logs
```

CodeBreaker finds a project by its program's SHA-1, so using several of these tools on the same file adds to one folder.

The **state folder** holds recovered function records, caches and temporary builds. It's the folder in `state`, or `codebreaker` in your work folder.
If you haven't set either, it's `work/state`.

> [!WARNING]
> Deleting the state folder resets CodeBreaker. You'll lose its saved analysis, including function names and results, not just its caches.

| Cache | Default limit | Setting |
|---|---|---|
| State caches | 2 GB | `cache_max_gb` |
| Shared build cache | 6 GB | `build_cache_max_gb` |

To see what's using space, and what could be removed, without deleting anything:

```powershell
codebreaker tidy-state --dry
```

Without `--dry`, it removes old caches, files left by stopped runs, and compiler object files from projects that haven't been built for two
weeks. It keeps your records, your own fixes and any programs you've built. Use `--keep-builds` to keep the object files too. Files it
doesn't recognise are only removed if you add `--stray`, so check the list first.
