SQLite 3.54.1 amalgamation (sqlite3.c, sqlite3.h, sqlite3ext.h), from https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip
(2,990,966 bytes; SHA3-256 92281c86e2957f9b9305890f9ac04204caa7b677cc868dc326d942689df28e30, as sqlite.org publishes it).
SQLite is in the public domain: https://www.sqlite.org/copyright.html. Compiled into the program as the static library `cb_sqlite3` by src/CMakeLists.txt.
`cb_windows_xp.h` is CodeBreaker's, not SQLite's: the 32-bit build includes it ahead of sqlite3.c, for the functions Windows XP lacks.
