# Formats.Windows

## Purpose

Windows and DOS programs: PE, NE, LE/LX and VxD, MZ and its packers (EXEPACK, PKLITE, UPX), OMF, resources, the BIOS
behind a Dell BIOS update (`formats/dell_bios.hpp`), and UEFI firmware, read (`formats/uefi.hpp`) and written
again with changed parts (`formats/uefi_write.hpp`), with AMD's security processor part (`formats/amd_psp.hpp`).

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_formats`.
Its driver, `Formats.Windows.dll`, is `src/driver/`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.dll, Platform.dll, Core.Base.lib, Formats.lib, Runtime.lib
