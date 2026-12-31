/* _execve: another program takes the place of this one, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl _execve(const char *path, const char *const *words, const char *const *variables) { return _lib_start(_P_OVERLAY, path, words, variables, 0); }
