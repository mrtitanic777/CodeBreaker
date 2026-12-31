/* _spawnv: another program */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_spawnv, _wspawnv)(int mode, const character *path, const character *const *words) { return LIB(start)(mode, path, words, 0, 0); }
