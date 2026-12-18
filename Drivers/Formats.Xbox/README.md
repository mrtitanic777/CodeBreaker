# Formats.Xbox

## Purpose

The Xbox family driver: Formats.Xbox.dll opens Xbox 360 XEX files through Core, decoded into the image the console loads (its sections, entry point, exports, imports by library and ordinal, resources); its readers (XEX and its imports, the 360 module image, STFS/GDF/FATX volumes and the rest of xbox/, XWB banks, the PowerPC images) are also the migrated C++ readers the rest of CodeBreaker calls.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

`CbFormatsXbox_DriverEntry` (ordinal 1, `include/CbFormatsXbox.h`): Formats.Xbox.dll's entry point, which fills Core's
dispatch table (`CbDriver.h`) for XEX files. Its readers' C++ headers (`formats/<x>.hpp`) are still used directly by the
rest of CodeBreaker while it is migrated.

## Dependencies

Core.dll (the driver contract), Platform.dll (status codes), Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
