/* execv: the older name of _execv */
#include <process.h>

int __cdecl execv(const char *path, const char *const *words) { return _execv(path, words); }
