/* _spawnve: another program, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl _spawnve(int mode, const char *path, const char *const *words, const char *const *variables) { return _lib_start(mode, path, words, variables, 0); }
