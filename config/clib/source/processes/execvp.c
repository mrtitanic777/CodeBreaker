/* _execvp: another program takes the place of this one, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_execvp, _wexecvp)(const character *path, const character *const *words) { return LIB(start)(_P_OVERLAY, path, words, 0, 1); }
