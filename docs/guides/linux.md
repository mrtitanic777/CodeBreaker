[Documentation](../README.md) / Guides

# CodeBreaker on Linux

How to build and test CodeBreaker on 64-bit Linux, and what doesn't work there yet.

> [!NOTE]
> Linux support is **experimental**: releases are for Windows only. The results below are from Ubuntu 24.04 in WSL on 2026-12-21.

## At a glance

| Question | Answer |
|---|---|
| Is it supported? | Experimental; releases are for Windows only |
| How do I build it? | `Tools/Scripts/src/build_linux.sh` |
| How well does it work? | 7,072 tests passed, 17 failed, 461 skipped (Ubuntu 24.04, 2026-12-21; see "Test it") |
| Biggest limit | The window and the 16-bit compiler and linker run on Windows only |

## Build it

You need Git, CMake 3.20 or newer, Ninja, a C++20 compiler and OpenSSL's development files (`libssl-dev`). GCC 13 is the only
compiler that has been tested. On Ubuntu:

```bash
sudo apt-get install git cmake ninja-build g++ libssl-dev
```

Then, from CodeBreaker's folder:

```bash
Tools/Scripts/src/build_linux.sh
```

The script builds Unicorn **2.1.4** into `work/linux-deps/prefix` the first time (Ubuntu's package is another
version and doesn't work properly), then builds `codebreaker`, `cb_tests` and the decompiler engine's programs into `build/linux`.
Give it another folder under `build` as its argument to build there; `CB_BUILD_JOBS` sets how many jobs it runs (8 by default).

## Run it

```bash
build/linux/Migrated/bin/Release/codebreaker --help
```

The knowledge database (SQLite) doesn't work on Windows drives in WSL, such as `/mnt/c`. If CodeBreaker's folder is on one, put its
working files on a Linux drive:

```bash
export CB_STATE=~/cb-state CB_KNOWLEDGE_DB=~/cb-state/knowledge.v2.sqlite
```

## Test it

```bash
build/linux/Migrated/bin/Release/cb_tests                       # everything
build/linux/Migrated/bin/Release/cb_tests --filter "formats."   # one area
build/linux/Migrated/bin/Release/cb_tests --shard 0/8           # one eighth of them (0 to 7), to run eight at once
```

On 2026-12-21, **7,072 tests passed, 17 failed and 461 were skipped**. Eleven of the 17 were fixed the same day. Those left are recorded
results that are out of date on Windows too ([known failures](../../tests/exe_gate/known_failures.txt)), a 16-bit record that is being
changed, and a sample program that is not kept in the repository. The window's own tests need Windows.

Tests that need what Linux doesn't have yet are reported as passed with
"(not run off Windows ...)" (`CB_WINDOWS_ONLY`) or skipped with what they need (a JDK, the .NET runtime, a period toolchain).

What works on Linux and is tested there includes:

- The decompilers and the file-format readers, with Capstone and Unicorn.
- The DOS executive (`Subsystems/Verify.Exact/src/exact/emu/dosexec`): it runs DOS programs on Unicorn, with DOS file names matched to Linux files whatever
  their case.
- The translators' judges: a Python program translated to C++17 is built with `g++` and checked against `python3`; C and Java run with
  GCC; Objective-C, D and Swift use `clang`, `ldc2` and `swiftc` when they are on the `PATH`.
- Downloads (OpenSSL instead of WinHTTP).

## How the code stays portable

Other code uses `Kernel/Runtime` for anything that differs between systems. These headers don't contain Windows or Linux types. Where the code
is very different, files ending in `_win.cpp` and `_posix.cpp` hold each version.

| Header | What it covers |
|---|---|
| `fs.hpp`, `random_file.hpp` | Files, folders, mapped files, temporary folders and environment variables |
| `file_lock.hpp` | Locks shared between processes |
| `process.hpp` | Starting programs, reading their output and stopping them after a time limit |
| `dynlib.hpp` | Loading Unicorn, Capstone and Z3 |
| `sys.hpp` | Terminals, time, memory, processor use and priorities |
| `socket.hpp` | TCP connections |
| `crypto.hpp` | Hashes, encryption and random data, using Windows CNG or OpenSSL |

In code outside `core`:

- Don't include `<windows.h>`, or use wide strings or Windows' `_w` functions.
- Don't make paths with drive letters or backslashes, and don't call `cmd`.
- If an area must use Windows directly, keep it in a matching `_win.cpp` file and add a `_posix.cpp` one.

Some code outside `core` still uses Windows directly. That includes the app's window, which only works on Windows. Other code
*describes* Windows programs, which is fine on any system.

Programs the tests start keep names ending in `.exe` on Linux, such as `cb_worker_probe.exe`, but they're ordinary Linux programs.

## What's next

1. Settings that hold Windows paths (the period toolchains under `toolchains/`) stop the DOS compilers' tests on Linux: the toolchain
   locator should find them in the checkout on any system.
2. The 16-bit compiler and linker (`x86cc`, `x86link`) run in-process on Windows only.
3. The app's window is Windows-only; on Linux, use `codebreaker` from a terminal or its MCP server.
4. Test features that need outside programs, such as starting Windows 95 in QEMU.

The full record, including the 2026-11-14 list of Windows-only code, as of 3.0.0:
[LINUX.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/LINUX.md).
