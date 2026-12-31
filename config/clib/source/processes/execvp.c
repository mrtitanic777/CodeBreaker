/* _execvp: another program takes the place of this one, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl _execvp(const char *path, const char *const *words) { return _lib_start(_P_OVERLAY, path, words, 0, 1); }
