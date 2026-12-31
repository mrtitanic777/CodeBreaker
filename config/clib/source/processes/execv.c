/* _execv: another program takes the place of this one */
#include <process.h>
#include "start.h"

int __cdecl _execv(const char *path, const char *const *words) { return _lib_start(_P_OVERLAY, path, words, 0, 0); }
