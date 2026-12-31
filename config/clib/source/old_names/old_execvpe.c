/* execvpe: the older name of _execvpe */
#include <process.h>

int __cdecl execvpe(const char *path, const char *const *words, const char *const *variables) { return _execvpe(path, words, variables); }
