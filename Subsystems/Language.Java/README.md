# Language.Java

## Purpose

Java: the Java front end and JAR reader, the Java back end with its object model and libc, the API map, and the judges.

Split from `Subsystems/Language`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`translate/<x>.hpp`), and it is built into the static library `cb_translate` with `Subsystems/Language` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Language.CSharp.lib, Language.L2.lib, Runtime.lib
