# Language.Swift

## Purpose

Swift: the front end of CodeBreaker's own Swift compiler. `docs/design/compiler-tools.md` says what it takes and how a program is built.

| Step | Header (`translate/frontends/swift/`) | Source |
|---|---|---|
| Text to tokens to a syntax tree | `lexer.hpp`, `parser.hpp`, `syntax.hpp` | `lexer.cpp`, `conditional.cpp` (`#if`), `operators.cpp`, `parser*.cpp` |
| The types of everything | `sema.hpp`, `typed.hpp` | `sema_*.cpp` |
| A C-shaped L2 unit | `lower.hpp` | `lower_*.cpp` |
| The whole way to C | `program.hpp` | `program.cpp` |

What Swift's own library gives a program is written in Swift, in `config/swift/prelude.swift`; what that stands on is `runtime.c`.
The back end that writes Swift is `subsystems/Language/src/backends/swift_l2.cpp`.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_translate`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Language.L2.lib, Language.lib, Runtime.lib
