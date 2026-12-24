[Documentation](../README.md) / Guides

# CodeBreaker on a USB stick

One stick that runs on any Windows computer from Windows XP on. The program at its top finds out what computer it is on and starts
the CodeBreaker built for it.

## Make the stick

Build both programs, commit, and make the folder:

```
Build.cmd msvc Release codebreaker
Build.cmd gcc32 Release codebreaker CodeBreaker.Start.exe
Tools\Scripts\src\make_usb.cmd
```

Copy what is in `build\usb` to the top of the stick. `gcc32` is the 32-bit MinGW of MSYS2 (`CB_MINGW32` says where, default
`C:\msys64\mingw32`): Microsoft's current compiler no longer makes programs for Windows XP.

## Use it

Double-click `CodeBreaker.exe` on the stick, or run it with a command (`E:\CodeBreaker.exe decompile FILE`). Windows XP can offer to
start it when the stick goes in. Windows 7 and later never start a program from a USB stick by themselves, whatever is on it: that
is a protection against viruses, and one double click is the least there can be.

`CodeBreaker.exe --this-computer` says what was found and which build runs.

| The computer | Mode |
|---|---|
| Windows 10 and 11, 64-bit; Windows 11 on ARM | 64-bit |
| Windows 10, 32-bit or on ARM | 32-bit |
| Windows XP, Vista, 7, 8, 8.1, 32-bit or 64-bit | 32-bit |

With no command it opens the window, on every one of them. Where Windows has no Direct2D (XP and Vista) the window is drawn with GDI+: the
same pages, colours and board, with the icons drawn by CodeBreaker, the fonts that Windows has, and no see-through background.

CodeBreaker writes what it makes beside itself on the stick. When the stick is write-protected, that goes into `CodeBreaker` in your own
folder on the computer (`C:\Users\you`, on Windows XP `C:\Documents and Settings\you`), and its knowledge base into the temporary folder.

The rule is `Shells/CodeBreaker.Start/src/ProgramChoice.cpp`. The processor must be a Pentium 4 or later (SSE2).

## What the 32-bit mode does not have

- The Z3 solver, which is here as a 64-bit program only. A check that runs code then tries guessed inputs instead of inputs solved for each path, and does
  not claim to have seen all paths.
- More than 2 GB of memory on 32-bit Windows, or 4 GB on 64-bit Windows: very large programs need the 64-bit mode.

Code is run on an x86 processor of CodeBreaker's own (`Subsystems/Emulator/src/cpu/own_x86.cpp`): 16-bit, 32-bit and 64-bit Windows programs and DOS programs.
`CB_UNICORN_DLL=none` makes the 64-bit program use it as well.

Downloads work there too. Windows XP's own HTTPS stops at TLS 1.0 and that of Windows 7 and 8 lacks what most servers ask for, so before
Windows 10 CodeBreaker uses its own (TLS 1.2; `Kernel/Runtime/src/tls.cpp`). It checks a server's certificate against a list of authorities it
carries, so the computer's clock must be about right. It does not use a proxy.

## How the 32-bit program was tested

`cb_tests` runs in both builds. In 32-bit on Windows 11 (2026-12-23) every test of the emulators, of verification, of DOS programs and of ports passed on the
processor of CodeBreaker's own, but one, which needs a Java compiler; the solver's own tests were skipped.

On Windows XP itself the same day, in a virtual machine, the tests of that processor, of 16-bit Windows and DOS programs, and of verification
(16-bit, 32-bit and driver functions) all passed, and CodeBreaker's own TLS 1.2 downloaded from github.com. The tests that need OpenSSL, Unicorn, Z3
or Microsoft's compilers were skipped there.

On Windows XP itself (5.1.2600, in a virtual machine, from a read-only disc) the starter chose the 32-bit program, and `version`,
`inspect`, `compile` and `decompile` worked: 91 of the 91 functions of XP's own `version.dll`. In the window there, that file was converted from
start to finish and built again from its source, with the results in `C:\Documents and Settings`. 130 of the 132 cryptography tests passed: the
other two need `where.exe`, which XP does not have, and a test file that was not on the disc. On Vista, 7 and 8 nothing has been tried yet.
