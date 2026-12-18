# Language.Python

## Purpose

Python: the Python front end (inference and lowering to L2) and its rules.

Split from `Subsystems/Language` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`translate/<x>.hpp`), and it is built into the static library `cb_translate` with `Subsystems/Language` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, DotNet.lib, Java.lib, Runtime.lib, Verify.lib
