/* _execvpe: another program takes the place of this one, with variables of its own, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_execvpe, _wexecvpe)(const character *path, const character *const *words, const character *const *variables) { return LIB(start)(_P_OVERLAY, path, words, variables, 1); }
