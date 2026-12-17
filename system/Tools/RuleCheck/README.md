# RuleCheck

## Purpose

The checker of [`system/RULES.md`](../../RULES.md). Every build runs it before any component compiles; a violation
fails the build. It also writes [`system/INDEX.md`](../../INDEX.md) and `system/index.json` (rule 9).

```
RuleCheck [--root <system folder>] [--write-index] [--check-index]
```

Violations print as `system/<path>(<line>): error R<rule>: <message>`, the compiler's format, so an editor jumps to
them. Exit code 0: none; 1: violations; 2: bad arguments.

| Source | Checks |
|---|---|
| `ShapeRules.cpp` | 1 (folders, one binary each), 2 (component shape), 6 (file names, one class per file), 12 (third party) |
| `DependencyRules.cpp` | 3 (declared downward dependencies, includes, no cycles), 10 (tests), 13 (platform code) |
| `SizeRules.cpp` | 5 (file, header and function sizes) |
| `AbiRules.cpp` | 4 (C public headers, ordinals), 7 (prefixes, registries), 8 (object type owners), 11 (tested exports) |
| `IndexWriter.cpp` | 9 (the index) |

`SourceScan`, `CodeStripper` and `StructureScan` read C and C++ without a compiler: comments and literals are
blanked, and every brace at namespace or type scope is classified from the declaration before it. A function is
measured from its opening brace's line to its closing brace's line.

## Exports

None: a build tool, not part of the shipped system.

## Dependencies

None but the C++20 standard library.
