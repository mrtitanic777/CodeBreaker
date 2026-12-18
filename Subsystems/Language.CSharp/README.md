# Language.CSharp

## Purpose

C#: the C# front end, C# to C++17, the C# rules and the .NET judge and packaging.

Split from `Subsystems/Language` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`translate/<x>.hpp`), and it is built into the static library `cb_translate` with `Subsystems/Language` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, DotNet.lib, Java.lib, Runtime.lib, Verify.lib
