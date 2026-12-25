# Worker.exe

## Purpose

A process with its own copy of the kernel, started by CodeBreaker for big jobs (a whole module is shared among several) and kept
for the next ones. A crash there loses one function at most.

It is started as `Worker.exe <language folder> <megabytes> <seconds per function>` and answers requests on its input, one line each:

| Request | Answer |
|---|---|
| `open <options> <longest function> <description file>` | `opened`, or `refused` |
| `decompile <hex address> ...` | for each function, in the description's order: `at <hex address>` before it is worked on, then `text <lines>` and that many lines, or `lost` when it crashed twice; `done` after the last |

A line count, not a byte count: the line ends differ between systems. When its input closes, it ends.

## Exports

None.

## Dependencies

`CodeBreaker.dll`, the door into the kernel.
