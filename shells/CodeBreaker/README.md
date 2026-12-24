# CodeBreaker.exe

## Purpose

The one program. With a command it is the command line; with none it is the window. `src/Main.cpp` makes one command table of:

- every command of the app, its window and its servers (`CodeBreaker.App.lib`, `app/program.hpp`);
- the commands over the kernel, which this folder holds (`src/Shell.cpp`). They use the SDK library, `CodeBreaker.lib`, and go
  through Core and its format drivers:

```
CodeBreaker open <file> [--no-functions]            a program through its driver: sections, functions
CodeBreaker disasm <file> [--address <hex>]         a program's instructions (inspect FILE --instructions)
CodeBreaker list <file>                             the volumes in a disc, disk or package, and their files
CodeBreaker extract-file <file> <path> <output>     one file out of a volume (extract FILE --file PATH OUT)
CodeBreaker processors                              every processor CodeBreaker reads
CodeBreaker drivers                                 the format drivers loaded
CodeBreaker namespace [<path>] [--depth <n>]        the namespace as a tree, from <path> (default \)
CodeBreaker version                                 the program's and Core's versions
```

`Core.dll` and `Platform.dll` are loaded by the first of these to run, so every other command starts without them. The tests run
`RunShell`, the same code. The program is built into `build/<name>/Migrated/bin/<configuration>`, the drivers beside it.

## Exports

None: a program.

## Dependencies

CodeBreaker.App.lib, CodeBreaker.lib, CodeBreaker.Sdk.lib
