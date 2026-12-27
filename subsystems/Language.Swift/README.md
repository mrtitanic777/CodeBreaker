# Language.Swift

## Purpose

Swift: the front end that reads Swift source into a syntax tree (`translate/frontends/swift/parser.hpp`). It is the first step of
CodeBreaker's own Swift compiler: the tree is not typed yet, and nothing is built from it. The back end that writes Swift is
`subsystems/Language/src/backends/swift_l2.cpp`.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_translate`.

## Exports

Its C++ headers, under `include/`.

## Dependencies

Core.Base.lib, Language.L2.lib, Language.lib, Runtime.lib
