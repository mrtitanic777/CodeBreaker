/* execvp: the older name of _execvp */
#include <process.h>

int __cdecl execvp(const char *path, const char *const *words) { return _execvp(path, words); }
