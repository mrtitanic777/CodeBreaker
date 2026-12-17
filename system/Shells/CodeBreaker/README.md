# CodeBreaker.exe

## Purpose

The command-line shell. It uses only the SDK, `CodeBreaker.lib` (rule 3): a shell never includes a Core header
itself. Commands:

```
CodeBreaker namespace [<path>] [--depth <n>]   the namespace as a tree, from <path> (default \)
CodeBreaker drivers                            the format drivers loaded
CodeBreaker open <file> [--no-functions]       a file through its driver: sections, functions
CodeBreaker version                            the shell's and Core's versions
CodeBreaker help
```

`src/Main.cpp` only hands the arguments to `RunShell` (`src/Shell.cpp`), so the tests run the same code the
program does.

## Exports

None: a program.

## Dependencies

`CodeBreaker.lib`.
