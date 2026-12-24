# Core.dll

## Purpose

The kernel. Core owns the namespace: one tree of named, typed objects where everything CodeBreaker knows lives
(rule 8), such as `\Modules\<name>\Functions\<VA>\Body`. Callers hold handles, never pointers. A handle is a table
slot plus a generation, so a closed handle fails with `CB_STATUS_INVALID_HANDLE` even after its slot is reused.

Lifetime: an object's reference count is its handles, its children and its `CB_OBJECT_PERMANENT` flag. At zero it
leaves its parent, which may then go too. Names are case-sensitive; paths start at `\`.

At start: `\Drivers`, `\Modules`, `\ObjectTypes` (one object per registered type) and `\Subsystems`.

Drivers (`CbDriver.h`): a format driver is a DLL whose entry point fills a dispatch table of requests (Probe,
OpenImage, QueryImage, ListSections, ReadBytes, ListFunctions, CloseImage). A loaded driver is
`\Drivers\<its DLL>`. `CbCore_OpenImage` reads a file, asks each driver how sure it is that the file is its format,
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
| `ExportGate.hpp` | the gate every export goes through: no exception crosses it |
| `CoreExports.cpp`, `DriverExports.cpp` | the C exports |

## Exports

`CbCore_Initialize`, `Shutdown`, `GetVersion`; `RegisterObjectType`; `CreateObject`, `OpenObject`,
`DuplicateHandle`, `CloseHandle`, `MakeTemporary`; `QueryObject`, `QueryObjectByPath`, `QueryObjectPath`;
`EnumerateDirectory`; `RegisterDriver`, `LoadDriver`; `OpenImage`, `OpenImageBytes`, `QueryDriverName`, `QueryImage`, `EnumerateSections`,
`ReadImage`, `EnumerateFunctions`. Declared in `CbCore.h`; ordinals in `component.json`.

## Dependencies

`Platform.dll`: the time an object is created, the status codes, reading files and loading driver DLLs.
