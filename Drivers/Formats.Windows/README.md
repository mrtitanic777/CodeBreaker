# Formats.Windows

## Purpose

Windows and DOS programs: PE, NE, LE/LX and VxD, MZ and its packers (EXEPACK, PKLITE, UPX), OMF, resources.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

`CbFormatsWindows_DriverEntry` (ordinal 1, `include/CbFormatsWindows.h`): Formats.Windows.dll's entry point, which fills
Core's dispatch table (`CbDriver.h`) for PE and NE files. Its readers' C++ headers (`formats/<x>.hpp`) are still used
directly by the rest of CodeBreaker while it is migrated.

## Dependencies

Core.dll (the driver contract), Platform.dll (status codes), Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
