# Formats.Xbox

## Purpose

Xbox, Xbox 360 and Xbox One: XEX and its imports, the 360 module image, STFS/GDF/FATX volumes and the rest of xbox/, XWB banks, and the PowerPC images they hold.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
