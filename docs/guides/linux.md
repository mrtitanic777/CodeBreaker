[Documentation](../README.md) / Guides

# CodeBreaker on Linux

> [!NOTE]
> Linux support is **experimental**: releases are for Windows only. The results below are from Ubuntu 24.04 in WSL.

The window and the built-in C compilers and linker run on Windows only, and 64-bit Windows programs can't be checked.

## Build it

You need Git, CMake 3.20 or newer, Ninja, a C++20 compiler (only GCC 13 is tested) and OpenSSL's development files. On Ubuntu:

```bash
sudo apt-get install git cmake ninja-build g++ libssl-dev
tools/Scripts/src/build_linux.sh
```

The script builds Unicorn **2.1.4** into `work/linux-deps/prefix` the first time (Ubuntu's package is another version and doesn't work
properly), then `codebreaker`, `cb_tests` and the decompiler programs into `build/linux`. Its argument names another folder under `build`;
`CB_BUILD_JOBS` sets the jobs (default 8).

## Run it

```bash
build/linux/Migrated/bin/Release/codebreaker --help
```

The knowledge database (SQLite) doesn't work on Windows drives in WSL (`/mnt/c`). If the folder is on one, put working files on a Linux
drive:

```bash
export CB_STATE=~/cb-state CB_KNOWLEDGE_DB=~/cb-state/knowledge.v2.sqlite
```

## Test it

```bash
build/linux/Migrated/bin/Release/cb_tests                       # everything
build/linux/Migrated/bin/Release/cb_tests --filter "formats."   # one area
build/linux/Migrated/bin/Release/cb_tests --shard 0/8           # one eighth (0 to 7), to run eight at once
```

On 2026-12-24, in a fresh copy, **6,588 tests passed, none failed, 1,130 were skipped**. Set `CB_HOMEBREW_SAMPLES=none` first, or
`source.writers.homebrew.samples_are_here` fails (the samples are not in the repository). Many skipped tests need such files. Tests that need
what Linux lacks report as passed with "(not run off Windows ...)" (`CB_WINDOWS_ONLY`) or are skipped with what they need (a JDK, the .NET
runtime, a period toolchain).

Tested on Linux: the decompilers and format readers with Unicorn, ZIP files and disc images, the DOS executive
(`subsystems/Verify.Exact/src/exact/emu/dosexec`, which matches DOS file names whatever their case), the translators' judges (Python to C++17
with `g++` against `python3`; C and Java with GCC; Objective-C, D and Swift with `clang`, `ldc2`, `swiftc` when on the `PATH`), and downloads
(OpenSSL instead of WinHTTP).

## Keeping code portable

Use `kernel/Runtime` for whatever differs between systems; its headers (`fs.hpp`, `file_lock.hpp`, `process.hpp`, `dynlib.hpp`, `sys.hpp`,
`socket.hpp`, `crypto.hpp`) expose no Windows or Linux types, and `_win.cpp` / `_posix.cpp` files hold each version. Outside the platform
layer, no `<windows.h>`, wide strings, drive letters, backslashes or `cmd` ([RULES](../../RULES.md), rule 13). Test programs keep `.exe`
names on Linux but are ordinary Linux programs.

## What doesn't work yet

Read from the source and the tests on 2026-12-24. The first four stop someone from doing on Linux what they can on Windows.

| What | Why | What it needs |
|---|---|---|
| The window | `shells/CodeBreaker.App/src/app/Windows` draws with Direct2D or GDI+ and handles Windows messages | A Linux drawing canvas and input; the pages themselves (`window_*.cpp` outside that folder) are already portable |
| Building 16 and 32-bit Windows code | The built-in compiler and linker (`x86cc`, `x86link`) are Windows only: the linker's file layer is Win32 | A POSIX file layer, then Linux builds of both |
| Judging 16, 32 and 64-bit Windows programs | It rebuilds each function first, so it needs those compilers; 64-bit needs Visual C++ or MinGW | The row above, and a MinGW cross-compiler for 64-bit |
| The period toolchains (Microsoft C 6.0a, MASM) | `settings.json` names them by Windows paths | The toolchain locator should find them under `toolchains/` on any system; the DOS executive that runs them already works |
| Porting (`port`) | Its cases run through `cmd.exe` | A shell runner for Linux programs |
| Capturing a program that unpacks itself (`capture`) | It starts a Windows program and reads its memory | Wine, or nothing: it is about Windows programs |
| Reading a console's flash over USB (`PicoFlasher`) | The serial port code is Win32 | A small `termios` version |
| Crash reports | Off Windows the system's own core dump is all there is | A signal handler that writes the same report |
| Starting Windows 95 in QEMU | Never tried on Linux | A test |
| A release package | Releases are for Windows only | A `.tar.gz` made on GitHub, once the window or the command line is worth releasing alone |

About 110 tests are not run off Windows. Most of them use `.cmd` files in place of real tools; written as shell scripts too, they would run on both.

A sensible order: the toolchain locator, the linker's file layer, the compiler, then judging works; the window last, because it is the most work.
