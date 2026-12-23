# Formats.Windows

## Purpose

Windows and DOS programs: PE, NE, LE/LX and VxD, MZ and its packers (EXEPACK, PKLITE, UPX), OMF, resources.

A library linked into the program (RULES.md, "Linked components"), built by `Migration/Build.cmake` as `cb_formats`.
Its driver, `Formats.Windows.dll`, is `src/driver/`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.dll, Platform.dll, Core.Base.lib, Formats.lib, Runtime.lib
