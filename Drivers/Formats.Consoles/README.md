# Formats.Consoles

## Purpose

Cartridges, discs and executables of the game consoles and home computers, from the Atari 2600 to the PS5's neighbours: one reader each, and the consoles' function-ID tables.

Split from `Drivers/Formats` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`formats/<x>.hpp`), and it is built into the static library `cb_formats` with `Drivers/Formats` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Formats.lib, Runtime.lib, Core.Base.lib, Core.Knowledge.lib
