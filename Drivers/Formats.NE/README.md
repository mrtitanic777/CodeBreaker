# Formats.NE.dll

## Purpose

The driver for the New Executable format: Windows 1.x to 3.x programs and DLLs, and the 16-bit modules of
Windows 95. Core loads it from the program's folder and calls its entry point, which fills the dispatch table of
`CbDriver.h`.

| Request | What the driver answers |
|---|---|
| Probe | 100 when the MZ header's `e_lfanew` points at an `NE` signature |
| QueryImage | format `NE`, machine `x86`, 16-bit, the module name, the entry point CS:IP |
| ListSections | each segment: `Segment n`, code or data, its place in the file |
| ReadBytes | a segment's bytes, at `segment:offset` |
| ListFunctions | the entry point and every export in a segment, with its ordinal and name |

An address is the segment number (from 1) in the high 16 bits and the offset in the low 16.

| Source | Holds |
|---|---|
| `NeImage` | the header, segment table, entry table and name tables, read when the image opens |
| `ByteReader.hpp` | reads checked against the end of the file |
| `NeDispatch.cpp` | the requests and the entry point: no exception crosses them |

Not read yet: relocations, imports, resources, and the boot images of Windows 1.x. `src/formats/ne.cpp` still
has them; they move here when the decompiler needs them.

## Exports

`CbFormatsNe_DriverEntry`, declared in `CbFormatsNe.h`. Everything else goes through Core.

## Dependencies

`Core.dll` for the driver contract (`CbDriver.h`) and its tests; `Platform.dll` for the status codes.
