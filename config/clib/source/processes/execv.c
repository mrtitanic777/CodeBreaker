/* _execv: another program takes the place of this one */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_execv, _wexecv)(const character *path, const character *const *words) { return LIB(start)(_P_OVERLAY, path, words, 0, 0); }
