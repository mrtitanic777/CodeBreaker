/* _spawnvpe: another program, with variables of its own, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_spawnvpe, _wspawnvpe)(int mode, const character *path, const character *const *words, const character *const *variables) { return LIB(start)(mode, path, words, variables, 1); }
