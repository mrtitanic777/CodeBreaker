[Documentation](../README.md) / Guides

# CodeBreaker on a USB stick

One stick for any Windows computer from Windows XP on: the program at its top finds what computer it is on and starts the build for it.

## Make the stick

Unzip the [Windows download](https://github.com/mrtitanic777/CodeBreaker/releases/latest) and copy what is in it to the stick.

To make that download yourself, build both programs and the starter, commit, and package them:

```powershell
.\Build.cmd msvc Release codebreaker cb_lane_worker cb_observe_worker
.\Build.cmd gcc32 Release codebreaker CodeBreaker.Start.exe cb_window_starter Discovery.exe
tools\Scripts\src\package_release.cmd X.Y.Z
```

`gcc32` is MSYS2's 32-bit MinGW (`CB_MINGW32`, default `C:\msys64\mingw32`), because
Microsoft's current compiler no longer makes programs for Windows XP.

## Use it

Double-click `CodeBreaker.exe`: the window opens, without a console. In a command prompt use `CodeBreaker.com` with a command
(`E:\CodeBreaker.com decompile FILE`); `CodeBreaker.com --this-computer` says what was found and which build runs. Windows XP can offer to
start the window when the stick goes in; Windows 7 and later never start programs from a USB stick by themselves.

| The computer | Mode |
|---|---|
| Windows 10 and 11, 64-bit; Windows 11 on ARM | 64-bit |
| Windows 10, 32-bit or on ARM | 32-bit |
| Windows XP, Vista, 7, 8, 8.1 (32- or 64-bit) | 32-bit |

The rule is `shells/CodeBreaker.Start/src/ProgramChoice.cpp`. The processor must be a Pentium 4 or later (SSE2).

- With no command the window opens. Without Direct2D (XP, Vista) it is drawn with GDI+, with the same pages, CodeBreaker's own icons and no
  see-through background.
- When a newer version is out CodeBreaker says so and can update the stick: both programs and the starter, with your files left alone.
- Output goes beside the program on the stick; if the stick is write-protected, into `CodeBreaker` in your own folder on the computer, and
  the knowledge base into the temporary folder.
- **32-bit limit:** at most 2 GB of memory on 32-bit Windows, 4 GB on 64-bit: very large programs need the 64-bit mode.
- Code is run on CodeBreaker's own x86 processor (`subsystems/Emulator/src/cpu/own_x86.cpp`) for 16-, 32- and 64-bit Windows and DOS programs;
  `CB_UNICORN_DLL=none` makes the 64-bit program use it too.
- Before Windows 10 downloads use CodeBreaker's own TLS 1.2 (`kernel/Runtime/src/tls.cpp`; XP stops at TLS 1.0 and Windows 7 and 8 lack what
  most servers ask for). It checks certificates against a list it carries, so the clock must be about right. It uses no proxy.

## On a computer nobody has tried: Discovery

`Discovery.exe` at the top of the stick starts on almost any 32 or 64-bit Windows, also where CodeBreaker does not: it needs a 386 and
`kernel32.dll`. It says what the computer has, looks for every function CodeBreaker needs in that Windows' DLLs, and says how CodeBreaker can
run there: everything, small jobs only, or not without another computer. `Discovery01.txt` beside it holds the report, with what is missing
by name. It reads only Windows' system folder and its own, and writes neither the computer's name nor the user's. Tried on Windows 11.
(Not there yet: Windows 3.1 without Win32s, and a CodeBreaker that lets another computer do the work.)

## How the 32-bit program was tested

2026-12-23:

- **32-bit on Windows 11:** every test of the emulators, verification, DOS programs and ports passed on CodeBreaker's own processor but one,
  which needs a Java compiler.
- **Windows XP, judging (December 25, 2026, the same kind of virtual machine):** `measure` decompiled, built with OpenWatcom's 32-bit tools and
  judged XP's `version.dll`: 33 functions verified, 25 verified weakly, 4 known library functions, 23 unverified, 4 that do not compile. It
  took 25 minutes in a virtual machine without the processor's help for one (every system call costs over 100 times more there), so the time
  says nothing about a real computer. Discovery.exe found nothing missing. The tests of the SDK, the store, the processor emulators and the
  analyses passed there, 107 of 108: the one that compares the printed SDK reference with the headers failed, and passes with the same
  32-bit program on Windows 11.
- **Windows XP (5.1.2600, virtual machine, read-only disc):** the starter chose the 32-bit program; `version`, `inspect`, `compile` and
  `decompile` worked (91 of 91 functions of XP's `version.dll`); in the window that file was converted and built again, with results in
  `C:\Documents and Settings`. The processor, 16-bit Windows, DOS and verification tests passed, and TLS 1.2 downloaded from github.com. 130 of
  132 cryptography tests passed (the two others need `where.exe`, which XP lacks, and a file not on the disc). Tests needing OpenSSL, Unicorn
  or Microsoft's compilers were skipped.
- **Vista, 7, 8:** nothing has been tried.
