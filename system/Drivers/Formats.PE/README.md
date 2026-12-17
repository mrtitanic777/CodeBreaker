# Formats.PE.dll

## Purpose

The driver for the Portable Executable format: 32- and 64-bit Windows programs and DLLs (PE32 and PE32+). Core
loads it from the program's folder and calls its entry point, which fills the dispatch table of `CbDriver.h`.

| Request | What the driver answers |
|---|---|
| Probe | 100 when the MZ header's `e_lfanew` points at a `PE\0\0` signature with a PE32 or PE32+ optional header |
| QueryImage | format `PE`, the machine (`x86`, `x64`, `ARM`, `ARM64`, ...), 32- or 64-bit, the image base, the entry point, the export directory's DLL name |
| ListSections | each section with its virtual address, sizes, place in the file and kind |
| ReadBytes | a section's bytes from the file, at a virtual address |
| ListFunctions | the entry point and every exported function (not forwarders), with ordinal and name |

An address is a virtual address: the image base plus the RVA.

| Source | Holds |
|---|---|
| `PeImage` | the headers, the section table and the export directory, read when the image opens |
| `PeFile.hpp` | reading fixed-size little-endian fields, checked against the end of the file |
| `PeDispatch.cpp` | the requests and the entry point: no exception crosses them |

Not read yet: imports, relocations, resources, debug data and the Xbox formats. `src/formats/pe*.cpp` still has
them; they move here when the decompiler needs them.

## Exports

`CbFormatsPe_DriverEntry`, declared in `CbFormatsPe.h`. Everything else goes through Core.

## Dependencies

`Core.dll` for the driver contract (`CbDriver.h`) and its tests; `Platform.dll` for the status codes.
