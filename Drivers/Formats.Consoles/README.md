# Formats.Consoles

## Purpose

The consoles driver: Formats.Consoles.dll opens console programs through Core (about 40 systems, from the Atari 7800 to the PS4, each console an adapter from its reader, claimed only by a signature in its bytes), with where the program sits in the CPU's address space and its entry points; its readers (every cartridge, disc and console executable reader, the NID tables) are also the migrated C++ readers the rest of CodeBreaker calls.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

`CbFormatsConsoles_DriverEntry` (ordinal 1, `include/CbFormatsConsoles.h`): Formats.Consoles.dll's entry point, which fills
Core's dispatch table (`CbDriver.h`) for console programs. Its readers' C++ headers (`formats/<x>.hpp`) are still used
directly by the rest of CodeBreaker while it is migrated.

## Dependencies

Core.dll (the driver contract), Platform.dll (status codes), Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib

## Not claimed by the driver

A console whose files carry nothing in their bytes to tell them by -- only an extension or a size -- has no adapter, so
the driver never takes another file for it: the Atari 2600 and 5200, the Odyssey 2, the ZX Spectrum, the Virtual Boy,
PC Engine HuCards. Their readers still read them for the rest of CodeBreaker. Also not yet through the driver: disc
images whose reader takes a path (PlayStation and PS2 discs), byte-swapped N64 files (`.v64`, `.n64`: their sections
have no file bytes), GameCube/Wii ELF files, an NDS file without Nintendo's logo, and an encrypted SELF (it is claimed
by its magic and refused when opened).
