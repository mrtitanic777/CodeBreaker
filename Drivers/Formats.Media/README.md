# Formats.Media

## Purpose

The media driver: Formats.Media.dll opens install media through Core as volumes -- CD/DVD images (ISO 9660, cooked or raw, and a bootable disc's floppy), floppy and hard disk images (FAT12/16/32, partitioned or not), module bundles and the Xbox containers -- and lists and reads their files; its readers (media volumes and writing into FAT, fonts, GFX, PNG, screen capture) are also the migrated C++ readers the rest of CodeBreaker calls.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

`CbFormatsMedia_DriverEntry` (ordinal 1, `include/CbFormatsMedia.h`): Formats.Media.dll's entry point, which fills Core's
dispatch table (`CbDriver.h`) with its volume requests. Its readers' C++ headers (`formats/<x>.hpp`) are still used
directly by the rest of CodeBreaker while it is migrated.

## Dependencies

Core.dll (the driver contract), Platform.dll (status codes), Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
