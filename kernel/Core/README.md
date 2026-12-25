# Core.dll

## Purpose

The kernel. Core owns the namespace: one tree of named, typed objects where everything CodeBreaker knows lives
(rule 8), such as `\Modules\<name>\Functions\<VA>\Body`. Callers hold handles, never pointers. A handle is a table
slot plus a generation, so a closed handle fails with `CB_STATUS_INVALID_HANDLE` even after its slot is reused.

Lifetime: an object's reference count is its handles, its children and its `CB_OBJECT_PERMANENT` flag. At zero it
leaves its parent, which may then go too. Names are case-sensitive; paths start at `\`.

At start: `\Caches`, `\Drivers`, `\Knowledge`, `\Machines`, `\Modules`, `\ObjectTypes` (one object per registered type), `\Programs`, `\Subsystems` and `\Volumes`.

Drivers (`CbDriver.h`): a format driver is a DLL whose entry point fills a dispatch table of requests (Probe,
OpenImage, QueryImage, ListSections, ReadBytes, ListFunctions, CloseImage). A loaded driver is
`\Drivers\<its DLL>`. `IoOpenImage` reads a file, asks each driver how sure it is that the file is its format,
opens it in the surest, and makes `\Modules\<file name>`; requests on that handle go to that driver. Closing the
module's last handle closes the image in its driver.

| Source | Holds |
|---|---|
| `ObjectManager` | the tree, its lock, and every operation on it |
| `HandleTable` | handles to objects |
| `ObjectTypeTable` | the registered types (`CbObjectTypes.h` lists them with their owners) |
| `ObjectPath` | parsing and checking a path |
| `DriverTable` | the loaded drivers and the choice of one for a file |
| `ImageBody` | what a module object holds: the file's bytes and the driver's open image |
| `ImageFile` | reading a whole file through Platform |
| `ImageRequests.cpp` | registering a driver and opening an image, in the object manager |
| `OpenedProgram`, `ProgramBody` | a program being decompiled: its analyses that are ready, and each function's C |
| `CacheBody` | an open cache of results (`Core.Cache`) |
| `KnowledgeBody` | an open knowledge base (`Core.KnowledgeBase`) |
| `MachineBody` | a processor that runs code, and the lock its callers take turns by |
| `BodyCalls` | function bodies a compile's caller gives as calls (`Core.BuildTools`) |
| `CrashGuard.hpp` | an analysis that crashed (the guard itself is `core/crash_guard.hpp`, in Runtime) |
| `ExportGate.hpp` | the gate every export goes through: no exception crosses it |
| `CoreExports.cpp`, `DriverExports.cpp`, `VolumeExports.cpp`, `DecompilerExports.cpp`, `CacheExports.cpp`, `KnowledgeExports.cpp`, `BuildExports.cpp`, `EmulatorExports.cpp`, `VerifyExports.cpp` | the C exports |

## Exports

By manager ([the kernel's design](../../docs/design/kernel.md)), with their ordinals in `component.json`: `Ke` (start and stop), `Ob`
(objects and handles) and `Io` (drivers, images, volumes) in `CbCore.h`; `Dc` (opened programs, functions as C) in `CbDecompiler.h`; `Cc`
(results kept on disk) in `CbCache.h`; `Cm` (names, types and the names of bodies) in `CbKnowledge.h`; `Bd` (the C compilers, the
linker and the assembler) in `CbBuild.h`; `Em` (machines that run a processor's code) in `CbEmulator.h`; `Vf` (asking `Judge.exe`; never the verdict) in `CbVerify.h`.

## Dependencies

`Platform.dll`: the time an object is created, the status codes, reading files and loading driver DLLs. `Core.Decompiler.lib`: the decompiler
engine and the one that runs code, linked in whole. `Core.Cache.lib`: the cache of results. `Core.KnowledgeBase.lib`: the knowledge base.
`Core.BuildTools.lib`: the C compilers and the linker. `Core.Assembler.lib`: the assembler. `Runtime.lib`: running
an operation so that a crash in it comes back as a code, and starting the judge.
