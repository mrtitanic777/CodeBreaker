# CodeBreaker.lib

## Purpose

The SDK: the static library and header (`CodeBreaker.h`) that programs link to use CodeBreaker, as `kernel32.lib`
sits over `ntdll`. It wraps Core's exports in the operations a program wants, and includes `CbCore.h`, so a
program that includes `CodeBreaker.h` has the whole public API and links only `CodeBreaker.lib` (CMake adds
`Core.dll`'s and `Platform.dll`'s import libraries).

## Exports

| Export | Does |
|---|---|
| `CbSdk_Start`, `CbSdk_Stop` | start and stop the system (Core's object manager and the drivers beside the program) |
| `CbSdk_LoadDrivers` | load every `Formats.*.dll` in a folder |
| `CbSdk_GetStatusName` | a status code's name, for messages |
| `CbSdk_WalkNamespace` | visits an object and everything under it, depth first, in name order |

A static library has no ordinals; its exports are in `component.json` for the index and the checks.

## Dependencies

`Core.dll` (the namespace) and `Platform.dll` (status names).
