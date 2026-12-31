/* _spawnvp: another program, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_spawnvp, _wspawnvp)(int mode, const character *path, const character *const *words) { return LIB(start)(mode, path, words, 0, 1); }
