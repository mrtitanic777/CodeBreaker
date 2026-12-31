/* _spawnve: another program, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_spawnve, _wspawnve)(int mode, const character *path, const character *const *words, const character *const *variables) { return LIB(start)(mode, path, words, variables, 0); }
