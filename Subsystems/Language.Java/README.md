# Language.Java

## Purpose

Java: the Java front end and JAR reader, the Java back end with its object model and libc, the API map, and the judges.

Split from `Subsystems/Language` by `Migration/SplitArea.py`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`translate/<x>.hpp`), and it is built into the static library `cb_translate` with `Subsystems/Language` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Core.Base.lib, DotNet.lib, Java.lib, Runtime.lib, Verify.lib
