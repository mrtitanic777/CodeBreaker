# Language.CSharp

## Purpose

C#: the C# front end, C# to C++17, the C# rules and the .NET judge and packaging.

Split from `Subsystems/Language`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`translate/<x>.hpp`), and it is built into the static library `cb_translate` with `Subsystems/Language` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Language.L2.lib, Language.lib, Runtime.lib
