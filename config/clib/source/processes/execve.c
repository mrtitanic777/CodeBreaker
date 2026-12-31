/* _execve: another program takes the place of this one, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_execve, _wexecve)(const character *path, const character *const *words, const character *const *variables) { return LIB(start)(_P_OVERLAY, path, words, variables, 0); }
