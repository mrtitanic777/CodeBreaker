# Formats.Media

## Purpose

The media driver: Formats.Media.dll opens install media through Core as volumes -- CD/DVD images (ISO 9660, cooked or raw, and a bootable disc's floppy), floppy and hard disk images (FAT12/16/32, partitioned or not), module bundles and the Xbox containers -- and lists and reads their files; its readers (media volumes and writing into FAT, fonts, GFX, PNG, screen capture) are also the migrated C++ readers the rest of CodeBreaker calls.

A library linked into the program (RULES.md, "Linked components"), built by `migration/Build.cmake` as `cb_formats`.
Its driver, `Formats.Media.dll`, is `src/driver/`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.dll, Platform.dll, Formats.Archives.dll, Formats.Windows.dll, Formats.Xbox.dll, Formats.lib, Runtime.lib
