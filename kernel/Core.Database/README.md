# Core.Database

## Purpose

SQLite as C++ (`database/sqlite.hpp`): opening a file, statements with their values, rows, transactions, and what is thrown when another process
holds the file. The kernel's cache and the stores of facts are kept with it.

## Exports

None: it is linked into the kernel and into the programs.

## Dependencies

Runtime.lib, and SQLite itself (`thirdparty`).
