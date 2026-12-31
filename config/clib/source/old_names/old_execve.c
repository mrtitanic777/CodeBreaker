/* execve: the older name of _execve */
#include <process.h>

int __cdecl execve(const char *path, const char *const *words, const char *const *variables) { return _execve(path, words, variables); }
