# CodeBreaker.dll

## Purpose

The door into the kernel, as `kernel32.dll` is into `ntdll.dll`. A program includes `CodeBreaker.h`, links `CodeBreaker.lib`, and has the
whole public API: every export of `Core.dll`, passed on under its own name and ordinal, and the calls below, which do in one what a
program wants. The shells and the rest of the SDK reach the kernel only through it (RULES.md, rule 3).

## Exports

| Export | Does |
|---|---|
| `CbSdk_Start`, `CbSdk_Stop` | start and stop the system (Core's object manager and the drivers beside the program) |
| `CbSdk_LoadDrivers` | load every `Formats.*.dll` in a folder |
| `CbSdk_GetStatusName` | a status code's name, for messages |
| `CbSdk_WalkNamespace` | visits an object and everything under it, depth first, in name order |

Their ordinals start at 1000; those below are the kernel's ([the managers](../../docs/design/kernel.md)). `"forwards"` in
`component.json` names the DLL passed on, and the build writes the list from that DLL's own `component.json`.

## Dependencies

`Core.dll` (the namespace) and `Platform.dll` (status names).
