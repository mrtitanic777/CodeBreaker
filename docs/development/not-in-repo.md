[Documentation](../README.md) / Development

# What isn't in the repository

The repository has CodeBreaker's source and the data it needs, not the programs you study, the tools and private keys you supply, or your
results. Most features work without these; a command that needs one usually says which setting to change.

## Connect your files and tools

Use **Settings** in the app, or copy `settings.example.json` to `settings.json` (Git ignores it). See every setting and whether its path
exists:

```powershell
codebreaker settings
```

A setting is taken from the first of: the environment variable `CB_<NAME>` (such as `CB_OPENWATCOM`); `settings.json`; `codebreaker.json` in
the work folder; a tool attached in the app; a tool found on the computer (a JDK, Visual Studio); the default. Relative paths in
`settings.json` start from CodeBreaker's folder, those in `codebreaker.json` from the work folder.

A **work folder** (the `work_folder` setting) holds everything for one program or product: originals, results and settings.

Only use files you have the right to use.

### Programs and reference files

| What | Setting |
|---|---|
| Original programs | `corpus`, `corpora` (your work folder) |
| SDKs, driver kits and debug symbols of the program's time | `reference` |
| Windows 95 Setup disc, boot disk, installed disk image | `win95_setup_iso`, `win95_boot`, `win95_installed_hd` |
| Xbox 360 games, for tests that read a real title | `xbox360_games` (or `CB_GAMES`) |

### Compilers and build tools

`toolchains/` is not in Git. Put tools there, or point each setting elsewhere.

| What | Setting | Usual place |
|---|---|---|
| OpenWatcom | `openwatcom` | `toolchains/openwatcom/rel` |
| Microsoft C 6.0a | `msc6` | `toolchains/microsoft/compilers/msc-6.0a` |
| Visual C++ 1.52c | `msvc152` | `toolchains/microsoft/compilers/msvc-1.52c` |
| Visual C++ 2.0 | `period_compiler` | `toolchains/microsoft/compilers/msvc-2.0/BIN` |
| Visual C++ 1.10 for Windows NT, 2.1 and 4.0, for `build --microsoft` | none (beside `period_compiler`) | `toolchains/microsoft/compilers/msvc-1.10-nt`, `msvc-2.1`, `msvc-4.0` (`BIN`, and `LIB` of the first two) |
| Macro Assembler 6.11 or 6.13, for `build --microsoft` | none | `toolchains/microsoft/assemblers/masm-6.11`, `masm-6.13` |
| Microsoft C 2.03, XENIX C | `kits` (`msc203`, `xenix86`), `xenix_c` | Any folder |
| Microsoft Macro Assembler | `masm` | `toolchains/masm` |
| Visual Studio, MSBuild, CMake | `visual_studio`, `msbuild`, `cmake` | Found automatically |
| C++ compiler for checking translated code | `host_cxx` | Found automatically, or `g++` on `PATH` |
| JDK 11 or newer (the tests use 21) | `java` | Found automatically, including `JAVA_HOME` |
| PowerPC compiler and libraries | `powerpc_tools`, `powerpc_lib` | Any folder |
| PowerPC binutils with VMX128, for the recompiler's tests | `ppc_binutils` | `toolchains/powerpc-binutils` |
| Windows 3.1 DLL kit | none | `toolchains/microsoft/libs/win31-kit` |
| Visual C++ 4.0 libraries, for `identify --learn` | none (give the path) | `toolchains/microsoft/compilers/msvc-4.0/LIB` |

The language tests also look in `toolchains` for compilers such as Free Pascal, Swift, Zig, Kotlin and Scala
([Languages](../design/languages.md)). CodeBreaker's changes to OpenWatcom are on the `codebreaker` branch of
[open-watcom-v2](https://github.com/mrtitanic777/open-watcom-v2).

### Xbox 360

| What | Setting |
|---|---|
| A runtime for converted games other than CodeBreaker's own (the folder with `x360.cmake`) | `xbox360_runtime` |
| Your private signing keys (default `keys/`) | `xbox360_keys` |
| Xbox 360 SDK, for converted Java games | `xbox360_sdk` (found automatically) |
| Extra programs for the `crypto` tools | `xbox360_crypto_bin` |

No private key is needed to open or convert XEX files; [Xbox 360 formats](../xbox360/formats.md#xex) explains signing.

> [!WARNING]
> Keep private keys to yourself. Git ignores everything in `keys` except its README.

### .NET and XNA

CodeBreaker has its own .NET decompiler. These tools are optional unless the feature needs them:

| What | Setting | Else found |
|---|---|---|
| ILSpy's `ilspycmd`, to use or compare | `ilspycmd` | automatically |
| de4dot, for obfuscated programs | `de4dot` | `PATH`, or `../_tools/de4dot` |
| MonoGame's effect compiler | `mgfxc` | `PATH` |
| ffmpeg, for game audio | `ffmpeg` | `PATH` |
| MonoGame DesktopGL and the .NET 8 SDK, to build XNA ports | none | the .NET SDK and NuGet |
| XNA Game Studio 4.0, for stand-ins for XNA's online features | none | Windows' shared .NET libraries |

### Your own fixes

`java_overlays` (no default) adds fixes to converted Java games; `xna_overlays` (default `xna/overlays` in the state folder) adds fixes and
shaders to XNA ports.

### Test files

Private test files go in `test-inputs/`, which Git ignores; some tests also look beside CodeBreaker's folder (for `Windows95` and others). A
test skips itself when its files are missing. Every real program tested is listed in [Tested software](../guides/tested-software.md).

## Where results go

`convert` puts results beside the input, in `<name>-codebreaker`; `--out` or the `converted` setting moves them.

Longer-running tools (Xbox 360 recompilation, XNA ports) use **project folders**, in `converted`, else `converted` in the work folder, else
`work/converted`:

```text
<name>/
  README.txt     what the program is, what was done, and how to build the result
  project.json   the same for tools, including the program's SHA-1
  original/      a copy of the program
  src/           source code and build files
  assets/        extracted resources and data
  build/         programs built from the source
  reports/       reports, listings and logs
```

A project is found by its program's SHA-1, so several tools on one file fill one folder.

The **state folder** (function records, caches, temporary builds) is the `state` setting, else `codebreaker` in the work folder, else
`work/state`.

> [!WARNING]
> Deleting the state folder loses the saved analysis, including function names and results, not just caches.

State caches are capped at 2 GB (`cache_max_gb`) and the shared build cache at 6 GB (`build_cache_max_gb`).

```powershell
codebreaker tidy-state --dry
```

shows what is used and could be removed. Without `--dry` it removes old caches, files of stopped runs, and compiler object files of projects
not built for two weeks; records, your fixes and built programs stay (`--keep-builds` also keeps object files). Files it doesn't recognise
are removed only with `--stray`, so check the list first.
