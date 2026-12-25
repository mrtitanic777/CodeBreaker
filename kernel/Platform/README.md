# Platform.dll

## Purpose

The HAL: the only component that includes `windows.h` or `unistd.h` (rule 13). Everything above it reaches the
operating system through these exports. Windows is implemented in `src/Windows/`; `src/Posix/` has all of it
but running a program, which reports `CB_STATUS_NOT_IMPLEMENTED`: only the starter needs it, and that is a Windows program.

It also owns the two headers every layer shares:

- `CbAbi.h`: the export and calling-convention macros and `CbStatus`.
- `CbStatus.h`: the status-code registry (rule 7), NT-style: a negative code is an error.

## Exports

| Export | Does |
|---|---|
| `CbPlatform_GetInfo` | the operating system and its version, 32 or 64 bits, the processor, memory |
| `CbPlatform_GetStatusName` | the name of a status code (`CB_STATUS_NOT_FOUND`) |
| `CbPlatform_QuerySystemTime` | now, in 100 ns units since 1601-01-01 UTC |
| `CbPlatform_QueryMonotonicTime` | a clock that never goes back, in 100 ns units |
| `CbPlatform_DebugPrint` | a line to the debugger and standard error |
| `CbPlatform_OpenFile`, `GetFileSize`, `ReadFile`, `CloseFile` | read a file by UTF-8 path, at any offset |
| `CbPlatform_LoadModule`, `GetModuleSymbol`, `UnloadModule`, `KeepModuleLoaded` | load a DLL and find its exports (drivers); keep one until the process ends |
| `CbPlatform_RunProgram` | run another program on this console, or detached |
| `CbPlatform_GetProgramFolder`, `FindFiles` | where the program is, and the files in a folder (finding drivers) |

The ordinals are in `component.json`.

## Dependencies

None: the bottom layer.
