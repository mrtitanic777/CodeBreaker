/* _spawnvpe: another program, with variables of its own, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl _spawnvpe(int mode, const char *path, const char *const *words, const char *const *variables) { return _lib_start(mode, path, words, variables, 1); }
