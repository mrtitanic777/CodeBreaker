# Formats.Consoles

## Purpose

The consoles driver: Formats.Consoles.dll opens console programs through Core (the NES and the Game Boy so far; each console an adapter from its reader), with where the program sits in the CPU's address space and its entry points; its readers (every cartridge, disc and console executable reader, the NID tables) are also the migrated C++ readers the rest of CodeBreaker calls.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

`CbFormatsConsoles_DriverEntry` (ordinal 1, `include/CbFormatsConsoles.h`): Formats.Consoles.dll's entry point, which fills
Core's dispatch table (`CbDriver.h`) for console programs. Its readers' C++ headers (`formats/<x>.hpp`) are still used
directly by the rest of CodeBreaker while it is migrated.

## Dependencies

Core.dll (the driver contract), Platform.dll (status codes), Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
