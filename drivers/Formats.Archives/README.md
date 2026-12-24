# Formats.Archives

## Purpose

The archives driver: Formats.Archives.dll opens cabinets (every compression, folders continued across a set) and zip files (stored, deflated, zip64, self-extracting) through Core as volumes, and lists and reads their files; its readers (CAB, ZIP, deflate, LZX, ISO 9660, disc images, CD-i) are also the migrated C++ readers the rest of CodeBreaker calls.

A library linked into the program (RULES.md, "Linked components"), built by `migration/Build.cmake` as `cb_formats`. Its driver,
`src/driver/`, is a DLL with a C interface that Core loads (`CbDriver.h`).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.dll, Platform.dll, Formats.lib, Runtime.lib
