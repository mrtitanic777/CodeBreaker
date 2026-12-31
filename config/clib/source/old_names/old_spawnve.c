/* spawnve: the older name of _spawnve */
#include <process.h>

int __cdecl spawnve(int mode, const char *path, const char *const *words, const char *const *variables) { return _spawnve(mode, path, words, variables); }
