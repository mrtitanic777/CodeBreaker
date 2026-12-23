# Formats.Xbox

## Purpose

The Xbox family driver: Formats.Xbox.dll opens Xbox 360 XEX files through Core, decoded into the image the console loads (its sections, entry point, exports, imports by library and ordinal, resources); its readers (XEX and its imports, the 360 module image, STFS/GDF/FATX volumes and the rest of xbox/, XWB banks, the PowerPC images) are also the migrated C++ readers the rest of CodeBreaker calls.

A library linked into the program (RULES.md, "Linked components"), built by `Migration/Build.cmake` as `cb_formats`.
Its driver, `Formats.Xbox.dll`, is `src/driver/`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.dll, Platform.dll, Formats.Archives.dll, Formats.Windows.dll, Formats.lib, Runtime.lib
