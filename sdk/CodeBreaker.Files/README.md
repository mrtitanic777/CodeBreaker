# CodeBreaker.Files

## Purpose

How the window, the commands, the MCP server and the SDK open a file: through the kernel (Core.dll) and the format
drivers beside the program (`Formats.*.dll`).

A program is described by the driver that claims it. When that is a driver someone added, the description is made of its
answers. When it is one of CodeBreaker's own, or no other is loaded, it comes from the readers those drivers are built
from (`formats/inspect.hpp`), which know more than the driver interface carries. Discs, disk images, cabinets, archives
and packages always go through Core.

The kernel is loaded at the first call, from the folder this code is in (the program's, or cbsdk.dll's), and stays
loaded. Without Core.dll there, `describe` works with the own readers and `volumes` throws NotFoundError.

To add a format, build a DLL to `kernel/Core/include/CbDriver.h`, name it `Formats.<Name>.dll` and put it beside the
program.

## Exports

None: a library of the program. `files/files.hpp` declares

- `files::describe(file)`: what a file is and holds;
- `files::volumes(file)`: the volumes of files in it, and `files::extract`, which writes the files out;
- `files::drivers()`: the loaded drivers.

`files/kernel.hpp` has Core's requests by name and a handle that closes itself.

## Dependencies

Core.dll (loaded, not linked), Formats.Media, Formats.Platforms and Runtime.
