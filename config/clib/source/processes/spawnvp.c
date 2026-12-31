/* _spawnvp: another program, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl _spawnvp(int mode, const char *path, const char *const *words) { return _lib_start(mode, path, words, 0, 1); }
