# Language.Rust

## Purpose

Rust: the back end that writes Rust from L2, from C and from Java.

Split from `Subsystems/Language`: the code is the migrated code, moved here with `git mv`. Its headers
keep their names (`translate/<x>.hpp`), and it is built into the static library `cb_translate` with `Subsystems/Language` by
`Migration/Build.cmake` until it becomes its own driver binary with a C ABI at its edges (RULES.md).

## Exports

Its C++ headers, under `include/`.

## Dependencies

Language.CSharp.lib, Language.Java.lib, Language.L2.lib, Language.lib, Runtime.lib
