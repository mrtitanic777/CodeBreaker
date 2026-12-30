# CodeBreaker.Start.exe

## Purpose

The program at the top of a CodeBreaker USB stick, there named `CodeBreaker.com`: commands go through it, and `CodeBreaker.exe` beside it, which
opens the window without a console (`shells/CodeBreaker.App/src/app/Windows/window_starter_main.cpp`), starts it too. It asks Platform what computer it is on and
runs the build of CodeBreaker made for it, passing on its own arguments and the exit code:

| The computer | Build |
|---|---|
| 64-bit Windows 10 and later (on ARM: Windows 11) | `CodeBreaker\win64` |
| 32-bit Windows 10, Windows 10 on ARM | `CodeBreaker\win32` |
| every other Windows from XP on | `CodeBreaker\win32` |

With no command either opens its window.

When the build it chose is not on the stick, it runs the other one if this Windows can. `ProgramChoice.cpp` holds the whole rule.
`CodeBreaker.com --this-computer` prints what was found and what was chosen, and runs nothing.

`tools\Scripts\src\package_release.cmd` makes the Windows download, which can be copied to a stick as it is.

## Exports

None: a program.

## Dependencies

`Platform.dll` (the computer's description, running a program).
