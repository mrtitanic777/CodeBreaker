# Formats.Archives

## Purpose

The archives driver: Formats.Archives.dll opens cabinets (every compression, folders continued across a set) and zip files (stored, deflated, zip64, self-extracting) through Core as volumes, and lists and reads their files; its readers (CAB, ZIP, deflate, LZX, ISO 9660, disc images, CD-i) are also the migrated C++ readers the rest of CodeBreaker calls.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

`CbFormatsArchives_DriverEntry` (ordinal 1, `include/CbFormatsArchives.h`): Formats.Archives.dll's entry point, which fills
Core's dispatch table (`CbDriver.h`) with its volume requests. Its readers' C++ headers (`formats/<x>.hpp`) are still
used directly by the rest of CodeBreaker while it is migrated.

## Dependencies

Core.dll (the driver contract), Platform.dll (status codes), Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
