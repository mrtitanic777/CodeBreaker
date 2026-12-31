/* _spawnv: another program */
#include <process.h>
#include "start.h"

int __cdecl _spawnv(int mode, const char *path, const char *const *words) { return _lib_start(mode, path, words, 0, 0); }
