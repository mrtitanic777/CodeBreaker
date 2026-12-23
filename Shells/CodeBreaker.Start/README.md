# CodeBreaker.Start.exe

## Purpose

The program at the top of a CodeBreaker USB stick, there named `CodeBreaker.exe`. It asks Platform what computer it is on and
runs the build of CodeBreaker made for it, passing on its own arguments and the exit code:

| The computer | Build | With no command |
|---|---|---|
| 64-bit Windows 10 and later (on ARM: Windows 11) | `CodeBreaker\win64` | the window |
| 32-bit Windows 10, Windows 10 on ARM | `CodeBreaker\win32` | the window |
| every other Windows from XP on | `CodeBreaker\win32` | a command prompt |

When the build it chose is not on the stick, it runs the other one if this Windows can. `ProgramChoice.cpp` holds the whole rule.
`CodeBreaker.exe --this-computer` prints what was found and what was chosen, and runs nothing.

`Tools\Scripts\src\make_usb.cmd` builds the folder to copy to a stick.

## Exports

None: a program.

## Dependencies

`Platform.dll` (the computer's description, running a program).
