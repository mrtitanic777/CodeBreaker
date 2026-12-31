[Documentation](../README.md) / Guides

# CodeBreaker on Linux

> [!NOTE]
> Linux support is **experimental**. The results below are from Ubuntu 24.04 in WSL.

The window is the same one as on Windows: every page, light and dark, its own title bar. Rebuilt Windows programs are
[checked](#check-windows-programs) against the original here too.

## Install it

For 64-bit Intel and AMD computers with glibc 2.34 or newer and OpenSSL 3 or 4: Ubuntu 22.04, Debian 12, Fedora 36, or newer.

1. Download `CodeBreaker-X.Y.Z-linux-x64.zip` from the [releases](https://github.com/mrtitanic777/CodeBreaker/releases/latest) and unpack it where
   it can stay, such as your home folder.
2. In a terminal in that folder:

```bash
./install.sh
```

CodeBreaker is then in your applications menu, and `codebreaker` is a command. The script copies nothing but its icon and needs no password: the
program stays in the folder, and nothing outside your home folder changes. `./install.sh --remove` takes both away again. Without it,
`bin/codebreaker` opens the window just the same.

`codebreaker update`, or the window when a new version is out, installs the next one. If the window says it can't open, install Cairo and Pango
(`sudo apt-get install libpangocairo-1.0-0`).

## Build it

You need Git, CMake 3.20 or newer, Ninja, a C++20 compiler (only GCC 13 is tested) and the development files of OpenSSL and,
for the window, X11, Cairo and Pango. On Ubuntu:

```bash
sudo apt-get install git cmake ninja-build g++ libssl-dev pkg-config libx11-dev libcairo2-dev libpango1.0-dev
tools/Scripts/src/build_linux.sh
```

The script builds Unicorn **2.1.4** into `work/linux-deps/prefix` the first time (Ubuntu's package is another version and doesn't work
properly), then `codebreaker`, `cb_tests` and the decompiler programs into `build/linux`. Its argument names another folder under `build`;
`CB_BUILD_JOBS` sets the jobs (default 8). Without the last three packages the program is built without its window.

What it builds also runs on older systems than the one it is built on: the C++ library is inside each program, and
`tools/Scripts/src/linux/older_glibc.c` stands in for the few C library functions newer than glibc 2.34.

## Run it

```bash
build/linux/Migrated/bin/Release/codebreaker          # the window
build/linux/Migrated/bin/Release/codebreaker --help   # the commands
```

## The window

It is an X11 window, on Wayland desktops through XWayland, drawn with Cairo and Pango. The program opens those libraries only when a window is asked
for, so its commands run on a computer without a desktop. It uses the desktop's own programs, and does without one that is missing:

| What | With |
|---|---|
| Choosing files | GTK 3's dialog (KDE's on KDE), else `kdialog` or `zenity` |
| Opening a link or a folder | `xdg-open`, `gio` or `wslview`; the file is shown chosen in its folder where the file manager can |
| A notification | `notify-send`, else `gdbus` |
| Dark or light, the accent colour, animations | GNOME's settings (`gsettings`) or KDE's; a change shows at once |
| The size of everything | `Xft.dpi`, which the desktops set, else `GDK_SCALE` |

Its text is in Segoe UI if that is installed, else Selawik, Inter, Noto Sans, Open Sans, Ubuntu Sans or DejaVu Sans. The pages, what a click does and
the drawing are `shells/CodeBreaker.App/src/app/window`, for every system; `src/app/Posix` and `src/app/Windows` hold each system's frame and canvas.

The knowledge database (SQLite) doesn't work on Windows drives in WSL (`/mnt/c`). If the folder is on one, put working files on a Linux
drive:

```bash
export CB_STATE=~/cb-state CB_KNOWLEDGE_DB=~/cb-state/knowledge.v2.sqlite
```

## Check Windows programs

CodeBreaker compiles what it wrote and runs it beside the original in an emulator, so no Windows is needed:

| Program | What it is compiled with |
|---|---|
| 64-bit Windows | clang and its linker: `sudo apt-get install clang lld` (Fedora: `dnf`, Arch: `pacman -S`). Without them the code is written, not checked |
| 32 and 16-bit Windows | WinCompiler and CodeBreaker's linker, both part of CodeBreaker. With `CB_OWN_FRONT=0`, OpenWatcom's compilers, also part of it; they need an OpenWatcom folder for the headers and libraries (setting `openwatcom`, or `toolchains/`): one installed for Linux, or a copy of a Windows one. The measurements below were made with OpenWatcom's |

Measured on 2026-12-27 with the same files on both systems, as verified / weak / unverified / does not compile:

| File | Windows | Linux |
|---|---|---|
| A 64-bit C++ program (Visual C++) | 27 / 10 / 6 / 0 | 28 / 10 / 5 / 0 |
| A 64-bit C program (MinGW) | 43 / 23 / 24 / 4 | 39 / 19 / 28 / 8 |
| dciman32.dll, 32-bit | 37 / 15 / 11 / 0 | the same |
| wsock32.dll, 32-bit | 17 / 11 / 7 / 0 | the same |
| lzx16.dll, 16-bit | 31 / 3 / 0 / 0 | the same |

The 64-bit ones differ because the compilers do: Windows uses Visual C++. clang refuses a few functions Visual C++ takes, those whose declaration and
definition disagree. On Windows without Visual Studio, clang and `lld-link` on the `PATH` are used the same way.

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

## The period toolchains

The compilers under `toolchains/` are found on any system: the folder `CB_TOOLCHAINS` names, else `toolchains/` above the current folder or
the program. A Windows path in `settings.json` is passed over here. OpenWatcom's compilers and linker are part of `Core.so`; only their
headers, libraries and `wlink.lnk` are read from the folder, whose names are matched whatever their case. Module builds need the folder only
with `CB_OWN_FRONT=0`.

Compared on 2026-12-25 with the same code built on Windows, over OpenWatcom's own sources:

| What | Runs | Result |
|---|---|---|
| `wcc386` and `wcc` | 1,800 compiles, 8 sets of options | Every exit code and message the same; 559 of 563 objects the same |
| `wlink` | 586 links, 28 systems | Every message, program, symbol file and map (488) the same |

"The same" leaves out what must differ: the folder's name, the time of the link and the compiler's build date. Of the four other objects, two
hold `__TIME__`; two have CodeView information (`-hc`) with bytes that also change from run to run on Windows.

## What doesn't work yet

| What | Why | What it needs |
|---|---|---|
| Capturing a program that unpacks itself (`capture`) | It starts a Windows program and reads its memory | Wine, or nothing: it is about Windows programs |
| Reading a console's flash over USB (`PicoFlasher`) | The serial port code is written (2026-12-25), never tried on a device | A console and a PicoFlasher |
| Starting Windows 95 in QEMU | Never tried on Linux | A test |

A crash is reported as on Windows (what it was, and each caller as a module and an offset, which `addr2line -e <module> <offset>` names), and one in the
middle of a run costs only the function that was worked on.

About 110 tests are not run off Windows. Most of them use `.cmd` files in place of real tools; written as shell scripts too, they would run on both.
