# Core.dll

## Purpose

The kernel. Core owns the namespace: one tree of named, typed objects where everything CodeBreaker knows lives
(rule 8), such as `\Modules\<name>\Functions\<VA>\Body`. Callers hold handles, never pointers. A handle is a table
slot plus a generation, so a closed handle fails with `CB_STATUS_INVALID_HANDLE` even after its slot is reused.

Lifetime: an object's reference count is its handles, its children and its `CB_OBJECT_PERMANENT` flag. At zero it
leaves its parent, which may then go too. Names are case-sensitive; paths start at `\`.

At start: `\Drivers`, `\Modules`, `\ObjectTypes` (one object per registered type) and `\Subsystems`.

| Source | Holds |
|---|---|
| `ObjectManager` | the tree, its lock, and every operation on it |
| `HandleTable` | handles to objects |
| `ObjectTypeTable` | the registered types (`CbObjectTypes.h` lists them with their owners) |
| `ObjectPath` | parsing and checking a path |
| `CoreExports.cpp` | the C exports: no exception crosses them |

## Exports

`CbCore_Initialize`, `Shutdown`, `GetVersion`; `RegisterObjectType`; `CreateObject`, `OpenObject`,
`DuplicateHandle`, `CloseHandle`, `MakeTemporary`; `QueryObject`, `QueryObjectByPath`, `QueryObjectPath`;
`EnumerateDirectory`. Declared in `CbCore.h`; ordinals in `component.json`.

## Dependencies

`Platform.dll`: the time an object is created, and the status codes.
